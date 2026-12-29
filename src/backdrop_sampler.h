#pragma once

#include <Windows.h>
#include <magnification.h>
#include <objbase.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace fc {

// Immutable screen-space desktop RGB snapshot captured asynchronously off the render thread.
// Indexed by physical virtual-screen coordinates (sx, sy) so the render thread always samples
// the exact background pixel underneath the cursor with 0.0 ms spatial lag at any refresh rate.
struct BackdropSnapshot {
    int originX = 0;           // Virtual desktop X corresponding to pixel x = 0
    int originY = 0;           // Virtual desktop Y corresponding to pixel y = 0
    int width = 0;             // Patch width in physical pixels
    int height = 0;            // Patch height in physical pixels
    uint64_t seq = 0;          // Monotonic capture sequence counter
    std::vector<uint8_t> bgra; // Top-down 32bpp BGRX buffer (width * height * 4)

    bool Valid() const noexcept {
        return width > 0 && height > 0 &&
               bgra.size() == static_cast<size_t>(width) * static_cast<size_t>(height) * 4u;
    }

    inline void SampleRGB(int sx, int sy, float& outR, float& outG, float& outB) const noexcept {
        const int lx = std::clamp(sx - originX, 0, width - 1);
        const int ly = std::clamp(sy - originY, 0, height - 1);
        const size_t idx = (static_cast<size_t>(ly) * static_cast<size_t>(width) + static_cast<size_t>(lx)) * 4u;
        constexpr float kInv255 = 1.0f / 255.0f;
        outB = static_cast<float>(bgra[idx + 0]) * kInv255;
        outG = static_cast<float>(bgra[idx + 1]) * kInv255;
        outR = static_cast<float>(bgra[idx + 2]) * kInv255;
    }
};

// Zero-self-capture asynchronous desktop backdrop sampler for subpixel anti-aliased real-time
// cursor inversion:
// - Uses Windows DWM Magnification API with MW_FILTERMODE_EXCLUDE on an unshown (IsWindowVisible=FALSE)
//   offscreen WC_MAGNIFIER window to read the true DWM-composited desktop strictly EXCLUDING all
//   FluidCursor overlay HWNDs — WITHOUT ever calling SetWindowDisplayAffinity(WDA_EXCLUDEFROMCAPTURE)!
// - Zero self-capture of cursor/glow/trail, zero heuristic masking or inpainting, zero moire,
//   zero stale cached patterns, and 100% compatible with NVIDIA Instant Replay, RTX HDR, and
//   Windows Transparency Effects OFF.
// - Also owns the process's single STA MagInitialize() thread so CursorGuard::MagShowSystemCursor
//   coexists cleanly with zero thread-affinity conflicts.
class BackdropSampler {
public:
    static constexpr int kPatchSize = 384;

    BackdropSampler() = default;
    ~BackdropSampler() { Shutdown(); }

    BackdropSampler(const BackdropSampler&) = delete;
    BackdropSampler& operator=(const BackdropSampler&) = delete;

    void SetChangeCallback(std::function<void()> cb) {
        std::lock_guard<std::mutex> lk(mu_);
        onChanged_ = std::move(cb);
    }

    void SetExcludedWindows(const std::vector<HWND>& hwnds) {
        std::lock_guard<std::mutex> lk(mu_);
        if (excludedHwnds_ != hwnds) {
            excludedHwnds_ = hwnds;
            ++excludeGen_;
            needImmediate_ = true;
        }
    }

    // Ensures the dedicated STA Magnification thread is running and MagInitialize() has completed.
    // Safe for CursorGuard to call from the render thread before MagShowSystemCursor(FALSE/TRUE).
    bool EnsureMagInitialized() {
        EnsureThreadStarted();
        std::unique_lock<std::mutex> lk(mu_);
        initCv_.wait(lk, [this]() { return magInitDone_ || stop_; });
        return magInitOk_;
    }

