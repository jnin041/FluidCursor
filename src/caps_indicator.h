#pragma once

#include "config.h"
#include "localization.h"

#include <Windows.h>
#include <dwmapi.h>
#include <objidl.h>
#include <algorithm>
namespace Gdiplus { using std::min; using std::max; }
#include <gdiplus.h>
#include <cmath>
#include <string>

namespace fc {

// Lightweight, zero-overhead-when-disabled Win32 floating CapsLock ON indicator pill (Issue #80).
// Click the pill to turn CapsLock OFF immediately; automatically follows the active cursor monitor
// and supports bottom-center, bottom-right corner, or follow-cursor placement.
class CapsLockIndicator {
public:
    CapsLockIndicator() = default;
    ~CapsLockIndicator() { Shutdown(); }

    CapsLockIndicator(const CapsLockIndicator&) = delete;
    CapsLockIndicator& operator=(const CapsLockIndicator&) = delete;

    void Configure(HINSTANCE hInst, bool enabled, CapsLockPos pos, bool excludeFromCapture) {
        hInst_ = hInst;
        const bool changed = (enabled_ != enabled) || (pos_ != pos) || (excludeFromCapture_ != excludeFromCapture);
        enabled_ = enabled;
        pos_ = pos;
        excludeFromCapture_ = excludeFromCapture;

        if (!enabled_) {
            DestroyPill();
            return;
        }
        EnsureWindow();
        if (hwnd_ && changed) {
            ApplyCaptureExclusion();
            lastMon_ = nullptr;
            lastMx_ = -999999;
            lastMy_ = -999999;
            SyncNow(true);
        }
    }

    void RefreshLanguage() {
        if (!enabled_ || !hwnd_) return;
        lastMon_ = nullptr;
        SyncNow(true);
    }

    void PollTick() {
        if (!enabled_ || !hwnd_) return;
        SyncNow(false);
    }

    void Shutdown() {
        enabled_ = false;
        DestroyPill();
    }

private:
    static constexpr wchar_t kClassName[] = L"FluidCursorCapsPillClass";
    static constexpr UINT_PTR kTimerId = 41;
    static constexpr UINT kPollMs = 150;

    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        CapsLockIndicator* self = nullptr;
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            self = static_cast<CapsLockIndicator*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        } else {
            self = reinterpret_cast<CapsLockIndicator*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        }
        if (self) return self->WndProc(hwnd, msg, wParam, lParam);
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    static bool IsCapsLockOn() {
        return (GetKeyState(VK_CAPITAL) & 1) != 0;
    }

    static void TurnCapsLockOff() {
        if (!IsCapsLockOn()) return;
        INPUT inputs[2]{};
        inputs[0].type = INPUT_KEYBOARD;
        inputs[0].ki.wVk = VK_CAPITAL;
        inputs[1].type = INPUT_KEYBOARD;
        inputs[1].ki.wVk = VK_CAPITAL;
        inputs[1].ki.dwFlags = KEYEVENTF_KEYUP;
        SendInput(2, inputs, sizeof(INPUT));
    }

    static UINT QueryDpiForMonitor(HMONITOR hMon) {
        if (HMODULE hShcore = LoadLibraryW(L"shcore.dll")) {
            using GetDpiForMonitorFn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
            auto fn = reinterpret_cast<GetDpiForMonitorFn>(GetProcAddress(hShcore, "GetDpiForMonitor"));
            UINT dx = 96, dy = 96;
            bool ok = (fn && SUCCEEDED(fn(hMon, 0 /*MDT_EFFECTIVE_DPI*/, &dx, &dy)) && dx >= 96);
            FreeLibrary(hShcore);
            if (ok) return dx;
        }
        return 96;
    }

