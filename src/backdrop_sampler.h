#pragma once

#include <Windows.h>

#include <algorithm>
#include <array>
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

// Lightweight asynchronous desktop patch sampler for subpixel anti-aliased real-time cursor inversion.
// - Allocates ZERO threads and ZERO memory while realInvertCursor is disabled.
// - Captures a 512x512 (~1 MiB) screen-space patch (~6 ms off-thread BitBlt, 0 ms render-thread stall).
// - When WDA_EXCLUDEFROMCAPTURE is active, DWM natively excludes our overlay from BitBlt(SRCCOPY).
// - When WDA_NONE is active (default for NVIDIA Instant Replay compatibility, OBS, or Apollo):
//   tracks a sliding ~140 ms history of ALL actually submitted overlay tiles (cursor, glow, shadow,
//   and high-speed trail) so BitBlt NEVER captures FluidCursor's own blue/cyan glow or trail as
//   "clean" desktop background, and uses robust ring-median fallback on uniform backgrounds so
//   nearby colored UI badges never smear tint artifacts into the inverted cursor.
class BackdropSampler {
public:
    static constexpr int kPatchSize = 512;
    static constexpr ULONGLONG kMaskHistoryMs = 140;

    BackdropSampler() = default;
    ~BackdropSampler() { Shutdown(); }

    BackdropSampler(const BackdropSampler&) = delete;
    BackdropSampler& operator=(const BackdropSampler&) = delete;