    void SetEnabled(bool enabled) {
        if (enabled) {
            EnsureThreadStarted();
        }
        bool notify = false;
        {
            std::lock_guard<std::mutex> lk(mu_);
            if (enabled_ != enabled) {
                enabled_ = enabled;
                if (enabled_) {
                    needImmediate_ = true;
                }
                notify = true;
            }
        }
        if (!enabled) {
            std::lock_guard<std::mutex> slk(snapMu_);
            latestSnap_.reset();
        }
        if (notify) cv_.notify_one();
    }

    void SetPaused(bool paused) {
        bool notify = false;
        {
            std::lock_guard<std::mutex> lk(mu_);
            if (paused_ != paused) {
                paused_ = paused;
                if (!paused_ && enabled_) {
                    needImmediate_ = true;
                }
                notify = true;
            }
        }
        if (notify) cv_.notify_one();
    }

    void NotifyDisplayChanged() {
        std::lock_guard<std::mutex> lk(mu_);
        if (!threadStarted_) return;
        displayReset_ = true;
        needImmediate_ = true;
        cv_.notify_one();
    }

    void UpdateHint(POINT cursorPt, bool excludedFromCapture, bool isMoving) {
        bool wake = false;
        {
            std::lock_guard<std::mutex> lk(mu_);
            if (!enabled_) return;
            const bool exclChanged = (excludedFromCapture != excludedFromCapture_);
            // Our cached patch is 384x384 (±192 px around lastCapturedCenter_), so staying within
            // ±80 px still guarantees >= 112 px of clean desktop margin on every side with 0.0 ms lag
            // and eliminates excessive DWM/GPU wakeups during everyday mouse motion!
            const bool movedFar =
                (std::abs(cursorPt.x - lastCapturedCenter_.x) > 80) ||
                (std::abs(cursorPt.y - lastCapturedCenter_.y) > 80);
            const bool posChanged = (cursorPt.x != targetPt_.x || cursorPt.y != targetPt_.y);
            targetPt_ = cursorPt;
            excludedFromCapture_ = excludedFromCapture;
            if (isMoving || posChanged) {
                lastMotionMs_ = GetTickCount64();
            }
            if (exclChanged || movedFar) {
                if (exclChanged) {
                    needImmediate_ = true;
                }
                wake = true;
            }
        }
        if (wake) cv_.notify_one();
    }

    std::shared_ptr<const BackdropSnapshot> GetSnapshot() const {
        std::lock_guard<std::mutex> lk(snapMu_);
        return latestSnap_;
    }

    bool IsUsingHardwareExclude() const noexcept {
        return usingMagExclude_.load(std::memory_order_acquire);
    }

    void Shutdown() {
        {
            std::lock_guard<std::mutex> lk(mu_);
            stop_ = true;
            enabled_ = false;
            paused_ = false;
        }
        cv_.notify_all();
        initCv_.notify_all();
        if (worker_.joinable()) {
            worker_.join();
        }
        {
            std::lock_guard<std::mutex> lk(mu_);
            threadStarted_ = false;
            stop_ = false;
            magInitDone_ = false;
            magInitOk_ = false;
        }
        usingMagExclude_.store(false, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lk(snapMu_);
            latestSnap_.reset();
        }
    }

private:
    struct MagApi {
        HMODULE dll = nullptr;
        using InitFn = BOOL(WINAPI*)();
        using UninitFn = BOOL(WINAPI*)();
        using SetSrcFn = BOOL(WINAPI*)(HWND, RECT);
        using SetFilterFn = BOOL(WINAPI*)(HWND, DWORD, int, HWND*);
        using SetCbFn = BOOL(WINAPI*)(HWND, MagImageScalingCallback);
        using SetXformFn = BOOL(WINAPI*)(HWND, PMAGTRANSFORM);

        InitFn init = nullptr;
        UninitFn uninit = nullptr;
        SetSrcFn setSource = nullptr;
        SetFilterFn setFilter = nullptr;
        SetCbFn setCallback = nullptr;
        SetXformFn setTransform = nullptr;