    void EnsureWindow() {
        if (hwnd_ && IsWindow(hwnd_)) return;
        if (!classRegistered_) {
            WNDCLASSEXW wc{};
            wc.cbSize = sizeof(wc);
            wc.style = CS_HREDRAW | CS_VREDRAW;
            wc.lpfnWndProc = StaticWndProc;
            wc.hInstance = hInst_;
            wc.hCursor = LoadCursorW(nullptr, IDC_HAND);
            wc.lpszClassName = kClassName;
            if (RegisterClassExW(&wc) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS) {
                classRegistered_ = true;
            }
        }
        hwnd_ = CreateWindowExW(
            WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
            kClassName,
            L"CapsLock",
            WS_POPUP,
            0, 0, 140, 32,
            nullptr, nullptr, hInst_, this);
        if (hwnd_) {
            DWORD cornerPref = 2; // DWMWCP_ROUND on Windows 11
            DwmSetWindowAttribute(hwnd_, 33, &cornerPref, sizeof(cornerPref));
            ApplyCaptureExclusion();
            SetTimer(hwnd_, kTimerId, kPollMs, nullptr);
        }
    }

    void ApplyCaptureExclusion() {
        if (!hwnd_) return;
        SetWindowDisplayAffinity(hwnd_, excludeFromCapture_ ? WDA_EXCLUDEFROMCAPTURE : WDA_NONE);
    }

    void DestroyPill() {
        if (hwnd_ && IsWindow(hwnd_)) {
            KillTimer(hwnd_, kTimerId);
            DestroyWindow(hwnd_);
        }
        hwnd_ = nullptr;
        visible_ = false;
        lastMon_ = nullptr;
    }