    // Pure deterministic reconstruction helper (exposed for direct unit testing).
    // Given a raw captured BGRX patch `dibBits` (patchSize x patchSize) that may include FluidCursor's
    // own overlay inside `overlayMasks` / `headMask`, reconstructs clean desktop pixels into `outBgra`
    // and updates `outCleanMask` (1 = verified unoccluded desktop pixel, 0 = reconstructed fallback).
    static void ReconstructMaskedPatch(
        const uint8_t* dibBits,
        int originX,
        int originY,
        int patchSize,
        const std::vector<RECT>& overlayMasks,
        const RECT& headMask,
        const BackdropSnapshot* prevSnap,
        const std::vector<uint8_t>& prevCleanMask,
        uint8_t* outBgra,
        std::vector<uint8_t>& outCleanMask) {

        const size_t pixelCount = static_cast<size_t>(patchSize) * static_cast<size_t>(patchSize);
        const size_t byteCount = pixelCount * 4u;
        std::memcpy(outBgra, dibBits, byteCount);
        outCleanMask.assign(pixelCount, 1u);

        std::vector<uint8_t> masked(pixelCount, 0u);
        RECT unionLocal{ patchSize, patchSize, 0, 0 };
        bool anyMasked = false;

        auto markRect = [&](const RECT& r) {
            if (RectEmpty(r)) return;
            const int l = std::clamp(static_cast<int>(r.left) - originX, 0, patchSize);
            const int t = std::clamp(static_cast<int>(r.top) - originY, 0, patchSize);
            const int ri = std::clamp(static_cast<int>(r.right) - originX, 0, patchSize);
            const int b = std::clamp(static_cast<int>(r.bottom) - originY, 0, patchSize);
            if (ri <= l || b <= t) return;
            anyMasked = true;
            unionLocal.left = std::min(unionLocal.left, static_cast<LONG>(l));
            unionLocal.top = std::min(unionLocal.top, static_cast<LONG>(t));
            unionLocal.right = std::max(unionLocal.right, static_cast<LONG>(ri));
            unionLocal.bottom = std::max(unionLocal.bottom, static_cast<LONG>(b));
            const size_t span = static_cast<size_t>(ri - l);
            for (int y = t; y < b; ++y) {
                std::memset(masked.data() + static_cast<size_t>(y) * static_cast<size_t>(patchSize) + l, 1, span);
            }
        };

        for (const RECT& r : overlayMasks) {
            markRect(r);
        }
        markRect(headMask);

        if (!anyMasked) return;

        // Choose ring reference box: tight headMask if inside patch, otherwise unionLocal.
        RECT ringBox = unionLocal;
        if (!RectEmpty(headMask)) {
            const int hl = std::clamp(static_cast<int>(headMask.left) - originX, 0, patchSize);
            const int ht = std::clamp(static_cast<int>(headMask.top) - originY, 0, patchSize);
            const int hr = std::clamp(static_cast<int>(headMask.right) - originX, 0, patchSize);
            const int hb = std::clamp(static_cast<int>(headMask.bottom) - originY, 0, patchSize);
            if (hr > hl && hb > ht) {
                ringBox = { hl, ht, hr, hb };
            }
        }

        // Sample clean UNMASKED pixels in a 2..5 px ring outside ringBox to:
        //  1) Detect abrupt scene switches / scrolling underneath a stationary cursor (borderShifted).
        //  2) Compute a robust channel-wise median color & uniformity ratio so uniform solid
        //     backgrounds ignore isolated nearby colored UI pills/letters instead of smearing them!
        const bool hasPrev = (prevSnap && prevSnap->Valid() &&
                              prevCleanMask.size() == static_cast<size_t>(prevSnap->width) * static_cast<size_t>(prevSnap->height));
        int borderTested = 0;
        int borderChanged = 0;
        std::vector<uint8_t> ringR;
        std::vector<uint8_t> ringG;
        std::vector<uint8_t> ringB;
        ringR.reserve(128);
        ringG.reserve(128);
        ringB.reserve(128);

        auto probeRingPx = [&](int lx, int ly) {
            if (lx < 0 || lx >= patchSize || ly < 0 || ly >= patchSize) return;
            const size_t idx = static_cast<size_t>(ly) * static_cast<size_t>(patchSize) + static_cast<size_t>(lx);
            if (masked[idx]) return;
            const size_t cOff = idx * 4u;
            const uint8_t b = dibBits[cOff + 0];
            const uint8_t g = dibBits[cOff + 1];
            const uint8_t r = dibBits[cOff + 2];
            ringB.push_back(b);
            ringG.push_back(g);
            ringR.push_back(r);

            if (hasPrev) {
                const int sx = originX + lx;
                const int sy = originY + ly;
                const int plx = sx - prevSnap->originX;
                const int ply = sy - prevSnap->originY;
                if (plx >= 0 && plx < prevSnap->width && ply >= 0 && ply < prevSnap->height) {
                    const size_t pIdx = static_cast<size_t>(ply) * static_cast<size_t>(prevSnap->width) + static_cast<size_t>(plx);
                    if (prevCleanMask[pIdx]) {
                        const size_t pOff = pIdx * 4u;
                        const int dB = std::abs(static_cast<int>(b) - static_cast<int>(prevSnap->bgra[pOff + 0]));
                        const int dG = std::abs(static_cast<int>(g) - static_cast<int>(prevSnap->bgra[pOff + 1]));
                        const int dR = std::abs(static_cast<int>(r) - static_cast<int>(prevSnap->bgra[pOff + 2]));
                        ++borderTested;
                        if (dB + dG + dR > 36) ++borderChanged;
                    }
                }
            }
        };

        const int stepX = std::max(2, static_cast<int>((ringBox.right - ringBox.left) / 24));
        const int stepY = std::max(2, static_cast<int>((ringBox.bottom - ringBox.top) / 24));
        for (int off : { 2, 5 }) {
            for (int lx = ringBox.left - off; lx <= ringBox.right + off; lx += stepX) {
                probeRingPx(lx, ringBox.top - off);
                probeRingPx(lx, ringBox.bottom + off);
            }
            for (int ly = ringBox.top; ly <= ringBox.bottom; ly += stepY) {
                probeRingPx(ringBox.left - off, ly);
                probeRingPx(ringBox.right + off, ly);
            }
        }

        const bool borderShifted = (borderTested >= 10 && borderChanged * 100 >= borderTested * 35);

        uint8_t medR = 0, medG = 0, medB = 0;
        float ringUniformRatio = 0.0f;
        const size_t ringCount = ringR.size();
        if (ringCount >= 4) {
            std::vector<uint8_t> sr = ringR;
            std::vector<uint8_t> sg = ringG;
            std::vector<uint8_t> sb = ringB;
            const size_t mid = ringCount / 2;
            std::nth_element(sr.begin(), sr.begin() + static_cast<ptrdiff_t>(mid), sr.end());
            std::nth_element(sg.begin(), sg.begin() + static_cast<ptrdiff_t>(mid), sg.end());
            std::nth_element(sb.begin(), sb.begin() + static_cast<ptrdiff_t>(mid), sb.end());
            medR = sr[mid];
            medG = sg[mid];
            medB = sb[mid];
            int inliers = 0;
            for (size_t i = 0; i < ringCount; ++i) {
                const int d = std::abs(static_cast<int>(ringR[i]) - static_cast<int>(medR)) +
                              std::abs(static_cast<int>(ringG[i]) - static_cast<int>(medG)) +
                              std::abs(static_cast<int>(ringB[i]) - static_cast<int>(medB));
                if (d <= 22) ++inliers;
            }
            ringUniformRatio = static_cast<float>(inliers) / static_cast<float>(ringCount);
        }
        const bool ringMostlyUniform = (ringCount >= 8 && ringUniformRatio >= 0.65f);

        auto sampleUnmaskedEdgeMedian = [&](int lx, int ly, uint8_t& outR, uint8_t& outG, uint8_t& outB) {
            // Find nearest unmasked pixel outward in the 4 cardinal directions, collecting up to 4 samples
            std::array<uint8_t, 5> sr{};
            std::array<uint8_t, 5> sg{};
            std::array<uint8_t, 5> sb{};
            int cnt = 0;

            auto scanDir = [&](int dx, int dy) {
                // Jump straight to the outer edge of unionLocal along this ray, then step up to 10 px
                int x = lx;
                int y = ly;
                if (dx < 0) x = std::max(0, static_cast<int>(unionLocal.left) - 1);
                else if (dx > 0) x = std::min(patchSize - 1, static_cast<int>(unionLocal.right));
                else if (dy < 0) y = std::max(0, static_cast<int>(unionLocal.top) - 1);
                else if (dy > 0) y = std::min(patchSize - 1, static_cast<int>(unionLocal.bottom));

                for (int s = 0; s < 10; ++s) {
                    if (x < 0 || x >= patchSize || y < 0 || y >= patchSize) break;
                    const size_t idx = static_cast<size_t>(y) * static_cast<size_t>(patchSize) + static_cast<size_t>(x);
                    if (!masked[idx]) {
                        const size_t off = idx * 4u;
                        sb[static_cast<size_t>(cnt)] = dibBits[off + 0];
                        sg[static_cast<size_t>(cnt)] = dibBits[off + 1];
                        sr[static_cast<size_t>(cnt)] = dibBits[off + 2];
                        ++cnt;
                        return;
                    }
                    x += dx;
                    y += dy;
                }
            };

            const int dL = lx - unionLocal.left;
            const int dR = (unionLocal.right - 1) - lx;
            const int dT = ly - unionLocal.top;
            const int dB = (unionLocal.bottom - 1) - ly;
            if (std::min(dL, dR) <= std::min(dT, dB)) {
                scanDir(dL <= dR ? -1 : 1, 0);
                scanDir(0, dT <= dB ? -1 : 1);
                scanDir(0, dT <= dB ? 1 : -1);
            } else {
                scanDir(0, dT <= dB ? -1 : 1);
                scanDir(dL <= dR ? -1 : 1, 0);
                scanDir(dL <= dR ? 1 : -1, 0);
            }

            if (cnt > 0) {
                std::sort(sr.begin(), sr.begin() + cnt);
                std::sort(sg.begin(), sg.begin() + cnt);
                std::sort(sb.begin(), sb.begin() + cnt);
                const int m = cnt / 2;
                outR = sr[static_cast<size_t>(m)];
                outG = sg[static_cast<size_t>(m)];
                outB = sb[static_cast<size_t>(m)];
            } else if (ringCount > 0) {
                outR = medR;
                outG = medG;
                outB = medB;
            } else {
                const size_t off = (static_cast<size_t>(ly) * static_cast<size_t>(patchSize) + static_cast<size_t>(lx)) * 4u;
                outB = dibBits[off + 0];
                outG = dibBits[off + 1];
                outR = dibBits[off + 2];
            }
        };

        for (int ly = unionLocal.top; ly < unionLocal.bottom; ++ly) {
            const int sy = originY + ly;
            const size_t rowBase = static_cast<size_t>(ly) * static_cast<size_t>(patchSize);
            for (int lx = unionLocal.left; lx < unionLocal.right; ++lx) {
                const size_t dstPx = rowBase + static_cast<size_t>(lx);
                if (!masked[dstPx]) continue;

                const size_t dstOff = dstPx * 4u;
                bool copiedClean = false;
                if (!borderShifted && hasPrev) {
                    const int sx = originX + lx;
                    const int plx = sx - prevSnap->originX;
                    const int ply = sy - prevSnap->originY;
                    if (plx >= 0 && plx < prevSnap->width && ply >= 0 && ply < prevSnap->height) {
                        const size_t pIdx = static_cast<size_t>(ply) * static_cast<size_t>(prevSnap->width) + static_cast<size_t>(plx);
                        if (prevCleanMask[pIdx]) {
                            const size_t pOff = pIdx * 4u;
                            outBgra[dstOff + 0] = prevSnap->bgra[pOff + 0];
                            outBgra[dstOff + 1] = prevSnap->bgra[pOff + 1];
                            outBgra[dstOff + 2] = prevSnap->bgra[pOff + 2];
                            outBgra[dstOff + 3] = 255;
                            outCleanMask[dstPx] = 1u;
                            copiedClean = true;
                        }
                    }
                }
                if (!copiedClean) {
                    uint8_t fr = medR, fg = medG, fb = medB;
                    if (!ringMostlyUniform) {
                        sampleUnmaskedEdgeMedian(lx, ly, fr, fg, fb);
                    }
                    outBgra[dstOff + 0] = fb;
                    outBgra[dstOff + 1] = fg;
                    outBgra[dstOff + 2] = fr;
                    outBgra[dstOff + 3] = 255;
                    outCleanMask[dstPx] = 0u;
                }
            }
        }
    }