        bool Load() {
            if (dll) return true;
            dll = LoadLibraryW(L"Magnification.dll");
            if (!dll) return false;
            init = reinterpret_cast<InitFn>(GetProcAddress(dll, "MagInitialize"));
            uninit = reinterpret_cast<UninitFn>(GetProcAddress(dll, "MagUninitialize"));
            setSource = reinterpret_cast<SetSrcFn>(GetProcAddress(dll, "MagSetWindowSource"));
            setFilter = reinterpret_cast<SetFilterFn>(GetProcAddress(dll, "MagSetWindowFilterList"));
            setCallback = reinterpret_cast<SetCbFn>(GetProcAddress(dll, "MagSetImageScalingCallback"));
            setTransform = reinterpret_cast<SetXformFn>(GetProcAddress(dll, "MagSetWindowTransform"));
            return init && uninit && setSource && setFilter && setCallback;
        }

        void Unload() {
            if (dll) {
                FreeLibrary(dll);
                dll = nullptr;
            }
            init = nullptr;
            uninit = nullptr;
            setSource = nullptr;
            setFilter = nullptr;
            setCallback = nullptr;
            setTransform = nullptr;
        }
    };

    struct CaptureBuffer {
        int reqOriginX = 0;
        int reqOriginY = 0;
        int originX = 0;
        int originY = 0;
        int width = 0;
        int height = 0;
        bool received = false;
        std::vector<uint8_t> bgra;
    };

    static CaptureBuffer*& TlsCaptureTarget() {
        static thread_local CaptureBuffer* target = nullptr;
        return target;
    }

    static BOOL CALLBACK StaticMagCallback(
        HWND /*hwnd*/,
        void* srcdata,
        MAGIMAGEHEADER srcheader,
        void* /*destdata*/,
        MAGIMAGEHEADER /*destheader*/,
        RECT /*unclipped*/,
        RECT clipped,
        HRGN /*dirty*/) {

        CaptureBuffer* cap = TlsCaptureTarget();
        if (!cap || !srcdata || srcheader.width == 0 || srcheader.height == 0) {
            return TRUE;
        }
        const int w = static_cast<int>(srcheader.width);
        const int h = static_cast<int>(srcheader.height);
        const size_t rowBytes = static_cast<size_t>(w) * 4u;
        const size_t srcStride = (srcheader.stride >= rowBytes) ? static_cast<size_t>(srcheader.stride) : rowBytes;
        if (static_cast<size_t>(srcheader.cbSize) < srcStride * static_cast<size_t>(h)) {
            return TRUE;
        }

        // `clipped` is relative to the requested `srcRect` (0,0 when `srcRect` is clamped inside
        // virtual screen bounds), so add `reqOriginX/Y` to obtain exact virtual-screen coordinates.
        cap->originX = cap->reqOriginX + static_cast<int>(clipped.left);
        cap->originY = cap->reqOriginY + static_cast<int>(clipped.top);
        cap->width = w;
        cap->height = h;
        cap->bgra.resize(rowBytes * static_cast<size_t>(h));

        const uint8_t* src = static_cast<const uint8_t*>(srcdata);
        for (int y = 0; y < h; ++y) {
            uint8_t* dstRow = cap->bgra.data() + static_cast<size_t>(y) * rowBytes;
            const uint8_t* srcRow = src + static_cast<size_t>(y) * srcStride;
            std::memcpy(dstRow, srcRow, rowBytes);
            // Force opaque alpha = 255 in BGRX memory layout
            for (int x = 0; x < w; ++x) {
                dstRow[static_cast<size_t>(x) * 4u + 3u] = 255u;
            }
        }
        cap->received = true;
        return TRUE;
    }

    void EnsureThreadStarted() {
        std::lock_guard<std::mutex> lk(mu_);
        if (threadStarted_) return;
        stop_ = false;
        magInitDone_ = false;
        magInitOk_ = false;
        threadStarted_ = true;
        worker_ = std::thread([this]() { WorkerLoop(); });
    }