    void SyncNow(bool forceLayout) {
        if (!hwnd_ || !IsWindow(hwnd_)) return;
        const bool capsOn = IsCapsLockOn();
        if (!capsOn) {
            if (visible_) {
                ShowWindow(hwnd_, SW_HIDE);
                visible_ = false;
            }
            lastMon_ = nullptr;
            return;
        }

        POINT pt{};
        if (!GetCursorPos(&pt)) return;
        HMONITOR hMon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
        const bool movedEnough = (pos_ == CapsLockPos::Cursor) &&
            (std::abs(pt.x - lastMx_) >= 4 || std::abs(pt.y - lastMy_) >= 4);
        if (!forceLayout && visible_ && hMon == lastMon_ && !movedEnough) {
            return;
        }

        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        if (!GetMonitorInfoW(hMon, &mi)) return;

        dpi_ = QueryDpiForMonitor(hMon);
        const float scale = static_cast<float>(dpi_) / 96.0f;
        const std::wstring text = fc::i18n::Tr(L"CAPS LOCK");

        int w = static_cast<int>(std::lround(138.0f * scale));
        int h = static_cast<int>(std::lround(32.0f * scale));
        {
            HDC hdc = GetDC(hwnd_);
            if (hdc) {
                Gdiplus::Graphics g(hdc);
                Gdiplus::FontFamily ff(L"Microsoft YaHei UI");
                Gdiplus::Font font(&ff, 12.5f * scale, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
                Gdiplus::RectF box{};
                g.MeasureString(text.c_str(), -1, &font, Gdiplus::PointF(0, 0), &box);
                w = std::max(static_cast<int>(std::lround(112.0f * scale)),
                             static_cast<int>(std::ceil(box.Width + 46.0f * scale)));
                ReleaseDC(hwnd_, hdc);
            }
        }

        const RECT& wa = mi.rcWork;
        const int margin = static_cast<int>(std::lround(18.0f * scale));
        int x = wa.left + ((wa.right - wa.left) - w) / 2;
        int y = wa.bottom - h - margin;

        if (pos_ == CapsLockPos::Corner) {
            x = wa.right - w - margin;
            y = wa.bottom - h - margin;
        } else if (pos_ == CapsLockPos::Cursor) {
            const int off = static_cast<int>(std::lround(20.0f * scale));
            x = pt.x + off;
            y = pt.y + off;
            if (x + w > wa.right - 6) x = pt.x - w - static_cast<int>(std::lround(12.0f * scale));
            if (y + h > wa.bottom - 6) y = pt.y - h - static_cast<int>(std::lround(12.0f * scale));
            x = std::clamp<int>(x, wa.left + 6, std::max<int>(wa.left + 6, wa.right - w - 6));
            y = std::clamp<int>(y, wa.top + 6, std::max<int>(wa.top + 6, wa.bottom - h - 6));
        }

        lastMon_ = hMon;
        lastMx_ = pt.x;
        lastMy_ = pt.y;

        SetWindowPos(hwnd_, HWND_TOPMOST, x, y, w, h,
                     SWP_NOACTIVATE | (visible_ ? 0 : SWP_SHOWWINDOW));
        if (!visible_) {
            visible_ = true;
        }
        InvalidateRect(hwnd_, nullptr, FALSE);
    }

    void Paint(HDC hdc) {
        RECT rc{};
        GetClientRect(hwnd_, &rc);
        const int W = rc.right - rc.left;
        const int H = rc.bottom - rc.top;
        if (W <= 0 || H <= 0) return;

        HDC memDC = CreateCompatibleDC(hdc);
        HBITMAP memBmp = CreateCompatibleBitmap(hdc, W, H);
        HGDIOBJ oldBmp = SelectObject(memDC, memBmp);
        {
            Gdiplus::Graphics g(memDC);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

            const float scale = static_cast<float>(dpi_) / 96.0f;
            Gdiplus::SolidBrush bg(Gdiplus::Color(255, 22, 101, 52)); // Crisp deep emerald green
            g.FillRectangle(&bg, 0, 0, W, H);
            Gdiplus::Pen border(Gdiplus::Color(255, 74, 222, 128), std::max(1.0f, 1.2f * scale));
            g.DrawRectangle(&border, 0.5f, 0.5f, static_cast<float>(W) - 1.0f, static_cast<float>(H) - 1.0f);

            // Keycap badge "A"
            const float bs = 19.0f * scale;
            const float bx = 8.0f * scale;
            const float by = (static_cast<float>(H) - bs) * 0.5f;
            Gdiplus::SolidBrush badgeBg(Gdiplus::Color(255, 240, 253, 244));
            g.FillRectangle(&badgeBg, bx, by, bs, bs);

            Gdiplus::FontFamily ff(L"Microsoft YaHei UI");
            Gdiplus::Font fKey(&ff, 11.5f * scale, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
            Gdiplus::Font fTxt(&ff, 12.2f * scale, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
            Gdiplus::SolidBrush darkBr(Gdiplus::Color(255, 20, 83, 45));
            Gdiplus::SolidBrush whiteBr(Gdiplus::Color(255, 248, 250, 252));

            Gdiplus::StringFormat sfC;
            sfC.SetAlignment(Gdiplus::StringAlignmentCenter);
            sfC.SetLineAlignment(Gdiplus::StringAlignmentCenter);
            sfC.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
            g.DrawString(L"A", -1, &fKey, Gdiplus::RectF(bx, by, bs, bs), &sfC, &darkBr);

            Gdiplus::StringFormat sfL;
            sfL.SetAlignment(Gdiplus::StringAlignmentNear);
            sfL.SetLineAlignment(Gdiplus::StringAlignmentCenter);
            sfL.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
            const std::wstring text = fc::i18n::Tr(L"CAPS LOCK");
            const float tx = bx + bs + 8.0f * scale;
            g.DrawString(text.c_str(), -1, &fTxt,
                         Gdiplus::RectF(tx, 0.0f, static_cast<float>(W) - tx - 6.0f * scale, static_cast<float>(H)),
                         &sfL, &whiteBr);
        }
        BitBlt(hdc, 0, 0, W, H, memDC, 0, 0, SRCCOPY);
        SelectObject(memDC, oldBmp);
        DeleteObject(memBmp);
        DeleteDC(memDC);
    }

    LRESULT WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        switch (msg) {
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            Paint(hdc);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_LBUTTONDOWN:
            TurnCapsLockOff();
            ShowWindow(hwnd, SW_HIDE);
            visible_ = false;
            lastMon_ = nullptr;
            return 0;
        case WM_TIMER:
            if (wParam == kTimerId) {
                SyncNow(false);
                return 0;
            }
            break;
        default:
            break;
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    HINSTANCE hInst_ = nullptr;
    HWND hwnd_ = nullptr;
    bool classRegistered_ = false;
    bool enabled_ = false;
    bool visible_ = false;
    bool excludeFromCapture_ = false;
    CapsLockPos pos_ = CapsLockPos::BottomCenter;
    UINT dpi_ = 96;
    HMONITOR lastMon_ = nullptr;
    int lastMx_ = -999999;
    int lastMy_ = -999999;
};

} // namespace fc