    void SetChangeCallback(std::function<void()> cb) {
        std::lock_guard<std::mutex> lk(mu_);
        onChanged_ = std::move(cb);
    }

    void SetEnabled(bool enabled) {
        if (enabled == enabled_) return;
        enabled_ = enabled;
        if (enabled) {
            {
                std::lock_guard<std::mutex> lk(mu_);
                stop_ = false;
                needImmediate_ = true;
                displayReset_ = true;
                maskHistory_.clear();
                curHeadMask_ = {};
            }
            worker_ = std::thread([this]() { WorkerLoop(); });
        } else {
            Shutdown();
        }
    }

    void SetPaused(bool paused) {
        if (!enabled_) return;
        bool notify = false;
        {
            std::lock_guard<std::mutex> lk(mu_);
            if (paused_ != paused) {
                paused_ = paused;
                if (paused_) {
                    maskHistory_.clear();
                    curHeadMask_ = {};
                } else {
                    needImmediate_ = true;
                }
                notify = true;
            }
        }
        if (notify) cv_.notify_one();
    }

    void NotifyDisplayChanged() {
        if (!enabled_) return;
        {
            std::lock_guard<std::mutex> lk(mu_);
            displayReset_ = true;
            needImmediate_ = true;
            maskHistory_.clear();
        }
        cv_.notify_one();
    }