    static bool HasLocalPixelChange(
        const BackdropSnapshot& nextSnap,
        const BackdropSnapshot* prevSnap,
        POINT pt) noexcept {

        if (!prevSnap || !prevSnap->Valid()) return true;
        if (nextSnap.originX != prevSnap->originX ||
            nextSnap.originY != prevSnap->originY ||
            nextSnap.width != prevSnap->width ||
            nextSnap.height != prevSnap->height) {
            // Compare the 72x72 desktop neighborhood around `pt` in shared virtual-screen coordinates
            const int x0 = static_cast<int>(pt.x) - 36;
            const int y0 = static_cast<int>(pt.y) - 36;
            const int x1 = static_cast<int>(pt.x) + 36;
            const int y1 = static_cast<int>(pt.y) + 36;
            for (int sy = y0; sy <= y1; sy += 2) {
                const int nly = sy - nextSnap.originY;
                const int ply = sy - prevSnap->originY;
                if (nly < 0 || nly >= nextSnap.height || ply < 0 || ply >= prevSnap->height) return true;
                for (int sx = x0; sx <= x1; sx += 2) {
                    const int nlx = sx - nextSnap.originX;
                    const int plx = sx - prevSnap->originX;
                    if (nlx < 0 || nlx >= nextSnap.width || plx < 0 || plx >= prevSnap->width) return true;
                    const size_t nOff = (static_cast<size_t>(nly) * static_cast<size_t>(nextSnap.width) + static_cast<size_t>(nlx)) * 4u;
                    const size_t pOff = (static_cast<size_t>(ply) * static_cast<size_t>(prevSnap->width) + static_cast<size_t>(plx)) * 4u;
                    const int diff =
                        std::abs(static_cast<int>(nextSnap.bgra[nOff + 0]) - static_cast<int>(prevSnap->bgra[pOff + 0])) +
                        std::abs(static_cast<int>(nextSnap.bgra[nOff + 1]) - static_cast<int>(prevSnap->bgra[pOff + 1])) +
                        std::abs(static_cast<int>(nextSnap.bgra[nOff + 2]) - static_cast<int>(prevSnap->bgra[pOff + 2]));
                    if (diff > 6) return true;
                }
            }
            return false;
        }
        const int x0 = std::clamp(static_cast<int>(pt.x) - 36 - nextSnap.originX, 0, nextSnap.width - 1);
        const int y0 = std::clamp(static_cast<int>(pt.y) - 36 - nextSnap.originY, 0, nextSnap.height - 1);
        const int x1 = std::clamp(static_cast<int>(pt.x) + 36 - nextSnap.originX, 0, nextSnap.width - 1);
        const int y1 = std::clamp(static_cast<int>(pt.y) + 36 - nextSnap.originY, 0, nextSnap.height - 1);
        for (int ly = y0; ly <= y1; ly += 2) {
            const size_t row = static_cast<size_t>(ly) * static_cast<size_t>(nextSnap.width);
            for (int lx = x0; lx <= x1; lx += 2) {
                const size_t off = (row + static_cast<size_t>(lx)) * 4u;
                const int diff =
                    std::abs(static_cast<int>(nextSnap.bgra[off + 0]) - static_cast<int>(prevSnap->bgra[off + 0])) +
                    std::abs(static_cast<int>(nextSnap.bgra[off + 1]) - static_cast<int>(prevSnap->bgra[off + 1])) +
                    std::abs(static_cast<int>(nextSnap.bgra[off + 2]) - static_cast<int>(prevSnap->bgra[off + 2]));
                if (diff > 6) return true;
            }
        }
        return false;
    }

    void WorkerLoop() {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);

        const HRESULT comHr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        const bool comInited = SUCCEEDED(comHr);

