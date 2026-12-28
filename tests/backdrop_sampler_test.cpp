#include "../src/backdrop_sampler.h"

#include <dwmapi.h>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "ole32.lib")

namespace {

int g_failures = 0;

void Check(bool cond, const char* msg) {
    if (!cond) {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        ++g_failures;
    }
}

void PumpFrames(int n) {
    for (int i = 0; i < n; ++i) {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        Sleep(16);
        DwmFlush();
    }
}

} // namespace

int main() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    // 1. Create a known 3-stripe background window at (80, 80) 300x200:
    //    Dark gray (30,32,36) | Blue pill (80,140,255) | Light white (242,244,248)
    WNDCLASSW bgWc{};
    bgWc.lpfnWndProc = [](HWND h, UINT m, WPARAM w, LPARAM l) -> LRESULT {
        if (m == WM_PAINT) {
            PAINTSTRUCT ps{};
            HDC dc = BeginPaint(h, &ps);
            RECT r1{ 0, 0, 100, 200 }, r2{ 100, 0, 180, 200 }, r3{ 180, 0, 300, 200 };
            HBRUSH b1 = CreateSolidBrush(RGB(30, 32, 36));
            HBRUSH b2 = CreateSolidBrush(RGB(80, 140, 255));
            HBRUSH b3 = CreateSolidBrush(RGB(242, 244, 248));
            FillRect(dc, &r1, b1);
            FillRect(dc, &r2, b2);
            FillRect(dc, &r3, b3);
            DeleteObject(b1); DeleteObject(b2); DeleteObject(b3);
            EndPaint(h, &ps);
            return 0;
        }
        return DefWindowProcW(h, m, w, l);
    };
    bgWc.hInstance = GetModuleHandleW(nullptr);
    bgWc.lpszClassName = L"FCBackdropTestBg";
    RegisterClassW(&bgWc);

    HWND bgWin = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        L"FCBackdropTestBg", L"", WS_POPUP | WS_VISIBLE,
        80, 80, 300, 200, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    UpdateWindow(bgWin);

    // 2. Place a bright magenta WS_EX_LAYERED | WS_EX_TOPMOST overlay directly ON TOP of bgWin
    //    WITHOUT setting WDA_EXCLUDEFROMCAPTURE (exact default FluidCursor mode!).
    WNDCLASSW ovWc{};
    ovWc.lpfnWndProc = DefWindowProcW;
    ovWc.hInstance = GetModuleHandleW(nullptr);
    ovWc.lpszClassName = L"FCBackdropTestOv";
    RegisterClassW(&ovWc);

    HWND ovWin = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        L"FCBackdropTestOv", L"", WS_POPUP | WS_VISIBLE,
        100, 100, 260, 160, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    {
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = 260;
        bmi.bmiHeader.biHeight = -160;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        HDC sdc = GetDC(nullptr);
        HDC mdc = CreateCompatibleDC(sdc);
        HBITMAP dib = CreateDIBSection(sdc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
        HGDIOBJ old = SelectObject(mdc, dib);
        uint8_t* p = static_cast<uint8_t*>(bits);
        for (int i = 0; i < 260 * 160; ++i) {
            p[i * 4 + 0] = 210; // B
            p[i * 4 + 1] = 15;  // G
            p[i * 4 + 2] = 255; // R (vivid magenta!)
            p[i * 4 + 3] = 255; // A
        }
        POINT dst{ 100, 100 }, src{ 0, 0 };
        SIZE sz{ 260, 160 };
        BLENDFUNCTION bf{ AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
        UpdateLayeredWindow(ovWin, sdc, &dst, &sz, mdc, &src, 0, &bf, ULW_ALPHA);
        SelectObject(mdc, old);
        DeleteObject(dib);
        DeleteDC(mdc);
        ReleaseDC(nullptr, sdc);
    }
    PumpFrames(6);

    // 3. Run real BackdropSampler with MW_FILTERMODE_EXCLUDE = [ovWin]
    //    Choose cursorPt (300, 250) so BOTH originX (108) and originY (58) are strictly non-zero!
    fc::BackdropSampler sampler;
    sampler.SetExcludedWindows({ ovWin });
    Check(sampler.EnsureMagInitialized(), "EnsureMagInitialized must succeed");
    sampler.SetEnabled(true);
    sampler.UpdateHint(POINT{ 300, 250 }, false, true);

    std::shared_ptr<const fc::BackdropSnapshot> snap;
    for (int i = 0; i < 40; ++i) {
        PumpFrames(1);
        snap = sampler.GetSnapshot();
        if (snap && snap->Valid() && snap->originX > 0 && snap->originY > 0) break;
    }

    Check(sampler.IsUsingHardwareExclude(), "BackdropSampler must engage DWM Magnification MW_FILTERMODE_EXCLUDE");
    Check(snap && snap->Valid(), "BackdropSampler must deliver a valid BackdropSnapshot");

    if (snap && snap->Valid()) {
        auto checkPx = [&](int sx, int sy, int er, int eg, int eb, const char* label) {
            float r = 0, g = 0, b = 0;
            snap->SampleRGB(sx, sy, r, g, b);
            const int ir = static_cast<int>(std::lround(r * 255.0f));
            const int ig = static_cast<int>(std::lround(g * 255.0f));
            const int ib = static_cast<int>(std::lround(b * 255.0f));
            const int diff = std::abs(ir - er) + std::abs(ig - eg) + std::abs(ib - eb);
            if (diff > 6) {
                std::fprintf(stderr, "FAIL %s at (%d,%d): got (%d,%d,%d), expected (%d,%d,%d)\n",
                    label, sx, sy, ir, ig, ib, er, eg, eb);
                ++g_failures;
            }
        };
        // All 3 sample points + exact 1-pixel stripe boundary (179 vs 180) lie UNDERNEATH the opaque magenta overlay!
        checkPx(140, 180, 30, 32, 36, "dark gray under opaque magenta overlay");
        checkPx(179, 180, 30, 32, 36, "exact 1px left of blue boundary");
        checkPx(180, 180, 80, 140, 255, "exact 1px right of dark boundary");
        checkPx(220, 180, 80, 140, 255, "blue badge under opaque magenta overlay");
        checkPx(310, 180, 242, 244, 248, "white panel under opaque magenta overlay");

        // Verify 100% uniform dark gray across 40x40 region (ZERO moire, ZERO badge bleed!)
        int maxDarkErr = 0;
        int wx = 0, wy = 0, wr = 0, wg = 0, wb = 0;
        for (int sy = 150; sy < 190; ++sy) {
            for (int sx = 120; sx < 160; ++sx) {
                float r = 0, g = 0, b = 0;
                snap->SampleRGB(sx, sy, r, g, b);
                const int ir = static_cast<int>(std::lround(r * 255.0f));
                const int ig = static_cast<int>(std::lround(g * 255.0f));
                const int ib = static_cast<int>(std::lround(b * 255.0f));
                int err = std::abs(ir - 30) + std::abs(ig - 32) + std::abs(ib - 36);
                if (err > maxDarkErr) { maxDarkErr = err; wx = sx; wy = sy; wr = ir; wg = ig; wb = ib; }
            }
        }
        if (maxDarkErr > 4) {
            std::fprintf(stderr, "Worst dark pixel at (%d,%d): got (%d,%d,%d) err=%d\n", wx, wy, wr, wg, wb, maxDarkErr);
        }
        Check(maxDarkErr <= 4, "40x40 solid dark region under overlay must have ZERO moire and ZERO color bleed");
    }

    // 4. Verify disabling -> re-enabling works cleanly on the same STA Magnification thread
    sampler.SetEnabled(false);
    Sleep(30);
    Check(!sampler.GetSnapshot(), "Disabling BackdropSampler must clear latest snapshot");
    sampler.SetEnabled(true);
    sampler.UpdateHint(POINT{ 220, 180 }, false, true);
    snap.reset();
    for (int i = 0; i < 40; ++i) {
        PumpFrames(1);
        snap = sampler.GetSnapshot();
        if (snap && snap->Valid()) break;
    }
    Check(snap && snap->Valid() && sampler.IsUsingHardwareExclude(), "Re-enabling BackdropSampler must resume DWM excluded capture");

    // 5. Verify fast zero-Magnifier GDI BitBlt path when WDA_EXCLUDEFROMCAPTURE is active (saves ~60 MB RAM!)
#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif
    SetWindowDisplayAffinity(ovWin, WDA_EXCLUDEFROMCAPTURE);
    PumpFrames(3);
    sampler.UpdateHint(POINT{ 220, 180 }, true, true);
    for (int i = 0; i < 40; ++i) {
        PumpFrames(1);
        snap = sampler.GetSnapshot();
        if (snap && snap->Valid() && !sampler.IsUsingHardwareExclude()) break;
    }
    Check(!sampler.IsUsingHardwareExclude(), "BackdropSampler must tear down WC_MAGNIFIER when WDA_EXCLUDEFROMCAPTURE is active");
    if (snap && snap->Valid()) {
        float r = 0, g = 0, b = 0;
        snap->SampleRGB(140, 180, r, g, b);
        const int diff = std::abs(static_cast<int>(std::lround(r * 255.0f)) - 30) +
                         std::abs(static_cast<int>(std::lround(g * 255.0f)) - 32) +
                         std::abs(static_cast<int>(std::lround(b * 255.0f)) - 36);
        Check(diff <= 6, "Zero-Magnifier BitBlt path must read clean background under WDA-excluded magenta overlay");
    }

    sampler.Shutdown();
    DestroyWindow(ovWin);
    DestroyWindow(bgWin);

    if (g_failures == 0) {
        std::printf("backdrop_sampler_test: ALL PASSED (DWM MW_FILTERMODE_EXCLUDE live-verified)\n");
        return 0;
    }
    std::fprintf(stderr, "backdrop_sampler_test: %d FAILURES\n", g_failures);
    return 1;
}