    void RecordSubmittedMasks(const std::vector<RECT>& submittedTiles) {
        if (!enabled_ || submittedTiles.empty()) return;
        const ULONGLONG nowMs = GetTickCount64();
        std::lock_guard<std::mutex> lk(mu_);
        PruneMasksLocked(nowMs);
        for (const RECT& raw : submittedTiles) {
            if (RectEmpty(raw)) continue;
            RECT expanded{ raw.left - 4, raw.top - 4, raw.right + 4, raw.bottom + 4 };
            AppendMaskLocked(expanded, nowMs);
        }
    }

    void UpdateHint(POINT cursorPt, bool excludedFromCapture, const RECT& cursorMaskRect, bool isMoving,
                    const std::vector<RECT>* extraOverlayMasks = nullptr) {
        if (!enabled_) return;
        const ULONGLONG nowMs = GetTickCount64();
        bool wake = false;
        {
            std::lock_guard<std::mutex> lk(mu_);
            const bool movedFar =
                (std::abs(cursorPt.x - lastCapturedCenter_.x) > 28) ||
                (std::abs(cursorPt.y - lastCapturedCenter_.y) > 28);
            const bool posChanged = (cursorPt.x != targetPt_.x || cursorPt.y != targetPt_.y);
            targetPt_ = cursorPt;
            excludedFromCapture_ = excludedFromCapture;
            curHeadMask_ = cursorMaskRect;

            PruneMasksLocked(nowMs);
            if (!RectEmpty(cursorMaskRect)) {
                AppendMaskLocked(cursorMaskRect, nowMs);
            }
            if (extraOverlayMasks) {
                for (const RECT& raw : *extraOverlayMasks) {
                    if (RectEmpty(raw)) continue;
                    RECT expanded{ raw.left - 4, raw.top - 4, raw.right + 4, raw.bottom + 4 };
                    AppendMaskLocked(expanded, nowMs);
                }
            }

            if (isMoving || posChanged) {
                lastMotionMs_ = nowMs;
            }
            if (movedFar) {
                needImmediate_ = true;
                wake = true;
            }
        }
        if (wake) cv_.notify_one();
    }