        MagApi magApi{};
        bool magInited = false;
        if (magApi.Load() && magApi.init()) {
            magInited = true;
        }
        {
            std::lock_guard<std::mutex> lk(mu_);
            magInitOk_ = magInited;
            magInitDone_ = true;
        }
        initCv_.notify_all();

        // Register invisible host window class once
        constexpr wchar_t kMagHostClass[] = L"FluidCursorBackdropMagHost";
        WNDCLASSW hwc{};
        hwc.lpfnWndProc = DefWindowProcW;
        hwc.hInstance = GetModuleHandleW(nullptr);
        hwc.lpszClassName = kMagHostClass;
        RegisterClassW(&hwc);

        HWND hostWin = nullptr;
        HWND magWin = nullptr;
        bool magReady = false;
        uint64_t appliedExcludeGen = 0;

        // Clean fallback GDI BitBlt resources (ONLY used if Magnification fails AND WDA_EXCLUDEFROMCAPTURE is ON)
        HDC screenDC = nullptr;
        HDC memDC = nullptr;
        HBITMAP dibBmp = nullptr;
        HGDIOBJ oldBmp = nullptr;
        uint8_t* dibBits = nullptr;

        auto pumpStaMessages = []() {
            MSG m{};
            while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&m);
                DispatchMessageW(&m);
            }
        };

        auto releaseMagWindow = [&]() {
            if (magWin && magApi.setCallback) {
                magApi.setCallback(magWin, nullptr);
            }
            if (magWin) {
                DestroyWindow(magWin);
                magWin = nullptr;
            }
            if (hostWin) {
                DestroyWindow(hostWin);
                hostWin = nullptr;
            }
            pumpStaMessages();
            magReady = false;
            appliedExcludeGen = 0;
            usingMagExclude_.store(false, std::memory_order_release);
        };

        auto ensureMagWindow = [&](const std::vector<HWND>& excluded, uint64_t excludeGen) -> bool {
            if (!magInited) return false;
            if (!hostWin || !magWin || !magReady) {
                releaseMagWindow();
                // Unshown WS_POPUP host window (NO WS_VISIBLE -> IsWindowVisible == FALSE -> zero HDR/MPO impact)
                hostWin = CreateWindowExW(
                    WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                    kMagHostClass, L"", WS_POPUP,
                    0, 0, kPatchSize, kPatchSize,
                    nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
                if (!hostWin) return false;
                SetLayeredWindowAttributes(hostWin, 0, 0, LWA_ALPHA);

                magWin = CreateWindowW(
                    WC_MAGNIFIER, L"FCBackdropMag", WS_CHILD | WS_VISIBLE,
                    0, 0, kPatchSize, kPatchSize,
                    hostWin, nullptr, GetModuleHandleW(nullptr), nullptr);
                if (!magWin) {
                    releaseMagWindow();
                    return false;
                }
                if (magApi.setTransform) {
                    MAGTRANSFORM id{};
                    id.v[0][0] = 1.0f;
                    id.v[1][1] = 1.0f;
                    id.v[2][2] = 1.0f;
                    magApi.setTransform(magWin, &id);
                }
                if (!magApi.setCallback(magWin, StaticMagCallback)) {
                    releaseMagWindow();
                    return false;
                }
                magReady = true;
                appliedExcludeGen = 0;
            }
            if (appliedExcludeGen != excludeGen || appliedExcludeGen == 0) {
                std::vector<HWND> list;
                list.reserve(excluded.size() + 1);
                for (HWND h : excluded) {
                    if (h && IsWindow(h)) list.push_back(h);
                }
                list.push_back(hostWin);
                if (!magApi.setFilter(magWin, MW_FILTERMODE_EXCLUDE, static_cast<int>(list.size()), list.data())) {
                    releaseMagWindow();
                    return false;
                }
                // Pump WC_MAGNIFIER's STA messages and run one warmup source call so DWM commits
                // MW_FILTERMODE_EXCLUDE before the very first snapshot is published.
                auto pumpSta = []() {
                    MSG m{};
                    while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
                        TranslateMessage(&m);
                        DispatchMessageW(&m);
                    }
                };
                pumpSta();
                TlsCaptureTarget() = nullptr;
                RECT warmupRect{ 0, 0, kPatchSize, kPatchSize };
                magApi.setSource(magWin, warmupRect);
                pumpSta();
                Sleep(16);
                pumpSta();
                appliedExcludeGen = excludeGen ? excludeGen : 1;
            }
            usingMagExclude_.store(true, std::memory_order_release);
            return true;
        };

        auto releaseGdi = [&]() {
            if (memDC && oldBmp) {
                SelectObject(memDC, oldBmp);
                oldBmp = nullptr;
            }
            if (dibBmp) {
                DeleteObject(dibBmp);
                dibBmp = nullptr;
                dibBits = nullptr;
            }
            if (memDC) {
                DeleteDC(memDC);
                memDC = nullptr;
            }
            if (screenDC) {
                ReleaseDC(nullptr, screenDC);
                screenDC = nullptr;
            }
        };

        auto ensureGdi = [&]() -> bool {
            if (screenDC && memDC && dibBmp && dibBits) return true;
            releaseGdi();
            screenDC = GetDC(nullptr);
            if (!screenDC) return false;
            memDC = CreateCompatibleDC(screenDC);
            if (!memDC) {
                releaseGdi();
                return false;
            }
            BITMAPINFO bmi{};
            bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bmi.bmiHeader.biWidth = kPatchSize;
            bmi.bmiHeader.biHeight = -kPatchSize; // Top-down
            bmi.bmiHeader.biPlanes = 1;
            bmi.bmiHeader.biBitCount = 32;
            bmi.bmiHeader.biCompression = BI_RGB;
            void* bits = nullptr;
            dibBmp = CreateDIBSection(screenDC, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
            if (!dibBmp || !bits) {
                releaseGdi();
                return false;
            }
            oldBmp = SelectObject(memDC, dibBmp);
            dibBits = static_cast<uint8_t*>(bits);
            return true;
        };

        uint64_t seq = 0;
        ULONGLONG lastCaptureMs = 0;
        int consecutiveMagFailures = 0;
        std::shared_ptr<BackdropSnapshot> prevSnap;
        CaptureBuffer magCap{};
        magCap.bgra.reserve(static_cast<size_t>(kPatchSize) * static_cast<size_t>(kPatchSize) * 4u);

        for (;;) {
            // Drain any STA messages for the hidden magnifier host
            pumpStaMessages();

            POINT pt{};
            bool excludedFromCap = false;
            bool needReset = false;
            std::vector<HWND> excludedHwnds;
            uint64_t excludeGen = 0;
            std::function<void()> onChangedCopy;

            {
                std::unique_lock<std::mutex> lk(mu_);
                while (!stop_ && (!enabled_ || paused_)) {
                    const bool wasDisabled = !enabled_;
                    lk.unlock();
                    if (wasDisabled) {
                        releaseMagWindow();
                        releaseGdi();
                        prevSnap.reset();
                        lastCaptureMs = 0;
                        consecutiveMagFailures = 0;
                    }
                    lk.lock();
                    if (stop_ || (enabled_ && !paused_)) break;
                    cv_.wait(lk, [this]() { return stop_ || (enabled_ && !paused_); });
                }
                if (stop_) break;

                const ULONGLONG nowMs = GetTickCount64();
                const ULONGLONG idleMs = (nowMs >= lastMotionMs_) ? (nowMs - lastMotionMs_) : 0;
                const bool movedFar =
                    (std::abs(targetPt_.x - lastCapturedCenter_.x) > 80) ||
                    (std::abs(targetPt_.y - lastCapturedCenter_.y) > 80);

                // Progressive adaptive polling:
                // - Active large sweeps (>80px from cached center): cap at ~30 Hz (33 ms)
                // - Active small moves inside cached patch: no DWM hammer, refresh at 180 ms
                // - Resting 0..1.5s: 180 ms (~5.5 Hz); 1.5..6s: 400 ms; >6s idle: 800 ms (~1.25 Hz)
                DWORD targetIntervalMs = 800u;
                if (movedFar) {
                    targetIntervalMs = 33u;
                } else if (idleMs < 1500u) {
                    targetIntervalMs = 180u;
                } else if (idleMs < 6000u) {
                    targetIntervalMs = 400u;
                }

                const ULONGLONG elapsedMs = (lastCaptureMs != 0 && nowMs >= lastCaptureMs)
                    ? (nowMs - lastCaptureMs)
                    : targetIntervalMs;
                const DWORD waitMs = (needImmediate_ || displayReset_ || elapsedMs >= targetIntervalMs)
                    ? 0u
                    : static_cast<DWORD>(targetIntervalMs - elapsedMs);

                if (waitMs > 0u) {
                    cv_.wait_for(lk, std::chrono::milliseconds(waitMs), [this, lastCaptureMs]() {
                        if (stop_ || !enabled_ || paused_ || needImmediate_ || displayReset_) return true;
                        const bool farNow =
                            (std::abs(targetPt_.x - lastCapturedCenter_.x) > 80) ||
                            (std::abs(targetPt_.y - lastCapturedCenter_.y) > 80);
                        if (farNow) {
                            const ULONGLONG t = GetTickCount64();
                            if (lastCaptureMs == 0 || (t >= lastCaptureMs && t - lastCaptureMs >= 33u)) {
                                return true;
                            }
                        }
                        return false;
                    });
                }
                if (stop_) break;
                if (!enabled_ || paused_) continue;

                pt = targetPt_;
                excludedFromCap = excludedFromCapture_;
                needReset = displayReset_;
                displayReset_ = false;
                needImmediate_ = false;
                lastCapturedCenter_ = pt;
                excludedHwnds = excludedHwnds_;
                excludeGen = excludeGen_;
                onChangedCopy = onChanged_;
            }

            if (needReset) {
                // Only refresh GDI desktop DC & cached snapshot on display/workarea changes;
                // do NOT destroy/recreate WC_MAGNIFIER unnecessarily (avoids Magnification.dll handle churn!).
                releaseGdi();
                prevSnap.reset();
            }

            const int vLeft = GetSystemMetrics(SM_XVIRTUALSCREEN);
            const int vTop = GetSystemMetrics(SM_YVIRTUALSCREEN);
            const int vWidth = std::max(1, GetSystemMetrics(SM_CXVIRTUALSCREEN));
            const int vHeight = std::max(1, GetSystemMetrics(SM_CYVIRTUALSCREEN));
            const int capW = std::min(kPatchSize, vWidth);
            const int capH = std::min(kPatchSize, vHeight);
            const int maxX = vLeft + vWidth - capW;
            const int maxY = vTop + vHeight - capH;
            const int originX = std::clamp(static_cast<int>(pt.x) - capW / 2, vLeft, maxX);
            const int originY = std::clamp(static_cast<int>(pt.y) - capH / 2, vTop, maxY);

            auto nextSnap = std::make_shared<BackdropSnapshot>();
            bool captured = false;

            // Fast zero-D3D path: when WDA_EXCLUDEFROMCAPTURE is explicitly active on our overlay windows,
            // DWM already excludes FluidCursor from plain BitBlt(SRCCOPY) natively — skip WC_MAGNIFIER
            // entirely to save ~60 MB of Magnification/D3D11 private driver memory and ~15 threads!
            if (excludedFromCap) {
                releaseMagWindow();
                consecutiveMagFailures = 0;
                if (ensureGdi()) {
                    if (BitBlt(memDC, 0, 0, capW, capH, screenDC, originX, originY, SRCCOPY)) {
                        nextSnap->originX = originX;
                        nextSnap->originY = originY;
                        nextSnap->width = capW;
                        nextSnap->height = capH;
                        nextSnap->seq = ++seq;
                        const size_t dstRowBytes = static_cast<size_t>(capW) * 4u;
                        const size_t srcStride = static_cast<size_t>(kPatchSize) * 4u;
                        nextSnap->bgra.resize(dstRowBytes * static_cast<size_t>(capH));
                        for (int y = 0; y < capH; ++y) {
                            uint8_t* dstRow = nextSnap->bgra.data() + static_cast<size_t>(y) * dstRowBytes;
                            const uint8_t* srcRow = dibBits + static_cast<size_t>(y) * srcStride;
                            std::memcpy(dstRow, srcRow, dstRowBytes);
                            for (int x = 0; x < capW; ++x) dstRow[static_cast<size_t>(x) * 4u + 3u] = 255u;
                        }
                        captured = true;
                    } else {
                        releaseGdi();
                    }
                }
            } else {
                releaseGdi();
            }

            // Primary path when WDA_EXCLUDEFROMCAPTURE is OFF (default, Instant-Replay safe):
            // DWM Magnification MW_FILTERMODE_EXCLUDE (zero self-capture, zero WDA DRM flag!)
            if (!captured && ensureMagWindow(excludedHwnds, excludeGen)) {
                magCap.received = false;
                magCap.reqOriginX = originX;
                magCap.reqOriginY = originY;
                TlsCaptureTarget() = &magCap;
                RECT srcRect{ originX, originY, originX + capW, originY + capH };
                const BOOL ok = magApi.setSource(magWin, srcRect);
                TlsCaptureTarget() = nullptr;
                // Drain internal STA notifications right after MagSetWindowSource so Magnification.dll
                // releases per-frame DWM composition handles promptly.
                pumpStaMessages();

                if (ok && magCap.received && magCap.width > 0 && magCap.height > 0) {
                    nextSnap->originX = magCap.originX;
                    nextSnap->originY = magCap.originY;
                    nextSnap->width = magCap.width;
                    nextSnap->height = magCap.height;
                    nextSnap->seq = ++seq;
                    nextSnap->bgra = magCap.bgra;
                    captured = true;
                    consecutiveMagFailures = 0;
                } else if (++consecutiveMagFailures >= 3) {
                    releaseMagWindow();
                    consecutiveMagFailures = 0;
                }
            }

            lastCaptureMs = GetTickCount64();
            if (!captured) {
                continue;
            }

            const bool changed = HasLocalPixelChange(*nextSnap, prevSnap.get(), pt);
            prevSnap = nextSnap;
            {
                std::lock_guard<std::mutex> slk(snapMu_);
                latestSnap_ = nextSnap;
            }

            if (changed && onChangedCopy) {
                onChangedCopy();
            }
        }

        releaseMagWindow();
        releaseGdi();
        if (magInited && magApi.uninit) {
            magApi.uninit();
        }
        magApi.Unload();
        if (comInited) {
            CoUninitialize();
        }
    }

    mutable std::mutex mu_;
    std::condition_variable cv_;
    std::condition_variable initCv_;
    std::thread worker_;
    bool threadStarted_ = false;
    bool magInitDone_ = false;
    bool magInitOk_ = false;
    bool enabled_ = false;
    bool paused_ = false;
    bool stop_ = false;
    bool displayReset_ = false;
    bool needImmediate_ = false;
    bool excludedFromCapture_ = false;
    POINT targetPt_{ 0, 0 };
    POINT lastCapturedCenter_{ -100000, -100000 };
    ULONGLONG lastMotionMs_ = 0;
    std::vector<HWND> excludedHwnds_;
    uint64_t excludeGen_ = 1;
    std::function<void()> onChanged_;
    std::atomic<bool> usingMagExclude_{ false };

    mutable std::mutex snapMu_;
    std::shared_ptr<const BackdropSnapshot> latestSnap_;
};

} // namespace fc