    std::shared_ptr<const BackdropSnapshot> GetSnapshot() const {
        std::lock_guard<std::mutex> lk(snapMu_);
        return latestSnap_;
    }

    void Shutdown() {
        {
            std::lock_guard<std::mutex> lk(mu_);
            stop_ = true;
            maskHistory_.clear();
            curHeadMask_ = {};
        }
        cv_.notify_all();
        if (worker_.joinable()) {
            worker_.join();
        }
        enabled_ = false;
        paused_ = false;
        {
            std::lock_guard<std::mutex> lk(snapMu_);
            latestSnap_.reset();
        }
    }

private:
    struct TimedMask {
        RECT rect{};
        ULONGLONG timeMs = 0;
    };

    static bool RectEmpty(const RECT& r) noexcept {
        return r.right <= r.left || r.bottom <= r.top;
    }

    static bool RectNearOrOverlap(const RECT& a, const RECT& b, LONG margin) noexcept {
        return a.left <= b.right + margin && a.right + margin >= b.left &&
               a.top <= b.bottom + margin && a.bottom + margin >= b.top;
    }

    static RECT UnionRectSafe(const RECT& a, const RECT& b) noexcept {
        if (RectEmpty(a)) return b;
        if (RectEmpty(b)) return a;
        return {
            std::min(a.left, b.left),
            std::min(a.top, b.top),
            std::max(a.right, b.right),
            std::max(a.bottom, b.bottom)
        };
    }

    void PruneMasksLocked(ULONGLONG nowMs) {
        size_t write = 0;
        for (size_t i = 0; i < maskHistory_.size(); ++i) {
            if (nowMs >= maskHistory_[i].timeMs && (nowMs - maskHistory_[i].timeMs) <= kMaskHistoryMs) {
                maskHistory_[write++] = maskHistory_[i];
            }
        }
        maskHistory_.resize(write);
    }

    void AppendMaskLocked(const RECT& r, ULONGLONG nowMs) {
        if (RectEmpty(r)) return;
        // Coalesce recent overlapping masks within a 16ms frame bucket to keep the history compact
        for (size_t i = maskHistory_.size(); i > 0; --i) {
            TimedMask& m = maskHistory_[i - 1];
            if (nowMs >= m.timeMs && (nowMs - m.timeMs) <= 16 && RectNearOrOverlap(m.rect, r, 8)) {
                m.rect = UnionRectSafe(m.rect, r);
                m.timeMs = nowMs;
                return;
            }
        }
        if (maskHistory_.size() >= 32) {
            maskHistory_.erase(maskHistory_.begin());
        }
        maskHistory_.push_back({ r, nowMs });
    }

    void WorkerLoop() {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);

        HDC screenDC = nullptr;
        HDC memDC = nullptr;
        HBITMAP dibBmp = nullptr;
        HGDIOBJ oldBmp = nullptr;
        uint8_t* dibBits = nullptr;

        auto releaseGdi = [&]() {
            if (memDC && oldBmp) {
                SelectObject(memDC, oldBmp);
                oldBmp = nullptr;
            }
            if (dibBmp) {
                DeleteObject(dibBmp);
                dibBmp = nullptr;
            }
            if (memDC) {
                DeleteDC(memDC);
                memDC = nullptr;
            }
            if (screenDC) {
                ReleaseDC(nullptr, screenDC);
                screenDC = nullptr;
            }
            dibBits = nullptr;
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
            BITMAPINFO bi{};
            bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bi.bmiHeader.biWidth = kPatchSize;
            bi.bmiHeader.biHeight = -kPatchSize; // top-down 32bpp BGRX
            bi.bmiHeader.biPlanes = 1;
            bi.bmiHeader.biBitCount = 32;
            bi.bmiHeader.biCompression = BI_RGB;
            void* bits = nullptr;
            dibBmp = CreateDIBSection(memDC, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
            if (!dibBmp || !bits) {
                releaseGdi();
                return false;
            }
            oldBmp = SelectObject(memDC, dibBmp);
            dibBits = static_cast<uint8_t*>(bits);
            return true;
        };

        std::shared_ptr<BackdropSnapshot> prevSnap;
        std::vector<uint8_t> prevCleanMask;
        std::vector<RECT> snapshotMasks;
        snapshotMasks.reserve(36);
        uint64_t seq = 0;

        for (;;) {
            POINT targetPt{};
            bool excluded = true;
            RECT headMask{};
            bool resetGdi = false;
            std::function<void()> cbCopy;

            {
                std::unique_lock<std::mutex> lk(mu_);
                auto waitDur = [&]() -> std::chrono::milliseconds {
                    const ULONGLONG now = GetTickCount64();
                    if (now - lastMotionMs_ < 450) {
                        return std::chrono::milliseconds(16);
                    }
                    return std::chrono::milliseconds(45);
                };

                if (stop_) break;
                if (paused_) {
                    cv_.wait(lk, [&]() { return stop_ || !paused_; });
                    if (stop_) break;
                } else if (!needImmediate_ && seq > 0) {
                    cv_.wait_for(lk, waitDur(), [&]() { return stop_ || paused_ || needImmediate_; });
                    if (stop_) break;
                    if (paused_) continue;
                }

                needImmediate_ = false;
                resetGdi = displayReset_;
                displayReset_ = false;
                targetPt = targetPt_;
                excluded = excludedFromCapture_;
                headMask = curHeadMask_;
                cbCopy = onChanged_;
            }

            if (resetGdi) {
                releaseGdi();
                prevSnap.reset();
                prevCleanMask.clear();
            }
            if (!ensureGdi()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(30));
                continue;
            }

            const int vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
            const int vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
            const int vw = std::max(GetSystemMetrics(SM_CXVIRTUALSCREEN), 1);
            const int vh = std::max(GetSystemMetrics(SM_CYVIRTUALSCREEN), 1);

            const int maxOx = std::max(vx, vx + vw - kPatchSize);
            const int maxOy = std::max(vy, vy + vh - kPatchSize);
            const int originX = std::clamp(static_cast<int>(targetPt.x) - kPatchSize / 2, vx, maxOx);
            const int originY = std::clamp(static_cast<int>(targetPt.y) - kPatchSize / 2, vy, maxOy);

            if (!BitBlt(memDC, 0, 0, kPatchSize, kPatchSize, screenDC, originX, originY, SRCCOPY)) {
                releaseGdi();
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
                continue;
            }

            // Collect all overlay masks submitted BEFORE and DURING BitBlt so no mid-capture tile leaks!
            snapshotMasks.clear();
            if (!excluded) {
                const ULONGLONG postBltMs = GetTickCount64();
                std::lock_guard<std::mutex> lk(mu_);
                PruneMasksLocked(postBltMs);
                for (const TimedMask& tm : maskHistory_) {
                    snapshotMasks.push_back(tm.rect);
                }
                if (!RectEmpty(curHeadMask_)) {
                    headMask = curHeadMask_;
                    snapshotMasks.push_back(curHeadMask_);
                }
            }

            auto nextSnap = std::make_shared<BackdropSnapshot>();
            nextSnap->originX = originX;
            nextSnap->originY = originY;
            nextSnap->width = kPatchSize;
            nextSnap->height = kPatchSize;
            nextSnap->seq = ++seq;
            const size_t byteCount = static_cast<size_t>(kPatchSize) * static_cast<size_t>(kPatchSize) * 4u;
            nextSnap->bgra.resize(byteCount);

            std::vector<uint8_t> nextCleanMask;
            if (excluded || snapshotMasks.empty()) {
                std::memcpy(nextSnap->bgra.data(), dibBits, byteCount);
                nextCleanMask.assign(static_cast<size_t>(kPatchSize) * static_cast<size_t>(kPatchSize), 1u);
            } else {
                ReconstructMaskedPatch(
                    dibBits, originX, originY, kPatchSize,
                    snapshotMasks, headMask,
                    prevSnap.get(), prevCleanMask,
                    nextSnap->bgra.data(), nextCleanMask);
            }

            // Detect whether pixels near the cursor changed so stationary cursors over dynamic
            // video/UI wake the render thread immediately while static desktops stay 0% idle.
            bool localChanged = (!prevSnap || !prevSnap->Valid());
            if (!localChanged) {
                const int cx = static_cast<int>(targetPt.x);
                const int cy = static_cast<int>(targetPt.y);
                constexpr int kCheckHalf = 48;
                for (int sy = cy - kCheckHalf; sy <= cy + kCheckHalf && !localChanged; sy += 2) {
                    const int ny = sy - originY;
                    const int py = sy - prevSnap->originY;
                    if (ny < 0 || ny >= kPatchSize || py < 0 || py >= prevSnap->height) continue;
                    for (int sx = cx - kCheckHalf; sx <= cx + kCheckHalf; sx += 2) {
                        const int nx = sx - originX;
                        const int px = sx - prevSnap->originX;
                        if (nx < 0 || nx >= kPatchSize || px < 0 || px >= prevSnap->width) continue;
                        const size_t nOff = (static_cast<size_t>(ny) * static_cast<size_t>(kPatchSize) + static_cast<size_t>(nx)) * 4u;
                        const size_t pOff = (static_cast<size_t>(py) * static_cast<size_t>(prevSnap->width) + static_cast<size_t>(px)) * 4u;
                        if (std::abs(static_cast<int>(nextSnap->bgra[nOff + 0]) - static_cast<int>(prevSnap->bgra[pOff + 0])) > 4 ||
                            std::abs(static_cast<int>(nextSnap->bgra[nOff + 1]) - static_cast<int>(prevSnap->bgra[pOff + 1])) > 4 ||
                            std::abs(static_cast<int>(nextSnap->bgra[nOff + 2]) - static_cast<int>(prevSnap->bgra[pOff + 2])) > 4) {
                            localChanged = true;
                            break;
                        }
                    }
                }
            }

            prevSnap = nextSnap;
            prevCleanMask = std::move(nextCleanMask);

            {
                std::lock_guard<std::mutex> lk(snapMu_);
                latestSnap_ = nextSnap;
            }
            {
                std::lock_guard<std::mutex> lk(mu_);
                lastCapturedCenter_ = { originX + kPatchSize / 2, originY + kPatchSize / 2 };
            }

            if (localChanged && cbCopy) {
                cbCopy();
            }
        }

        releaseGdi();
    }

    bool enabled_ = false;
    bool paused_ = false;
    bool stop_ = false;
    bool needImmediate_ = false;
    bool displayReset_ = false;
    bool excludedFromCapture_ = false;

    POINT targetPt_{ 0, 0 };
    POINT lastCapturedCenter_{ -100000, -100000 };
    RECT curHeadMask_{};
    std::vector<TimedMask> maskHistory_;
    ULONGLONG lastMotionMs_ = 0;

    std::function<void()> onChanged_;
    std::mutex mu_;
    std::condition_variable cv_;
    mutable std::mutex snapMu_;
    std::shared_ptr<const BackdropSnapshot> latestSnap_;
    std::thread worker_;
};

} // namespace fc
