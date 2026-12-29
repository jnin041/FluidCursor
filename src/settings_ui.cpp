#include "localization.h"
#include "settings_ui.h"

#include <commctrl.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <objidl.h>
#include <uxtheme.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>

namespace Gdiplus {
using std::min;
using std::max;
}
#include <gdiplus.h>

#pragma comment(lib, "uxtheme.lib")

namespace fc {

namespace {

constexpr wchar_t kSettingsClassName[] = L"FluidCursorSettingsWindowClass";
constexpr int kClientWDip = 740;
constexpr int kClientHDip = 640;
// The right-facing language strip is a transient overlay in the content area;
// it must not widen the persistent navigation rail or move its divider.
constexpr int kRailWDip   = 172;
constexpr RECT kLanguageAnchorDip{ 12, 383, 160, 423 };
constexpr int kLanguagePopupPadDip = 4;
constexpr int kLanguagePopupHeaderDip = 0;
constexpr int kLanguagePopupHeaderGapDip = 0;
constexpr int kLanguagePopupRowDip = 30;
constexpr int kLanguagePopupGapDip = 2;
constexpr int kLanguagePopupSepHDip = 1;
constexpr int kLanguagePopupMaxRows = 11;
constexpr int kLanguagePopupWidthDip = 116;

struct LanguagePopupMetrics {
    int pad;
    int headerHeight;
    int headerGap;
    int rowHeight;
    int rowGap;
    int separatorHeight;
    int listStep;
    int border;
    int shadowOffset;
    int margin;
    int labelInset;
    int checkWidth;
    int viewportMaxDip;
    int surfaceMaxDip;
    int scrollTrackDip;
    int rightGapDip;
};
LanguagePopupMetrics GetLanguagePopupMetrics(float scale);
int LanguagePopupViewport(const std::vector<SettingsUI::LanguageOption>& options, int width, int height,
                          const RECT& anchor, const LanguagePopupMetrics& m);
RECT LanguagePopupSurface(const std::vector<SettingsUI::LanguageOption>& options, int width, int height,
                          const RECT& anchor, const LanguagePopupMetrics& m);
int LanguagePopupViewportHeight(const std::vector<SettingsUI::LanguageOption>& options, int width, int height,
                                const RECT& anchor, const LanguagePopupMetrics& m);
int LanguagePopupScrollbarHeight(const std::vector<SettingsUI::LanguageOption>& options, int width, int height,
                                 const RECT& anchor, const LanguagePopupMetrics& m);
RECT PopupVisibleRow(const std::vector<SettingsUI::LanguageOption>& options, int width, int height,
                     const RECT& anchor, const LanguagePopupMetrics& m, const RECT& surface,
                     size_t index, int scrollTop);
int PopupHitRow(const std::vector<SettingsUI::LanguageOption>& options, int width, int height,
                const RECT& anchor, const LanguagePopupMetrics& m, const RECT& surface,
                int scrollTop, const POINT& pt);
RECT LanguagePopupAnchorHere(const std::vector<SettingsUI::HitItem>& items, UINT dpi);

constexpr int kPreviewTimerId = 1;
constexpr UINT kPreviewTimerMs = 16;

enum ToggleId : int {
    TGL_SPEED_COLORS   = 1,
    TGL_SLASH_EFFECT   = 2,
    TGL_SPARKS         = 3,
    TGL_PHYSICS_BLUR   = 4,
    TGL_CLICK_PULSE    = 5,
    TGL_SHAKE_LOCATE   = 6,
    TGL_HW_CURSOR      = 7,
    TGL_AUTO_REMOTE    = 8,
    TGL_FULLSCREEN     = 9,
    TGL_EXCLUDE_CAP    = 10,
    TGL_HOTKEYS        = 11,
    TGL_AUTOSTART      = 12,
    TGL_HIDE_TRAY      = 13,
    TGL_ENABLE_TRAIL   = 14,
    TGL_ENABLE_MORPH   = 15,
    TGL_REAL_INVERT    = 16,
    TGL_BREATHING      = 17,
    TGL_RAINBOW_CURSOR = 18,
    TGL_CAPSLOCK_OSD   = 19
};

enum ActionId : int {
    ACT_RESET_DEFAULTS  = 1,
    ACT_OPEN_CONFIG     = 2,
    ACT_RESTORE_CURSOR  = 3,
    ACT_CHECK_UPDATES   = 4,
    ACT_UIACCESS        = 5,
    ACT_LANGUAGE        = 6,
    ACT_SAVE_PROFILE    = 7,
    ACT_LOAD_PROFILE    = 8,
    ACT_PICK_SKIN       = 9,
    ACT_TOGGLE_ADVANCED = 10,
    ACT_CLEAR_PROFILE   = 11,
    ACT_UNDO_PROFILE    = 12,
    ACT_RETRY_SAVE      = 13
};

enum SliderId : int {
    SLD_ARROW_SIZE = 0,
    SLD_GLOW_WIDTH,
    SLD_TRAIL_WIDTH,
    SLD_TRAIL_DUR,
    SLD_TRAIL_OPACITY,
    SLD_TRAIL_NODES,
    SLD_MORPH_SPEED,
    SLD_MORPH_FULL,
    SLD_MORPH_IN,
    SLD_MORPH_OUT,
    SLD_AUTO_HIDE,
    SLD_REMOTE_SCALE,
    SLD_SKIN_OFF_X,
    SLD_SKIN_OFF_Y,
    SLD_COUNT
};

struct SliderSpec {
    const wchar_t* label;
    ParamId paramId;
    bool affectsPreset;
};

constexpr SliderSpec kSliderSpecs[SLD_COUNT] = {
    { L"Pointer size",        ParamId::ArrowSize,            true  },
    { L"Glow width",          ParamId::GlowWidth,            true  },
    { L"Trail width",         ParamId::TrailWidth,           true  },
    { L"Trail duration",      ParamId::TrailDurationMs,      true  },
    { L"Trail opacity",       ParamId::TrailOpacityPct,      true  },
    { L"Path nodes",          ParamId::MaxTrailNodes,        true  },
    { L"Start speed",         ParamId::MorphStartSpeed,      true  },
    { L"Full morph speed",    ParamId::MorphFullSpeed,       true  },
    { L"Morph-in time",       ParamId::MorphInMs,            true  },
    { L"Morph-out time",      ParamId::MorphOutMs,           true  },
    { L"Idle auto-hide",      ParamId::AutoHideDelaySec,     false },
    { L"Remote pointer size", ParamId::RemoteCursorScalePct, false },
    { L"Skin offset X",       ParamId::CustomSkinOffsetX,    false },
    { L"Skin offset Y",       ParamId::CustomSkinOffsetY,    false }
};

inline const ParamRange& SliderRange(int sliderId) {
    return kParamRanges[static_cast<int>(kSliderSpecs[sliderId].paramId)];
}

const wchar_t* CursorShortLabel(int id) {
    switch (static_cast<CursorStyle>(id)) {
    case CursorStyle::Skydive:    return fc::i18n::Tr(L"Skydive");
    case CursorStyle::Classic:    return fc::i18n::Tr(L"Classic");
    case CursorStyle::Osu:        return L"osu!";
    case CursorStyle::Dot:        return fc::i18n::Tr(L"Dot");
    case CursorStyle::PaperPlane: return fc::i18n::Tr(L"Plane");
    case CursorStyle::Lightning:  return fc::i18n::Tr(L"Bolt");
    case CursorStyle::Native:     return fc::i18n::Tr(L"Native");
    case CursorStyle::CustomSkin: return fc::i18n::Tr(L"Skin");
    }
    return L"";
}

const wchar_t* TrailShortLabel(int id) {
    switch (static_cast<TrailStyle>(id)) {
    case TrailStyle::Comet:   return fc::i18n::Tr(L"Comet");
    case TrailStyle::Neon:    return fc::i18n::Tr(L"Neon");
    case TrailStyle::Beads:   return fc::i18n::Tr(L"Beads");
    case TrailStyle::Minimal: return fc::i18n::Tr(L"Line");
    case TrailStyle::Fluid:   return fc::i18n::Tr(L"Fluid");
    }
    return L"";
}

struct Palette {
    Gdiplus::Color railBg;
    Gdiplus::Color railDivider;
    Gdiplus::Color canvasBg;
    Gdiplus::Color cardBg;
    Gdiplus::Color cardBorder;
    Gdiplus::Color tileBg;
    Gdiplus::Color tileHover;
    Gdiplus::Color tileBorder;
    Gdiplus::Color previewBg;
    Gdiplus::Color accent;
    Gdiplus::Color accentSoft;
    Gdiplus::Color accentBorder;
    Gdiplus::Color textPrimary;
    Gdiplus::Color textSecondary;
    Gdiplus::Color textMuted;
    Gdiplus::Color trackBg;
    Gdiplus::Color toggleOffBg;
    Gdiplus::Color toggleThumb;
    Gdiplus::Color success;
    Gdiplus::Color successSoft;
    Gdiplus::Color popupShadow;
    COLORREF captionColorRef;
};

Palette MakePalette(bool dark) {
    if (dark) {
        return {
            Gdiplus::Color(255, 18, 21, 28),    // railBg
            Gdiplus::Color(255, 36, 42, 56),    // railDivider
            Gdiplus::Color(255, 22, 26, 35),    // canvasBg
            Gdiplus::Color(255, 29, 34, 46),    // cardBg
            Gdiplus::Color(255, 43, 50, 68),    // cardBorder
            Gdiplus::Color(255, 36, 43, 58),    // tileBg
            Gdiplus::Color(255, 45, 54, 73),    // tileHover
            Gdiplus::Color(255, 56, 66, 88),    // tileBorder
            Gdiplus::Color(255, 13, 17, 25),    // previewBg
            Gdiplus::Color(255, 56, 189, 248),  // accent (#38BDF8)
            Gdiplus::Color(38, 56, 189, 248),   // accentSoft
            Gdiplus::Color(255, 56, 189, 248),  // accentBorder
            Gdiplus::Color(255, 241, 245, 249), // textPrimary
            Gdiplus::Color(255, 160, 174, 194), // textSecondary
            Gdiplus::Color(255, 108, 122, 145), // textMuted
            Gdiplus::Color(255, 48, 56, 74),    // trackBg
            Gdiplus::Color(255, 54, 63, 84),    // toggleOffBg
            Gdiplus::Color(255, 248, 250, 252), // toggleThumb
            Gdiplus::Color(255, 34, 197, 94),   // success
            Gdiplus::Color(36, 34, 197, 94),    // successSoft
            Gdiplus::Color(130, 0, 0, 0),       // floating panel shadow
            RGB(18, 21, 28)
        };
    }
    return {
        Gdiplus::Color(255, 239, 243, 249), // railBg
        Gdiplus::Color(255, 218, 225, 236), // railDivider
        Gdiplus::Color(255, 246, 248, 252), // canvasBg
        Gdiplus::Color(255, 255, 255, 255), // cardBg
        Gdiplus::Color(255, 224, 231, 240), // cardBorder
        Gdiplus::Color(255, 242, 245, 250), // tileBg
        Gdiplus::Color(255, 231, 238, 248), // tileHover
        Gdiplus::Color(255, 206, 216, 230), // tileBorder
        Gdiplus::Color(255, 17, 22, 33),    // previewBg (keep previews crisp dark so glows & origami shine!)
        Gdiplus::Color(255, 2, 132, 199),   // accent (#0284C7)
        Gdiplus::Color(28, 2, 132, 199),    // accentSoft
        Gdiplus::Color(255, 2, 132, 199),   // accentBorder
        Gdiplus::Color(255, 15, 23, 42),    // textPrimary
        Gdiplus::Color(255, 71, 85, 105),   // textSecondary
        Gdiplus::Color(255, 128, 142, 162), // textMuted
        Gdiplus::Color(255, 216, 224, 235), // trackBg
        Gdiplus::Color(255, 196, 206, 220), // toggleOffBg
        Gdiplus::Color(255, 255, 255, 255), // toggleThumb
        Gdiplus::Color(255, 22, 163, 74),   // success
        Gdiplus::Color(28, 22, 163, 74),    // successSoft
        Gdiplus::Color(72, 15, 23, 42),     // floating panel shadow
        RGB(239, 243, 249)
    };
}

bool QueryWindowsDarkMode() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(
            HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
            0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        DWORD val = 0;
        DWORD sz = sizeof(val);
        LONG r = RegQueryValueExW(hKey, L"AppsUseLightTheme", nullptr, nullptr, reinterpret_cast<LPBYTE>(&val), &sz);
        RegCloseKey(hKey);
        if (r == ERROR_SUCCESS) {
            return (val == 0);
        }
    }
    return true;
}

void AddRoundRect(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float r) {
    float rr = std::min(r, std::min(w, h) * 0.5f);
    float d = rr * 2.0f;
    if (d <= 0.5f) {
        path.AddRectangle(Gdiplus::RectF(x, y, w, h));
        return;
    }
    path.AddArc(x, y, d, d, 180.0f, 90.0f);
    path.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
    path.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
    path.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

void FillRoundRect(Gdiplus::Graphics& g, const Gdiplus::Brush& br, float x, float y, float w, float h, float r) {
    Gdiplus::GraphicsPath p;
    AddRoundRect(p, x, y, w, h, r);
    g.FillPath(&br, &p);
}

void DrawRoundRect(Gdiplus::Graphics& g, const Gdiplus::Pen& pen, float x, float y, float w, float h, float r) {
    Gdiplus::GraphicsPath p;
    AddRoundRect(p, x, y, w, h, r);
    g.DrawPath(&pen, &p);
}

Gdiplus::Color ToGpColor(const ColorRGBA& c, float alphaOverride = -1.0f) {
    float a = (alphaOverride >= 0.0f) ? alphaOverride : c.a;
    return Gdiplus::Color(
        static_cast<BYTE>(std::clamp(std::lround(a * 255.0f), 0L, 255L)),
        static_cast<BYTE>(std::clamp(std::lround(c.r * 255.0f), 0L, 255L)),
        static_cast<BYTE>(std::clamp(std::lround(c.g * 255.0f), 0L, 255L)),
        static_cast<BYTE>(std::clamp(std::lround(c.b * 255.0f), 0L, 255L)));
}

Gdiplus::Color ColorRefToGp(COLORREF c, BYTE alpha = 255) {
    return Gdiplus::Color(alpha, GetRValue(c), GetGValue(c), GetBValue(c));
}

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (len <= 1) return {};
    std::wstring out(static_cast<size_t>(len - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, out.data(), len);
    return out;
}

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (len <= 1) return {};
    std::string out(static_cast<size_t>(len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, out.data(), len, nullptr, nullptr);
    return out;
}

void DrawNativeCursorGlyph(Gdiplus::Graphics& g, float cx, float cy, float sz) {
    // Crisp classic Windows system arrow silhouette (white fill + dark charcoal outline)
    const float s = sz * 0.44f;
    const float ox = cx - s * 0.42f;
    const float oy = cy - s * 0.88f;
    Gdiplus::PointF pts[7] = {
        { ox,             oy },
        { ox,             oy + s * 1.56f },
        { ox + s * 0.38f, oy + s * 1.22f },
        { ox + s * 0.68f, oy + s * 1.82f },
        { ox + s * 0.94f, oy + s * 1.69f },
        { ox + s * 0.64f, oy + s * 1.09f },
        { ox + s * 1.12f, oy + s * 1.09f }
    };
    Gdiplus::SolidBrush fillBr(Gdiplus::Color(255, 250, 252, 255));
    Gdiplus::Pen rimPen(Gdiplus::Color(255, 22, 28, 38), std::max(1.4f, sz * 0.048f));
    rimPen.SetLineJoin(Gdiplus::LineJoinMiter);
    g.FillPolygon(&fillBr, pts, 7);
    g.DrawPolygon(&rimPen, pts, 7);
}

void DrawImportSkinGlyph(Gdiplus::Graphics& g, float cx, float cy, float sz, Gdiplus::Color accent, Gdiplus::Color fg) {
    // Crisp folder + plus badge indicating custom .cur/.ani/.png skin import
    const float w = sz * 0.54f;
    const float h = sz * 0.40f;
    const float x = cx - w * 0.5f;
    const float y = cy - h * 0.42f;
    Gdiplus::Pen p(fg, std::max(1.4f, sz * 0.052f));
    p.SetLineJoin(Gdiplus::LineJoinRound);
    Gdiplus::GraphicsPath fp;
    fp.AddLine(x, y + h * 0.16f, x, y - h * 0.12f);
    fp.AddLine(x, y - h * 0.12f, x + w * 0.38f, y - h * 0.12f);
    fp.AddLine(x + w * 0.38f, y - h * 0.12f, x + w * 0.50f, y + h * 0.08f);
    fp.AddLine(x + w * 0.50f, y + h * 0.08f, x + w, y + h * 0.08f);
    fp.AddLine(x + w, y + h * 0.08f, x + w, y + h);
    fp.AddLine(x + w, y + h, x, y + h);
    fp.CloseFigure();
    g.DrawPath(&p, &fp);

    // Subtle '+' accent inside
    Gdiplus::Pen plusP(accent, std::max(1.6f, sz * 0.058f));
    plusP.SetStartCap(Gdiplus::LineCapRound);
    plusP.SetEndCap(Gdiplus::LineCapRound);
    const float pr = sz * 0.11f;
    const float py = cy + sz * 0.04f;
    g.DrawLine(&plusP, cx - pr, py, cx + pr, py);
    g.DrawLine(&plusP, cx, py - pr, cx, py + pr);
}

float GetSliderValue(const AppConfig& cfg, int sliderId) {
    switch (sliderId) {
    case SLD_ARROW_SIZE:    return cfg.arrowSize;
    case SLD_GLOW_WIDTH:    return cfg.glowWidth * 100.0f;
    case SLD_TRAIL_WIDTH:   return cfg.trailWidth;
    case SLD_TRAIL_DUR:     return cfg.trailDurationMs;
    case SLD_TRAIL_OPACITY: return cfg.trailOpacity * 100.0f;
    case SLD_TRAIL_NODES:   return static_cast<float>(cfg.maxTrailNodes);
    case SLD_MORPH_SPEED:   return cfg.morphStartSpeed;
    case SLD_MORPH_FULL:    return cfg.morphFullSpeed;
    case SLD_MORPH_IN:      return cfg.morphInMs;
    case SLD_MORPH_OUT:     return cfg.morphOutMs;
    case SLD_AUTO_HIDE:     return cfg.autoHideDelaySec;
    case SLD_REMOTE_SCALE:  return cfg.remoteCursorScale * 100.0f;
    case SLD_SKIN_OFF_X:    return cfg.customSkinOffsetX;
    case SLD_SKIN_OFF_Y:    return cfg.customSkinOffsetY;
    default:                return 0.0f;
    }
}

void SetSliderValue(AppConfig& cfg, int sliderId, float val) {
    const ParamRange& r = SliderRange(sliderId);
    val = std::clamp(val, r.minVal, r.maxVal);
    switch (sliderId) {
    case SLD_ARROW_SIZE:    cfg.arrowSize = std::round(val); break;
    case SLD_GLOW_WIDTH:    cfg.glowWidth = std::clamp(std::round(val / 10.0f) * 0.1f, 0.30f, 3.00f); break;
    case SLD_TRAIL_WIDTH:   cfg.trailWidth = std::round(val * 2.0f) * 0.5f; break;
    case SLD_TRAIL_DUR:     cfg.trailDurationMs = std::round(val); break;
    case SLD_TRAIL_OPACITY: cfg.trailOpacity = std::clamp(std::round(val) / 100.0f, 0.05f, 1.0f); break;
    case SLD_TRAIL_NODES:   cfg.maxTrailNodes = std::clamp(static_cast<int>(std::lround(val)), 12, 128); break;
    case SLD_MORPH_SPEED:
        cfg.morphStartSpeed = std::round(val);
        // Only raise morphFullSpeed when required to preserve the >= 120 px/s invariant; never lower it!
        if (cfg.morphFullSpeed < cfg.morphStartSpeed + 120.0f) {
            cfg.morphFullSpeed = cfg.morphStartSpeed + 120.0f;
        }
        break;
    case SLD_MORPH_FULL:
        cfg.morphFullSpeed = std::clamp(std::round(val), cfg.morphStartSpeed + 120.0f, r.maxVal);
        break;
    case SLD_MORPH_IN:      cfg.morphInMs = std::round(val); break;
    case SLD_MORPH_OUT:     cfg.morphOutMs = std::round(val); break;
    case SLD_AUTO_HIDE:     cfg.autoHideDelaySec = std::round(val); break;
    case SLD_REMOTE_SCALE:  cfg.remoteCursorScale = std::clamp(std::round(val) / 100.0f, 0.20f, 2.50f); break;
    case SLD_SKIN_OFF_X:    cfg.customSkinOffsetX = std::clamp(std::round(val), -60.0f, 60.0f); break;
    case SLD_SKIN_OFF_Y:    cfg.customSkinOffsetY = std::clamp(std::round(val), -60.0f, 60.0f); break;
    default: break;
    }
}

std::wstring FormatSliderValue(const AppConfig& cfg, int sliderId) {
    wchar_t buf[32]{};
    switch (sliderId) {
    case SLD_ARROW_SIZE:
        std::swprintf(buf, 32, L"%d px", static_cast<int>(std::lround(cfg.arrowSize)));
        break;
    case SLD_GLOW_WIDTH:
        std::swprintf(buf, 32, L"%d%%", static_cast<int>(std::lround(cfg.glowWidth * 100.0f)));
        break;
    case SLD_TRAIL_WIDTH:
        std::swprintf(buf, 32, L"%.1f px", cfg.trailWidth);
        break;
    case SLD_TRAIL_DUR:
        std::swprintf(buf, 32, L"%d ms", static_cast<int>(std::lround(cfg.trailDurationMs)));
        break;
    case SLD_TRAIL_OPACITY:
        std::swprintf(buf, 32, L"%d%%", static_cast<int>(std::lround(cfg.trailOpacity * 100.0f)));
        break;
    case SLD_TRAIL_NODES:
        std::swprintf(buf, 32, fc::i18n::Tr(L"%d nodes"), cfg.maxTrailNodes);
        break;
    case SLD_MORPH_SPEED:
        std::swprintf(buf, 32, L"%d px/s", static_cast<int>(std::lround(cfg.morphStartSpeed)));
        break;
    case SLD_MORPH_FULL:
        std::swprintf(buf, 32, L"%d px/s", static_cast<int>(std::lround(cfg.morphFullSpeed)));
        break;
    case SLD_MORPH_IN:
        std::swprintf(buf, 32, L"%d ms", static_cast<int>(std::lround(cfg.morphInMs)));
        break;
    case SLD_MORPH_OUT:
        std::swprintf(buf, 32, L"%d ms", static_cast<int>(std::lround(cfg.morphOutMs)));
        break;
    case SLD_AUTO_HIDE:
        if (cfg.autoHideDelaySec < 0.5f) return fc::i18n::Tr(L"Off");
        std::swprintf(buf, 32, fc::i18n::Tr(L"%d sec"), static_cast<int>(std::lround(cfg.autoHideDelaySec)));
        break;
    case SLD_REMOTE_SCALE:
        std::swprintf(buf, 32, L"%d%%", static_cast<int>(std::lround(cfg.remoteCursorScale * 100.0f)));
        break;
    case SLD_SKIN_OFF_X:
        std::swprintf(buf, 32, L"%+d px", static_cast<int>(std::lround(cfg.customSkinOffsetX)));
        break;
    case SLD_SKIN_OFF_Y:
        std::swprintf(buf, 32, L"%+d px", static_cast<int>(std::lround(cfg.customSkinOffsetY)));
        break;
    default:
        break;
    }
    return buf;
}

std::wstring FormatSliderNumericOnly(const AppConfig& cfg, int sliderId) {
    wchar_t buf[32]{};
    float v = GetSliderValue(cfg, sliderId);
    if (sliderId == SLD_TRAIL_WIDTH) {
        std::swprintf(buf, 32, L"%.1f", v);
    } else {
        std::swprintf(buf, 32, L"%d", static_cast<int>(std::lround(v)));
    }
    return buf;
}

enum class DemoPattern {
    AmbientLoop,
    PointerInspect,
    SkinHotspot,
    TrailSweep,
    InvertSplit,
    BreathingRest,
    RainbowRest,
    SpeedGradient,
    SlashWhip,
    SparkArc,
    MorphCycle,
    ClickPulseDemo,
    MotionBlurDash,
    ShakeLocateDemo,
    AutoHideDemo
};

struct DemoSpec {
    AppConfig cfg{};
    DemoPattern pattern = DemoPattern::AmbientLoop;
    std::wstring badge;
    int key = 0;
};

DemoSpec BuildDemoSpec(const AppConfig& baseCfg, const std::vector<SettingsUI::HitItem>& items, int hoverIndex, int activeSliderId) {
    DemoSpec spec{};
    spec.cfg = baseCfg;
    spec.cfg.autoHideDelaySec = 0.0f; // Keep normal demos visible unless previewing idle auto-hide
    spec.pattern = DemoPattern::AmbientLoop;
    spec.badge = fc::i18n::Tr(L"Live preview");
    spec.key = 0;

    auto markPreview = [](const wchar_t* name, bool overridden) -> std::wstring {
        if (!overridden) return std::wstring(name);
        return std::wstring(name) + fc::i18n::Tr(L" · Preview only");
    };

    SettingsUI::HitKind kind = SettingsUI::HitKind::None;
    int id = 0;
    if (activeSliderId >= 0) {
        kind = SettingsUI::HitKind::Slider;
        id = activeSliderId;
    } else if (hoverIndex >= 0 && static_cast<size_t>(hoverIndex) < items.size()) {
        kind = items[static_cast<size_t>(hoverIndex)].kind;
        id = items[static_cast<size_t>(hoverIndex)].id;
    } else {
        return spec;
    }

    switch (kind) {
    case SettingsUI::HitKind::CursorTile: {
        const auto targetStyle = static_cast<CursorStyle>(id);
        const bool overridden = (baseCfg.cursorStyle != targetStyle);
        spec.cfg.cursorStyle = targetStyle;
        spec.pattern = (spec.cfg.cursorStyle == CursorStyle::CustomSkin) ? DemoPattern::SkinHotspot : DemoPattern::PointerInspect;
        spec.badge = markPreview(CursorStyleDisplayName(spec.cfg.cursorStyle), overridden);
        spec.key = 100 + id;
        break;
    }

    case SettingsUI::HitKind::ColorModeSeg: {
        spec.key = 150 + id;
        spec.cfg.enableMorph = false;
        spec.cfg.enableTrail = false;
        if (id == 0) {
            const bool overridden = (baseCfg.invertMode != InvertMode::Off || baseCfg.rainbowCursor);
            spec.cfg.invertMode = InvertMode::Off;
            spec.cfg.realInvertCursor = false;
            spec.cfg.rainbowCursor = false;
            spec.pattern = DemoPattern::PointerInspect;
            spec.badge = markPreview(fc::i18n::Tr(L"Fixed color"), overridden);
        } else if (id == 1) {
            const bool overridden = (baseCfg.invertMode != InvertMode::Color);
            spec.cfg.invertMode = InvertMode::Color;
            spec.cfg.realInvertCursor = true;
            spec.cfg.rainbowCursor = false;
            spec.pattern = DemoPattern::InvertSplit;
            spec.badge = markPreview(fc::i18n::Tr(L"Color invert"), overridden);
        } else if (id == 2) {
            const bool overridden = (baseCfg.invertMode != InvertMode::BW);
            spec.cfg.invertMode = InvertMode::BW;
            spec.cfg.realInvertCursor = true;
            spec.cfg.rainbowCursor = false;
            spec.pattern = DemoPattern::InvertSplit;
            spec.badge = markPreview(fc::i18n::Tr(L"B&W invert"), overridden);
        } else {
            const bool overridden = !baseCfg.rainbowCursor;
            spec.cfg.rainbowCursor = true;
            spec.cfg.invertMode = InvertMode::Off;
            spec.cfg.realInvertCursor = false;
            spec.pattern = DemoPattern::RainbowRest;
            spec.badge = markPreview(fc::i18n::Tr(L"Rainbow pointer"), overridden);
        }
        break;
    }

    case SettingsUI::HitKind::TrailTile: {
        if (!baseCfg.enableTrail) {
            spec.key = 0; // Disabled while fluid trail is off: keep truthful live preview
            break;
        }
        const auto targetTrail = static_cast<TrailStyle>(id);
        const bool overridden = (baseCfg.trailStyle != targetTrail);
        spec.cfg.trailStyle = targetTrail;
        spec.pattern = DemoPattern::TrailSweep;
        spec.badge = markPreview(TrailStyleDisplayName(spec.cfg.trailStyle), overridden);
        spec.key = 200 + id;
        break;
    }

    case SettingsUI::HitKind::ColorSwatch:
        spec.key = 300 + id;
        if (id == 3) {
            const bool overridden = !baseCfg.enableTrail;
            spec.cfg.enableTrail = true;
            spec.pattern = DemoPattern::TrailSweep;
            spec.badge = markPreview(fc::i18n::Tr(L"Trail"), overridden);
        } else {
            spec.pattern = DemoPattern::PointerInspect;
            spec.badge = (id == 0) ? fc::i18n::Tr(L"Pointer") : (id == 1 ? fc::i18n::Tr(L"Glow") : fc::i18n::Tr(L"Glow 2"));
        }
        break;

    case SettingsUI::HitKind::MorphTile: {
        if (!baseCfg.enableMorph) {
            spec.key = 0; // Disabled while move morph is off: keep truthful live preview
            break;
        }
        const MorphAnimStyle targetAnim = (id == 0) ? MorphAnimStyle::Grow : MorphAnimStyle::Spin;
        const bool overridden = (baseCfg.morphAnimation != targetAnim);
        spec.cfg.morphAnimation = targetAnim;
        spec.cfg.enableTrail = true;
        spec.pattern = DemoPattern::MorphCycle;
        spec.badge = markPreview((id == 0) ? fc::i18n::Tr(L"Stretch (default)") : fc::i18n::Tr(L"Arc return (classic)"), overridden);
        spec.key = 400 + id;
        break;
    }

    case SettingsUI::HitKind::ToggleSwitch:
        spec.key = 500 + id;
        switch (id) {
        case TGL_BREATHING:
            spec.cfg.breathingEffect = true;
            spec.cfg.glowStrength = std::max(spec.cfg.glowStrength, 0.44f);
            spec.pattern = DemoPattern::BreathingRest;
            spec.badge = markPreview(fc::i18n::Tr(L"Breathing glow"), !baseCfg.breathingEffect);
            break;
        case TGL_ENABLE_TRAIL:
            if (!baseCfg.enableTrail) {
                spec.key = 0; // Hovering an OFF master switch shows real current (no-trail) state
                break;
            }
            spec.pattern = DemoPattern::TrailSweep;
            spec.badge = fc::i18n::Tr(L"Enable fluid trail");
            break;
        case TGL_SPEED_COLORS:
            if (!baseCfg.enableTrail) { spec.key = 0; break; }
            spec.cfg.speedColors = true;
            spec.pattern = DemoPattern::SpeedGradient;
            spec.badge = markPreview(fc::i18n::Tr(L"Speed colors"), !baseCfg.speedColors);
            break;
        case TGL_SLASH_EFFECT:
            if (!baseCfg.enableTrail) { spec.key = 0; break; }
            spec.cfg.slashEffect = true;
            spec.pattern = DemoPattern::SlashWhip;
            spec.badge = markPreview(fc::i18n::Tr(L"Speed slash"), !baseCfg.slashEffect);
            break;
        case TGL_SPARKS:
            if (!baseCfg.enableTrail) { spec.key = 0; break; }
            spec.cfg.sparkParticles = true;
            spec.cfg.glowStrength = std::max(spec.cfg.glowStrength, 0.35f);
            spec.pattern = DemoPattern::SparkArc;
            spec.badge = markPreview(fc::i18n::Tr(L"Spark particles"), !baseCfg.sparkParticles);
            break;
        case TGL_ENABLE_MORPH:
            if (!baseCfg.enableMorph) { spec.key = 0; break; }
            spec.cfg.enableTrail = true;
            spec.pattern = DemoPattern::MorphCycle;
            spec.badge = fc::i18n::Tr(L"Enable move morph");
            break;
        case TGL_CLICK_PULSE:
            spec.cfg.clickPulse = true;
            spec.pattern = DemoPattern::ClickPulseDemo;
            spec.badge = markPreview(fc::i18n::Tr(L"Click glow pulse"), !baseCfg.clickPulse);
            break;
        case TGL_PHYSICS_BLUR:
            spec.cfg.enableTrail = true;
            spec.cfg.physicsMotionBlur = true;
            spec.pattern = DemoPattern::MotionBlurDash;
            spec.badge = markPreview(fc::i18n::Tr(L"Motion blur"), !baseCfg.physicsMotionBlur || !baseCfg.enableTrail);
            break;
        case TGL_SHAKE_LOCATE:
            spec.cfg.shakeToLocate = true;
            spec.cfg.enableMorph = false;
            spec.pattern = DemoPattern::ShakeLocateDemo;
            spec.badge = markPreview(fc::i18n::Tr(L"Shake to locate"), !baseCfg.shakeToLocate);
            break;
        default:
            spec.key = 0;
            break;
        }
        break;

    case SettingsUI::HitKind::Slider:
        spec.key = 600 + id;
        spec.badge = fc::i18n::Tr(kSliderSpecs[id].label);
        switch (id) {
        case SLD_ARROW_SIZE:
        case SLD_GLOW_WIDTH:
            spec.pattern = DemoPattern::PointerInspect;
            break;
        case SLD_SKIN_OFF_X:
        case SLD_SKIN_OFF_Y:
            spec.pattern = DemoPattern::SkinHotspot;
            break;
        case SLD_TRAIL_WIDTH:
        case SLD_TRAIL_DUR:
        case SLD_TRAIL_OPACITY:
        case SLD_TRAIL_NODES:
            spec.cfg.enableTrail = true;
            spec.pattern = DemoPattern::TrailSweep;
            if (!baseCfg.enableTrail) {
                spec.badge = markPreview(fc::i18n::Tr(kSliderSpecs[id].label), true);
            }
            break;
        case SLD_MORPH_SPEED:
        case SLD_MORPH_FULL:
        case SLD_MORPH_IN:
        case SLD_MORPH_OUT:
            spec.cfg.enableMorph = true;
            spec.cfg.enableTrail = true;
            spec.pattern = DemoPattern::MorphCycle;
            if (!baseCfg.enableMorph) {
                spec.badge = markPreview(fc::i18n::Tr(kSliderSpecs[id].label), true);
            }
            break;
        case SLD_AUTO_HIDE:
            if (baseCfg.autoHideDelaySec < 0.5f) {
                spec.key = 0; // Auto-hide is Off: don't pretend it's hiding
            } else {
                spec.cfg.autoHideDelaySec = 0.80f;
                spec.pattern = DemoPattern::AutoHideDemo;
                spec.badge = std::wstring(fc::i18n::Tr(L"Idle auto-hide")) + fc::i18n::Tr(L" · Fast preview");
            }
            break;
        default:
            spec.key = 0;
            break;
        }
        break;

    default:
        break;
    }
    return spec;
}

void EvaluateDemoPose(DemoPattern pattern, double elapsed, float w, float h, float dpiScale,
                      float& outX, float& outY, bool& outLeftDown) {
    const float cx = w * 0.50f;
    const float cy = h * 0.54f;
    const float ampX = w * 0.40f;
    const float ampY = h * 0.28f;
    outLeftDown = false;

    auto easeInOut = [](float u) {
        u = std::clamp(u, 0.0f, 1.0f);
        return u * u * (3.0f - 2.0f * u);
    };

    switch (pattern) {
    case DemoPattern::PointerInspect: {
        outX = cx + std::sin(static_cast<float>(elapsed) * 1.4f) * (14.0f * dpiScale);
        outY = cy + std::sin(static_cast<float>(elapsed) * 2.8f) * (5.0f * dpiScale);
        break;
    }
    case DemoPattern::SkinHotspot:
    case DemoPattern::BreathingRest: {
        outX = cx;
        outY = cy;
        break;
    }
    case DemoPattern::RainbowRest: {
        outX = cx + std::sin(static_cast<float>(elapsed) * 1.15f) * (18.0f * dpiScale);
        outY = cy + std::sin(static_cast<float>(elapsed) * 2.30f) * (6.0f * dpiScale);
        break;
    }
    case DemoPattern::ClickPulseDemo: {
        const float phase = static_cast<float>(std::fmod(elapsed, 0.88));
        outX = cx + std::sin(static_cast<float>(elapsed) * 0.9f) * (6.0f * dpiScale);
        outY = cy;
        outLeftDown = (phase < 0.09f);
        break;
    }
    case DemoPattern::InvertSplit: {
        const float s = std::sin(static_cast<float>(elapsed) * 1.55f);
        outX = cx + s * (w * 0.32f);
        outY = cy + std::sin(static_cast<float>(elapsed) * 0.85f) * (h * 0.14f);
        break;
    }
    case DemoPattern::TrailSweep: {
        // High-speed continuous figure-8 (~1800 DIP/s peak) so cursor fully melts into the trail ribbon
        const float a = static_cast<float>(elapsed) * 6.2f;
        outX = cx + std::sin(a) * ampX;
        outY = cy + std::sin(a * 2.0f) * ampY;
        break;
    }
    case DemoPattern::SpeedGradient: {
        // Alternates slow cruise (~450 DIP/s) and blistering whip (~2300 DIP/s) to show speed color shift
        const float period = 2.0f;
        const float ph = static_cast<float>(std::fmod(elapsed, period));
        if (ph < 1.15f) {
            const float u = ph / 1.15f;
            outX = w * 0.14f + (w * 0.72f) * u;
            outY = cy + std::sin(u * 3.14159265f) * (ampY * 0.75f);
        } else if (ph < 1.52f) {
            const float u = easeInOut((ph - 1.15f) / 0.37f);
            outX = w * 0.86f - (w * 0.72f) * u;
            outY = cy - std::sin(u * 3.14159265f) * (ampY * 1.10f);
        } else {
            outX = w * 0.14f;
            outY = cy;
        }
        break;
    }
    case DemoPattern::SlashWhip:
    case DemoPattern::MotionBlurDash: {
        // Blistering diagonal whips (~2900 DIP/s peak) so space-slash flare & shutter streaks shine vividly
        const float period = 1.25f;
        const float ph = static_cast<float>(std::fmod(elapsed, period));
        const float xL = w * 0.08f;
        const float xR = w * 0.92f;
        const float yT = h * 0.30f;
        const float yB = h * 0.76f;
        if (ph < 0.21f) {
            const float u = easeInOut(ph / 0.21f);
            outX = xL + (xR - xL) * u;
            outY = yB + (yT - yB) * u - std::sin(u * 3.14159265f) * (10.0f * dpiScale);
        } else if (ph < 0.62f) {
            outX = xR;
            outY = yT;
        } else if (ph < 0.83f) {
            const float u = easeInOut((ph - 0.62f) / 0.21f);
            outX = xR + (xL - xR) * u;
            outY = yT + (yB - yT) * u + std::sin(u * 3.14159265f) * (10.0f * dpiScale);
        } else {
            outX = xL;
            outY = yB;
        }
        break;
    }
    case DemoPattern::SparkArc: {
        // Continuous high-velocity Lissajous loop (~2400 DIP/s, well above 1.9*morphFullSpeed) so sparks shower brightly!
        const float a = static_cast<float>(elapsed) * 7.8f;
        outX = cx + std::sin(a) * (w * 0.43f);
        outY = cy + std::sin(a * 2.0f) * (h * 0.28f);
        break;
    }
    case DemoPattern::MorphCycle: {
        // High-speed swipe (~2100 DIP/s -> morph = 1.00 full melt into trail) -> clean pause & reform
        const float period = 2.10f;
        const float ph = static_cast<float>(std::fmod(elapsed, period));
        const float xL = w * 0.12f;
        const float xR = w * 0.88f;
        if (ph < 0.30f) {
            const float u = easeInOut(ph / 0.30f);
            outX = xL + (xR - xL) * u;
            outY = cy + std::sin(u * 3.14159265f) * (-ampY * 1.15f);
        } else if (ph < 1.05f) {
            outX = xR;
            outY = cy;
        } else if (ph < 1.35f) {
            const float u = easeInOut((ph - 1.05f) / 0.30f);
            outX = xR + (xL - xR) * u;
            outY = cy + std::sin(u * 3.14159265f) * (ampY * 1.15f);
        } else {
            outX = xL;
            outY = cy;
        }
        break;
    }
    case DemoPattern::ShakeLocateDemo: {
        // Genuine >=5 reversals with ~160 DIP strokes (~930 DIP > 460 DIP threshold within 0.55s)
        // so MotionEngine triggers full 2.45x shake enlargement centered cleanly in the stage!
        const float period = 2.40f;
        const float ph = static_cast<float>(std::fmod(elapsed, period));
        const float shakeCy = h * 0.34f;
        if (ph < 0.72f) {
            const float ampShake = std::min(w * 0.34f, 82.0f * dpiScale);
            outX = cx + std::sin(ph * 6.2831853f * 5.0f) * ampShake;
            outY = shakeCy + std::sin(ph * 6.2831853f * 2.5f) * (5.0f * dpiScale);
        } else {
            outX = cx;
            outY = shakeCy;
        }
        break;
    }
    case DemoPattern::AutoHideDemo: {
        const float period = 2.90f;
        const float ph = static_cast<float>(std::fmod(elapsed, period));
        if (ph < 0.45f) {
            const float u = easeInOut(ph / 0.45f);
            outX = cx - (w * 0.16f) * (1.0f - u);
            outY = cy;
        } else if (ph < 2.35f) {
            outX = cx;
            outY = cy;
        } else {
            const float u = easeInOut((ph - 2.35f) / 0.55f);
            outX = cx - (w * 0.16f) * u;
            outY = cy;
        }
        break;
    }
    case DemoPattern::AmbientLoop:
    default: {
        // Showcase BOTH full-speed melt into fluid trail (~2100 DIP/s -> morph = 1.0) AND crisp resting pointer!
        const float period = 3.00f;
        const float ph = static_cast<float>(std::fmod(elapsed, period));
        const float xL = w * 0.12f;
        const float xR = w * 0.88f;
        if (ph < 0.32f) {
            // Fast upper curved whip left -> right (full melt into trail!)
            const float u = easeInOut(ph / 0.32f);
            outX = xL + (xR - xL) * u;
            outY = cy - std::sin(u * 3.14159265f) * (ampY * 1.12f);
        } else if (ph < 1.15f) {
            // Smooth stop & full bloom back to crisp pointer on the right (shows invert on light side!)
            outX = xR;
            outY = cy;
        } else if (ph < 1.47f) {
            // Fast lower curved whip right -> left (full melt into trail!)
            const float u = easeInOut((ph - 1.15f) / 0.32f);
            outX = xR + (xL - xR) * u;
            outY = cy + std::sin(u * 3.14159265f) * (ampY * 1.12f);
        } else if (ph < 2.30f) {
            // Smooth stop & full bloom back on the left (shows invert on dark side!)
            outX = xL;
            outY = cy;
        } else {
            // Gentle slow glide toward left-start (shows low-speed crisp pointer without trail)
            const float u = easeInOut((ph - 2.30f) / 0.70f);
            outX = xL + std::sin(u * 3.14159265f) * (36.0f * dpiScale);
            outY = cy;
        }
        break;
    }
    }
}

void DrawPillToggle(Gdiplus::Graphics& g, float x, float y, float w, float h, bool on, bool hover, const Palette& pal) {
    Gdiplus::Color trackC = on ? pal.accent : (hover ? pal.tileBorder : pal.toggleOffBg);
    Gdiplus::SolidBrush trackBr(trackC);
    FillRoundRect(g, trackBr, x, y, w, h, h * 0.5f);

    float pad = h * 0.16f;
    float knobD = h - pad * 2.0f;
    float kx = on ? (x + w - pad - knobD) : (x + pad);
    float ky = y + pad;
    Gdiplus::SolidBrush knobBr(pal.toggleThumb);
    g.FillEllipse(&knobBr, kx, ky, knobD, knobD);
}

void DrawNavIcon(Gdiplus::Graphics& g, int tabIdx, float cx, float cy, float sz, Gdiplus::Color c) {
    Gdiplus::Pen pen(c, std::max(1.4f, sz * 0.11f));
    pen.SetLineCap(Gdiplus::LineCapRound, Gdiplus::LineCapRound, Gdiplus::DashCapRound);
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    Gdiplus::SolidBrush br(c);

    if (tabIdx == 0) {
        // Sparkle / appearance icon
        Gdiplus::PointF pts[8] = {
            { cx, cy - sz * 0.48f },
            { cx + sz * 0.13f, cy - sz * 0.13f },
            { cx + sz * 0.48f, cy },
            { cx + sz * 0.13f, cy + sz * 0.13f },
            { cx, cy + sz * 0.48f },
            { cx - sz * 0.13f, cy + sz * 0.13f },
            { cx - sz * 0.48f, cy },
            { cx - sz * 0.13f, cy - sz * 0.13f }
        };
        g.DrawPolygon(&pen, pts, 8);
    } else if (tabIdx == 1) {
        // Three horizontal sliders icon
        float x0 = cx - sz * 0.42f;
        float x1 = cx + sz * 0.42f;
        float ys[3] = { cy - sz * 0.30f, cy, cy + sz * 0.30f };
        float ks[3] = { cx - sz * 0.14f, cx + sz * 0.18f, cx - sz * 0.04f };
        float kr = sz * 0.11f;
        for (int i = 0; i < 3; ++i) {
            g.DrawLine(&pen, x0, ys[i], x1, ys[i]);
            g.FillEllipse(&br, ks[i] - kr, ys[i] - kr, kr * 2.0f, kr * 2.0f);
        }
    } else {
        // Chip / engine icon
        float hs = sz * 0.30f;
        DrawRoundRect(g, pen, cx - hs, cy - hs, hs * 2.0f, hs * 2.0f, sz * 0.09f);
        float p0 = hs;
        float p1 = sz * 0.46f;
        float off = sz * 0.14f;
        g.DrawLine(&pen, cx - off, cy - p0, cx - off, cy - p1);
        g.DrawLine(&pen, cx + off, cy - p0, cx + off, cy - p1);
        g.DrawLine(&pen, cx - off, cy + p0, cx - off, cy + p1);
        g.DrawLine(&pen, cx + off, cy + p0, cx + off, cy + p1);
        g.DrawLine(&pen, cx - p0, cy - off, cx - p1, cy - off);
        g.DrawLine(&pen, cx - p0, cy + off, cx - p1, cy + off);
        g.DrawLine(&pen, cx + p0, cy - off, cx + p1, cy - off);
        g.DrawLine(&pen, cx + p0, cy + off, cx + p1, cy + off);
    }
}

void DrawPresetBadge(Gdiplus::Graphics& g, ThemePreset preset, const AppConfig& liveCfg, float x, float y, float sz) {
    // Crisp dark circular/rounded badge showing the preset's actual 3-color signature
    Gdiplus::SolidBrush darkBr(Gdiplus::Color(255, 14, 18, 28));
    FillRoundRect(g, darkBr, x, y, sz, sz, sz * 0.30f);

    if (preset == ThemePreset::Custom) {
        // Multi-hue spectrum ring representing custom tuning
        const Gdiplus::Color cols[4] = {
            Gdiplus::Color(255, 56, 189, 248),
            Gdiplus::Color(255, 168, 85, 247),
            Gdiplus::Color(255, 244, 114, 182),
            Gdiplus::Color(255, 52, 211, 153)
        };
        float pad = sz * 0.22f;
        float d = sz - pad * 2.0f;
        for (int i = 0; i < 4; ++i) {
            Gdiplus::Pen ap(cols[i], std::max(2.0f, sz * 0.12f));
            g.DrawArc(&ap, x + pad, y + pad, d, d, i * 90.0f - 45.0f, 82.0f);
        }
        Gdiplus::SolidBrush cBr(Gdiplus::Color(255, 241, 245, 249));
        float cd = sz * 0.22f;
        g.FillEllipse(&cBr, x + (sz - cd) * 0.5f, y + (sz - cd) * 0.5f, cd, cd);
        return;
    }

    AppConfig sample = liveCfg;
    sample.ApplyPreset(preset);
    ThemeColors tc = sample.ResolveTheme();

    if (preset == ThemePreset::Invert) {
        // Split light/dark diagonal badge for Invert
        Gdiplus::GraphicsPath clipPath;
        AddRoundRect(clipPath, x, y, sz, sz, sz * 0.30f);
        Gdiplus::GraphicsState st = g.Save();
        g.SetClip(&clipPath);
        Gdiplus::PointF tri[3] = { { x + sz, y }, { x + sz, y + sz }, { x, y + sz } };
        Gdiplus::SolidBrush lightBr(Gdiplus::Color(255, 236, 242, 250));
        g.FillPolygon(&lightBr, tri, 3);
        g.Restore(st);
    } else if (preset == ThemePreset::Obsidian) {
        Gdiplus::SolidBrush lightBg(Gdiplus::Color(255, 234, 239, 246));
        FillRoundRect(g, lightBg, x, y, sz, sz, sz * 0.30f);
    }

    // Mini glowing comet dot + halo inside the badge
    float cx = x + sz * 0.50f;
    float cy = y + sz * 0.50f;
    float rOuter = sz * 0.34f;
    float rInner = sz * 0.20f;
    Gdiplus::SolidBrush glowBr(ToGpColor(tc.trailEdge, 0.55f));
    g.FillEllipse(&glowBr, cx - rOuter, cy - rOuter, rOuter * 2.0f, rOuter * 2.0f);

    Gdiplus::SolidBrush coreBr(ToGpColor(tc.arrowFill, 0.96f));
    g.FillEllipse(&coreBr, cx - rInner, cy - rInner, rInner * 2.0f, rInner * 2.0f);

    Gdiplus::Pen rimP(ToGpColor(tc.arrowRim, 0.92f), std::max(1.2f, sz * 0.065f));
    g.DrawEllipse(&rimP, cx - rInner, cy - rInner, rInner * 2.0f, rInner * 2.0f);
}

void DrawMorphIcon(Gdiplus::Graphics& g, MorphAnimStyle style, const ThemeColors& tc, float cx, float cy, float sz) {
    Gdiplus::Color core = ToGpColor(tc.trailCore, 0.92f);
    Gdiplus::Color edge = ToGpColor(tc.trailEdge, 0.72f);
    Gdiplus::Color fill = ToGpColor(tc.arrowFill, 0.96f);
    Gdiplus::Color rim  = ToGpColor(tc.arrowRim, 0.90f);

    if (style == MorphAnimStyle::Grow) {
        // Directional dotted growth axis + upright crisp mini arrow
        Gdiplus::Pen dashP(edge, std::max(1.3f, sz * 0.07f));
        dashP.SetDashStyle(Gdiplus::DashStyleDot);
        g.DrawLine(&dashP, cx - sz * 0.45f, cy + sz * 0.34f, cx + sz * 0.02f, cy - sz * 0.14f);
        Gdiplus::SolidBrush orbBr(core);
        float r0 = sz * 0.12f;
        g.FillEllipse(&orbBr, cx - sz * 0.45f - r0, cy + sz * 0.34f - r0, r0 * 2.0f, r0 * 2.0f);

        Gdiplus::PointF pts[4] = {
            { cx - sz * 0.04f, cy - sz * 0.38f },
            { cx + sz * 0.42f, cy - sz * 0.02f },
            { cx + sz * 0.16f, cy + sz * 0.06f },
            { cx + sz * 0.06f, cy + sz * 0.32f }
        };
        Gdiplus::SolidBrush fBr(fill);
        Gdiplus::Pen rP(rim, std::max(1.1f, sz * 0.055f));
        rP.SetLineJoin(Gdiplus::LineJoinRound);
        g.FillPolygon(&fBr, pts, 4);
        g.DrawPolygon(&rP, pts, 4);
    } else {
        // Curved spin recovery arc + mini dart
        float ar = sz * 0.38f;
        Gdiplus::Pen arcP(core, std::max(1.6f, sz * 0.08f));
        arcP.SetStartCap(Gdiplus::LineCapRound);
        arcP.SetEndCap(Gdiplus::LineCapRound);
        g.DrawArc(&arcP, cx - ar, cy - ar, ar * 2.0f, ar * 2.0f, 150.0f, 235.0f);

        Gdiplus::PointF pts[3] = {
            { cx + sz * 0.02f, cy - sz * 0.24f },
            { cx + sz * 0.34f, cy + sz * 0.16f },
            { cx - sz * 0.06f, cy + sz * 0.16f }
        };
        Gdiplus::SolidBrush fBr(fill);
        Gdiplus::Pen rP(rim, std::max(1.1f, sz * 0.055f));
        rP.SetLineJoin(Gdiplus::LineJoinRound);
        g.FillPolygon(&fBr, pts, 3);
        g.DrawPolygon(&rP, pts, 3);
    }
}

std::unique_ptr<Gdiplus::Bitmap> RenderSdfBitmap(
    SdfRasterizer& rast,
    int pxW,
    int pxH,
    const MotionSnapshot& snap,
    const AppConfig& cfg,
    bool showArrow) {

    auto bmp = std::make_unique<Gdiplus::Bitmap>(pxW, pxH, PixelFormat32bppPARGB);
    if (!bmp || bmp->GetLastStatus() != Gdiplus::Ok) return nullptr;

    Gdiplus::Rect rc(0, 0, pxW, pxH);
    Gdiplus::BitmapData bd{};
    if (bmp->LockBits(&rc, Gdiplus::ImageLockModeWrite, PixelFormat32bppPARGB, &bd) != Gdiplus::Ok) {
        return nullptr;
    }

    RasterTarget rt{};
    rt.bgra = static_cast<uint8_t*>(bd.Scan0);
    rt.width = pxW;
    rt.height = pxH;
    rt.strideBytes = bd.Stride;
    rt.originX = 0.0f;
    rt.originY = 0.0f;
    rt.clearBeforeDraw = true;

    rast.RenderToBuffer(rt, snap, cfg, showArrow, nullptr);
    bmp->UnlockBits(&bd);
    return bmp;
}

} // namespace

SettingsUI::SettingsUI() {
    Gdiplus::GdiplusStartupInput gsi;
    Gdiplus::GdiplusStartup(&gdiplusToken_, &gsi, nullptr);
    for (int i = 0; i < 16; ++i) {
        customColorSlots_[i] = RGB(220, 228, 240);
    }
}

SettingsUI::~SettingsUI() {
    Close();
    if (inlineEditFont_) {
        DeleteObject(inlineEditFont_);
        inlineEditFont_ = nullptr;
    }
    if (cachedBigIcon_) {
        DestroyIcon(cachedBigIcon_);
        cachedBigIcon_ = nullptr;
    }
    if (cachedSmIcon_) {
        DestroyIcon(cachedSmIcon_);
        cachedSmIcon_ = nullptr;
    }
    for (auto& b : cursorPreviews_) b.reset();
    customSkinPreview_.reset();
    for (auto& b : trailPreviews_) b.reset();
    livePreviewBmp_.reset();
    previewOverlayBuf_.clear();
    previewOverlayBuf_.shrink_to_fit();
    if (gdiplusToken_) {
        Gdiplus::GdiplusShutdown(gdiplusToken_);
        gdiplusToken_ = 0;
    }
}

int SettingsUI::S(int dip) const {
    return MulDiv(dip, static_cast<int>(dpi_), 96);
}

float SettingsUI::Sf(float dip) const {
    return dip * (static_cast<float>(dpi_) / 96.0f);
}

void SettingsUI::RefreshSystemTheme() {
    darkMode_ = QueryWindowsDarkMode();
}

void SettingsUI::ApplyWindowTheme() {
    if (!hwnd_) return;
    BOOL useDark = darkMode_ ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd_, 20, &useDark, sizeof(useDark)); // DWMWA_USE_IMMERSIVE_DARK_MODE
    DWORD cornerPref = 2; // DWMWCP_ROUND
    DwmSetWindowAttribute(hwnd_, 33, &cornerPref, sizeof(cornerPref));
    const Palette pal = MakePalette(darkMode_);
    COLORREF cap = pal.captionColorRef;
    DwmSetWindowAttribute(hwnd_, 35, &cap, sizeof(cap)); // DWMWA_CAPTION_COLOR (Win11+)
}

void SettingsUI::ShowOrFocus(
    HINSTANCE hInstance,
    HICON windowIcon,
    bool enabled,
    const AppConfig& cfg,
    bool autoStart,
    bool uiAccessActive,
    const SettingsCallbacks& callbacks) {

    callbacks_ = callbacks;
    currentEnabled_ = enabled;
    currentCfg_ = cfg;
    currentAutoStart_ = autoStart;
    currentUIAccess_ = uiAccessActive;

    if (IsOpen()) {
        RefreshSystemTheme();
        ApplyWindowTheme();
        EnsurePreviewBitmaps();
        RebuildLayout();
        ShowWindow(hwnd_, SW_RESTORE);
        SetForegroundWindow(hwnd_);
        RequestRepaint();
        return;
    }

    hInstance_ = hInstance;
    RefreshSystemTheme();

    INITCOMMONCONTROLSEX icc{ sizeof(icc), ICC_WIN95_CLASSES };
    InitCommonControlsEx(&icc);

    // Load icons and register the window class ONCE per process lifetime (zero USER object leak on reopen!)
    if (!cachedBigIcon_) {
        cachedBigIcon_ = static_cast<HICON>(LoadImageW(
            hInstance_, MAKEINTRESOURCEW(101), IMAGE_ICON,
            GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR));
    }
    if (!cachedSmIcon_) {
        cachedSmIcon_ = static_cast<HICON>(LoadImageW(
            hInstance_, MAKEINTRESOURCEW(101), IMAGE_ICON,
            GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
    }
    if (!wndClassRegistered_) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = StaticWndProc;
        wc.hInstance = hInstance_;
        wc.hIcon = cachedBigIcon_ ? cachedBigIcon_ : (windowIcon ? windowIcon : LoadIconW(nullptr, IDI_APPLICATION));
        wc.hIconSm = cachedSmIcon_ ? cachedSmIcon_ : wc.hIcon;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = nullptr;
        wc.lpszClassName = kSettingsClassName;
        if (RegisterClassExW(&wc) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS) {
            wndClassRegistered_ = true;
        }
    }

    POINT pt{};
    GetCursorPos(&pt);
    HMONITOR hMon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(hMon, &mi);

    dpi_ = 96;
    if (HMODULE hUser32 = GetModuleHandleW(L"user32.dll")) {
        using GetDpiForSystemFn = UINT(WINAPI*)();
        if (auto fn = reinterpret_cast<GetDpiForSystemFn>(GetProcAddress(hUser32, "GetDpiForSystem"))) {
            UINT d = fn();
            if (d >= 96) dpi_ = d;
        }
    }

    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    const DWORD exStyle = WS_EX_APPWINDOW;

    auto computeClampedClientHDip = [&](UINT targetDpi) -> int {
        RECT probe{ 0, 0, MulDiv(kClientWDip, static_cast<int>(targetDpi), 96), MulDiv(kClientHDip, static_cast<int>(targetDpi), 96) };
        AdjustWindowRectExForDpi(&probe, style, FALSE, exStyle, targetDpi);
        const int chromeH = (probe.bottom - probe.top) - MulDiv(kClientHDip, static_cast<int>(targetDpi), 96);
        const int workH = (mi.rcWork.bottom - mi.rcWork.top) - 16;
        const int availClientPx = std::max(280, workH - chromeH);
        const int availDip = MulDiv(availClientPx, 96, static_cast<int>(targetDpi));
        return std::clamp(availDip, 420, kClientHDip);
    };

    clientHDip_ = computeClampedClientHDip(dpi_);
    contentScrollY_ = 0;
    minimized_ = false;

    RECT wr{ 0, 0, S(kClientWDip), S(clientHDip_) };
    AdjustWindowRectExForDpi(&wr, style, FALSE, exStyle, dpi_);
    int winW = wr.right - wr.left;
    int winH = wr.bottom - wr.top;
    int posX = std::max(mi.rcWork.left + 8, mi.rcWork.left + ((mi.rcWork.right - mi.rcWork.left) - winW) / 2);
    int posY = std::max(mi.rcWork.top + 8,  mi.rcWork.top  + ((mi.rcWork.bottom - mi.rcWork.top) - winH) / 2);

    std::wstring title = std::wstring(L"FluidCursor v") + kAppVersionW + fc::i18n::Tr(L" Settings");
    hwnd_ = CreateWindowExW(
        exStyle,
        kSettingsClassName,
        title.c_str(),
        style,
        posX, posY, winW, winH,
        nullptr, nullptr, hInstance_, this);
    if (!hwnd_) return;

    UINT actualDpi = GetDpiForWindow(hwnd_);
    if (actualDpi >= 96 && actualDpi != dpi_) {
        dpi_ = actualDpi;
        clientHDip_ = computeClampedClientHDip(dpi_);
        RECT r2{ 0, 0, S(kClientWDip), S(clientHDip_) };
        AdjustWindowRectExForDpi(&r2, style, FALSE, exStyle, dpi_);
        int w2 = r2.right - r2.left;
        int h2 = r2.bottom - r2.top;
        int x2 = std::max(mi.rcWork.left + 8, mi.rcWork.left + ((mi.rcWork.right - mi.rcWork.left) - w2) / 2);
        int y2 = std::max(mi.rcWork.top + 8,  mi.rcWork.top  + ((mi.rcWork.bottom - mi.rcWork.top) - h2) / 2);
        SetWindowPos(hwnd_, nullptr, x2, y2, w2, h2, SWP_NOZORDER | SWP_NOACTIVATE);
    }

    ApplyWindowTheme();
    EnsurePreviewBitmaps();
    RebuildLayout();
    SyncPreviewTimer();

    ShowWindow(hwnd_, SW_SHOW);
    UpdateWindow(hwnd_);
    SetForegroundWindow(hwnd_);
}

void SettingsUI::SyncFromState(bool enabled, const AppConfig& cfg, bool autoStart, bool uiAccessActive) {
    currentEnabled_ = enabled;
    currentCfg_ = cfg;
    currentAutoStart_ = autoStart;
    currentUIAccess_ = uiAccessActive;
    if (!IsOpen()) return;
    const std::wstring title = std::wstring(L"FluidCursor v") + kAppVersionW + fc::i18n::Tr(L" Settings");
    SetWindowTextW(hwnd_, title.c_str());
    EnsurePreviewBitmaps();
    RebuildLayout();
    RequestRepaint();
}

void SettingsUI::SetHotkeyConflicts(bool toggleConflict, bool settingsConflict) {
    if (hotkeyConflict_[0] == toggleConflict && hotkeyConflict_[1] == settingsConflict) return;
    hotkeyConflict_[0] = toggleConflict;
    hotkeyConflict_[1] = settingsConflict;
    if (IsOpen()) {
        RebuildLayout();
        RequestRepaint();
    }
}

void SettingsUI::SetConfigSaveState(bool saveFailed, bool autoSavePaused) {
    if (configSaveFailed_ == saveFailed && configAutoSavePaused_ == autoSavePaused) return;
    configSaveFailed_ = saveFailed;
    configAutoSavePaused_ = autoSavePaused;
    if (IsOpen()) {
        RebuildLayout();
        RequestRepaint();
    }
}

void SettingsUI::SetHardwareStatus(HwPointerStatus status) {
    if (hwStatus_ == status) return;
    hwStatus_ = status;
    if (IsOpen() && activeTab_ == 2) {
        RequestRepaint();
    }
}

void SettingsUI::Close() {
    CommitSliderInlineEdit(false);
    if (hwnd_ && IsWindow(hwnd_)) {
        if (previewTimerRunning_) {
            KillTimer(hwnd_, kPreviewTimerId);
            previewTimerRunning_ = false;
        }
        DestroyWindow(hwnd_);
    }
    hwnd_ = nullptr;
}

void SettingsUI::RequestRepaint() {
    if (hwnd_ && IsWindow(hwnd_)) {
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

RECT SettingsUI::LivePreviewStageRect() const {
    if (activeTab_ == 0) {
        return { S(190), S(40) - contentScrollY_, S(190 + 532), S(40 + 108) - contentScrollY_ };
    }
    if (activeTab_ == 1) {
        return { S(190), S(40) - contentScrollY_, S(190 + 532), S(40 + 104) - contentScrollY_ };
    }
    return { 0, 0, 0, 0 };
}

void SettingsUI::RequestPreviewRepaint() {
    if (!hwnd_ || !IsWindow(hwnd_) || minimized_) return;
    if (languagePopupOpen_) return;
    const RECT pr = LivePreviewStageRect();
    if (pr.right > pr.left && pr.bottom > pr.top && pr.bottom > 0 && pr.top < S(clientHDip_)) {
        InvalidateRect(hwnd_, &pr, FALSE);
    }
}

void SettingsUI::SyncPreviewTimer() {
    if (!hwnd_ || !IsWindow(hwnd_)) return;
    const bool wantTimer = !minimized_ && (activeTab_ == 0 || activeTab_ == 1);
    if (wantTimer && !previewTimerRunning_) {
        SetTimer(hwnd_, kPreviewTimerId, kPreviewTimerMs, nullptr);
        previewTimerRunning_ = true;
        LARGE_INTEGER freq{}, now{};
        QueryPerformanceFrequency(&freq);
        QueryPerformanceCounter(&now);
        previewLastTickSec_ = (freq.QuadPart > 0) ? (static_cast<double>(now.QuadPart) / static_cast<double>(freq.QuadPart)) : 0.0;
    } else if (!wantTimer && previewTimerRunning_) {
        KillTimer(hwnd_, kPreviewTimerId);
        previewTimerRunning_ = false;
    }
}

void SettingsUI::StepLivePreview(double dtSec) {
    const RECT sr = LivePreviewStageRect();
    const int sw = sr.right - sr.left;
    const int sh = sr.bottom - sr.top;
    if (sw <= 8 || sh <= 8) return;

    const float dpiScale = static_cast<float>(dpi_) / 96.0f;
    const DemoSpec spec = BuildDemoSpec(currentCfg_, hitItems_, hoverIndex_, activeSliderId_);

    auto resetAndWarm = [&]() {
        previewLastDemoKey_ = spec.key;
        previewDemoElapsed_ = 0.0;
        previewPrevDown_ = false;
        float x0 = 0.0f, y0 = 0.0f;
        bool d0 = false;
        EvaluateDemoPose(spec.pattern, 0.0, static_cast<float>(sw), static_cast<float>(sh), dpiScale, x0, y0, d0);
        previewClockSec_ = 1.0;
        previewMotion_.Reset(x0, y0, previewClockSec_, dpiScale, CursorShape::Arrow);
        // Warm up 18 frames (~0.30s) so the demo starts mid-action right away
        for (int k = 0; k < 18; ++k) {
            constexpr double step = 1.0 / 60.0;
            previewDemoElapsed_ += step;
            previewClockSec_ += step;
            float px = 0.0f, py = 0.0f;
            bool down = false;
            EvaluateDemoPose(spec.pattern, previewDemoElapsed_, static_cast<float>(sw), static_cast<float>(sh), dpiScale, px, py, down);
            previewMotion_.PushSample(px, py, previewClockSec_);
            if (down != previewPrevDown_) {
                previewMotion_.OnMouseButton(down, px, py, previewClockSec_);
                previewPrevDown_ = down;
            }
            previewMotion_.StepInto(previewClockSec_, dpiScale, spec.cfg, true, CursorShape::Arrow, previewSnap_);
        }
    };

    if (previewLastDemoKey_ != spec.key || previewSnap_.dpiScale <= 0.01f) {
        resetAndWarm();
        return;
    }

    const double clampedDt = std::clamp(dtSec, 0.002, 0.050);
    previewDemoElapsed_ += clampedDt;
    previewClockSec_ += clampedDt;
    float px = 0.0f, py = 0.0f;
    bool down = false;
    EvaluateDemoPose(spec.pattern, previewDemoElapsed_, static_cast<float>(sw), static_cast<float>(sh), dpiScale, px, py, down);
    previewMotion_.PushSample(px, py, previewClockSec_);
    if (down != previewPrevDown_) {
        previewMotion_.OnMouseButton(down, px, py, previewClockSec_);
        previewPrevDown_ = down;
    }
    previewMotion_.StepInto(previewClockSec_, dpiScale, spec.cfg, true, CursorShape::Arrow, previewSnap_);
}

void SettingsUI::DrawLivePreviewStage(
    Gdiplus::Graphics& g,
    const RECT& stageRect,
    const TextAudit& /*audit*/,
    const std::function<void(const wchar_t*, float, float, float, float, bool)>& drawBadge) {

    const int sw = stageRect.right - stageRect.left;
    const int sh = stageRect.bottom - stageRect.top;
    if (sw <= 8 || sh <= 8) return;

    const DemoSpec spec = BuildDemoSpec(currentCfg_, hitItems_, hoverIndex_, activeSliderId_);
    if (previewLastDemoKey_ != spec.key || previewSnap_.dpiScale <= 0.01f) {
        StepLivePreview(1.0 / 60.0);
    }

    const bool isGlowOrTrailDemo =
        (spec.pattern == DemoPattern::TrailSweep ||
         spec.pattern == DemoPattern::SpeedGradient ||
         spec.pattern == DemoPattern::SlashWhip ||
         spec.pattern == DemoPattern::SparkArc ||
         spec.pattern == DemoPattern::MotionBlurDash ||
         spec.pattern == DemoPattern::BreathingRest ||
         spec.pattern == DemoPattern::RainbowRest);
    const bool useSplitBackdrop = (spec.cfg.invertMode != InvertMode::Off) && !isGlowOrTrailDemo;
    // Build/refresh the synthetic BackdropSnapshot matching our exact stage background pixels
    if (previewBackdropW_ != sw || previewBackdropH_ != sh || previewBackdropSplit_ != useSplitBackdrop || !previewSplitBackdrop_.Valid()) {
        previewBackdropW_ = sw;
        previewBackdropH_ = sh;
        previewBackdropSplit_ = useSplitBackdrop;
        previewSplitBackdrop_.originX = 0;
        previewSplitBackdrop_.originY = 0;
        previewSplitBackdrop_.width = sw;
        previewSplitBackdrop_.height = sh;
        previewSplitBackdrop_.bgra.resize(static_cast<size_t>(sw) * static_cast<size_t>(sh) * 4u);
        const int splitX = sw / 2;
        const int splitY = sh / 2;
        const int gridStep = std::max(8, S(16));
        for (int y = 0; y < sh; ++y) {
            for (int x = 0; x < sw; ++x) {
                uint8_t r = 17, gr = 21, b = 32;
                if (useSplitBackdrop) {
                    if (x < splitX) {
                        // Deep cool navy (top) / deep emerald-slate (bottom): clearly distinguishes Color vs B&W invert
                        if (y < splitY) { r = 24; gr = 36; b = 70; }
                        else            { r = 18; gr = 44; b = 48; }
                        if ((x % gridStep == 0) && (y % gridStep == 0)) { r = 46; gr = 62; b = 88; }
                    } else {
                        // Bright cool sky (top) / warm peach-ivory (bottom): light luminance > 0.90
                        if (y < splitY) { r = 224; gr = 236; b = 252; }
                        else            { r = 250; gr = 232; b = 218; }
                        if ((x % gridStep == 0) && (y % gridStep == 0)) { r = 198; gr = 206; b = 220; }
                    }
                } else {
                    if ((x % gridStep == 0) && (y % gridStep == 0)) { r = 36; gr = 44; b = 62; }
                }
                const size_t off = (static_cast<size_t>(y) * static_cast<size_t>(sw) + static_cast<size_t>(x)) * 4u;
                previewSplitBackdrop_.bgra[off + 0] = b;
                previewSplitBackdrop_.bgra[off + 1] = gr;
                previewSplitBackdrop_.bgra[off + 2] = r;
                previewSplitBackdrop_.bgra[off + 3] = 255;
            }
        }
    }

    if (!livePreviewBmp_ || livePreviewBmp_->GetWidth() != static_cast<UINT>(sw) || livePreviewBmp_->GetHeight() != static_cast<UINT>(sh)) {
        livePreviewBmp_ = std::make_unique<Gdiplus::Bitmap>(sw, sh, PixelFormat32bppPARGB);
    }

    if (livePreviewBmp_ && livePreviewBmp_->GetLastStatus() == Gdiplus::Ok) {
        Gdiplus::Rect rc(0, 0, sw, sh);
        Gdiplus::BitmapData bd{};
        if (livePreviewBmp_->LockBits(&rc, Gdiplus::ImageLockModeWrite, PixelFormat32bppPARGB, &bd) == Gdiplus::Ok) {
            const size_t rowBytes = static_cast<size_t>(sw) * 4u;
            // 1. Copy backdrop directly into preview buffer
            for (int y = 0; y < sh; ++y) {
                std::memcpy(
                    static_cast<uint8_t*>(bd.Scan0) + static_cast<size_t>(y) * static_cast<size_t>(bd.Stride),
                    previewSplitBackdrop_.bgra.data() + static_cast<size_t>(y) * rowBytes,
                    rowBytes);
            }

            // 2. Render live cursor + trail via the EXACT SdfRasterizer (reuse persistent scratch buffer!)
            const size_t needBytes = static_cast<size_t>(sw) * static_cast<size_t>(sh) * 4u;
            if (previewOverlayBuf_.size() != needBytes) {
                previewOverlayBuf_.resize(needBytes);
            }
            std::memset(previewOverlayBuf_.data(), 0, needBytes);
            RasterTarget rt{};
            rt.bgra = previewOverlayBuf_.data();
            rt.width = sw;
            rt.height = sh;
            rt.strideBytes = sw * 4;
            rt.originX = 0.0f;
            rt.originY = 0.0f;
            rt.clearBeforeDraw = false;

            const bool isNative = (spec.cfg.cursorStyle == CursorStyle::Native);
            const bool isCustom = (spec.cfg.cursorStyle == CursorStyle::CustomSkin);
            const bool sdfCursor = !isNative && !isCustom;
            const BackdropSnapshot* invSnap = (spec.cfg.invertMode != InvertMode::Off && sdfCursor) ? &previewSplitBackdrop_ : nullptr;
            previewRast_.RenderToBuffer(rt, previewSnap_, spec.cfg, sdfCursor, nullptr, invSnap);

            if (isCustom && previewSnap_.masterOpacity > 0.01f) {
                if (const SkinFrame* fr = previewSkin_.SampleFrame(CursorShape::Arrow, static_cast<float>(previewClockSec_))) {
                    const float dpiScale = static_cast<float>(dpi_) / 96.0f;
                    const float targetPx = spec.cfg.arrowSize * dpiScale * previewSnap_.clickScale;
                    const float hx = previewSnap_.headX + spec.cfg.customSkinOffsetX * dpiScale;
                    const float hy = previewSnap_.headY + spec.cfg.customSkinOffsetY * dpiScale;
                    CustomSkinManager::CompositeFrame(rt, *fr, hx, hy, targetPx, previewSnap_.masterOpacity * (1.0f - previewSnap_.morph));
                }
            }

            // Premultiplied SrcOver composite previewOverlayBuf_ onto backdrop
            for (int y = 0; y < sh; ++y) {
                uint8_t* dstRow = static_cast<uint8_t*>(bd.Scan0) + static_cast<size_t>(y) * static_cast<size_t>(bd.Stride);
                const uint8_t* srcRow = previewOverlayBuf_.data() + static_cast<size_t>(y) * rowBytes;
                for (int x = 0; x < sw; ++x) {
                    const size_t o = static_cast<size_t>(x) * 4u;
                    const uint32_t sa = srcRow[o + 3];
                    if (sa == 0) continue;
                    const uint32_t invA = 255u - sa;
                    dstRow[o + 0] = static_cast<uint8_t>(std::min<uint32_t>(255u, srcRow[o + 0] + (dstRow[o + 0] * invA + 127u) / 255u));
                    dstRow[o + 1] = static_cast<uint8_t>(std::min<uint32_t>(255u, srcRow[o + 1] + (dstRow[o + 1] * invA + 127u) / 255u));
                    dstRow[o + 2] = static_cast<uint8_t>(std::min<uint32_t>(255u, srcRow[o + 2] + (dstRow[o + 2] * invA + 127u) / 255u));
                    dstRow[o + 3] = 255u;
                }
            }

            // Analytical subpixel anti-aliased rounded-rectangle SDF alpha mask directly in PARGB pixels!
            // Avoids GDI+'s 1-bit non-antialiased Graphics::SetClip(GraphicsPath*) corner stair-stepping
            // and bicubic edge fringe on Light Mode backgrounds.
            const float halfW = static_cast<float>(sw) * 0.5f;
            const float halfH = static_cast<float>(sh) * 0.5f;
            const float radius = std::min(Sf(12.0f), std::min(halfW, halfH) - 1.0f);
            const float boxHalfW = halfW - 0.5f - radius;
            const float boxHalfH = halfH - 0.5f - radius;
            const int cornerMargin = static_cast<int>(std::ceil(radius)) + 3;
            for (int y = 0; y < sh; ++y) {
                const bool nearY = (y < cornerMargin || y >= sh - cornerMargin);
                uint8_t* dstRow = static_cast<uint8_t*>(bd.Scan0) + static_cast<size_t>(y) * static_cast<size_t>(bd.Stride);
                const float py = std::abs((static_cast<float>(y) + 0.5f) - halfH);
                for (int x = 0; x < sw; ++x) {
                    if (!nearY && x >= 2 && x < sw - 2) {
                        x = sw - 3;
                        continue;
                    }
                    const float px = std::abs((static_cast<float>(x) + 0.5f) - halfW);
                    const float qx = px - boxHalfW;
                    const float qy = py - boxHalfH;
                    const float ox = std::max(qx, 0.0f);
                    const float oy = std::max(qy, 0.0f);
                    const float sd = std::sqrt(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.0f) - radius;
                    if (sd <= -0.75f) continue;
                    const size_t o = static_cast<size_t>(x) * 4u;
                    if (sd >= 0.75f) {
                        dstRow[o + 0] = 0u;
                        dstRow[o + 1] = 0u;
                        dstRow[o + 2] = 0u;
                        dstRow[o + 3] = 0u;
                    } else {
                        const float t = std::clamp((sd + 0.75f) / 1.5f, 0.0f, 1.0f);
                        const float cov = 1.0f - (t * t * (3.0f - 2.0f * t));
                        const uint32_t a = static_cast<uint32_t>(std::lround(cov * 255.0f));
                        dstRow[o + 0] = static_cast<uint8_t>((dstRow[o + 0] * a + 127u) / 255u);
                        dstRow[o + 1] = static_cast<uint8_t>((dstRow[o + 1] * a + 127u) / 255u);
                        dstRow[o + 2] = static_cast<uint8_t>((dstRow[o + 2] * a + 127u) / 255u);
                        dstRow[o + 3] = static_cast<uint8_t>(a);
                    }
                }
            }
            livePreviewBmp_->UnlockBits(&bd);
        }
    }

    const float sx = static_cast<float>(stageRect.left);
    const float sy = static_cast<float>(stageRect.top);
    const float fw = static_cast<float>(sw);
    const float fh = static_cast<float>(sh);
    const Palette pal = MakePalette(darkMode_);

    // 1:1 native pixel blit with ZERO bicubic edge bleeding and ZERO jagged SetClip!
    if (livePreviewBmp_) {
        const auto prevInterp = g.GetInterpolationMode();
        const auto prevOffset = g.GetPixelOffsetMode();
        g.SetInterpolationMode(Gdiplus::InterpolationModeNearestNeighbor);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeNone);
        g.DrawImage(livePreviewBmp_.get(), static_cast<INT>(stageRect.left), static_cast<INT>(stageRect.top));
        g.SetInterpolationMode(prevInterp);
        g.SetPixelOffsetMode(prevOffset);
    }
    if (spec.cfg.cursorStyle == CursorStyle::Native && previewSnap_.masterOpacity > 0.02f) {
        const float sz = std::clamp(Sf(spec.cfg.arrowSize * 1.15f), Sf(18.0f), Sf(44.0f));
        DrawNativeCursorGlyph(g, sx + previewSnap_.headX + sz * 0.18f, sy + previewSnap_.headY + sz * 0.36f, sz);
    }
    if (spec.pattern == DemoPattern::SkinHotspot) {
        // Subtle target crosshair showing exact click hotspot while adjusting CustomSkin offset X/Y
        const float hx = sx + previewSnap_.headX;
        const float hy = sy + previewSnap_.headY;
        const float arm = Sf(9.0f);
        Gdiplus::Pen crossP(Gdiplus::Color(190, 56, 189, 248), Sf(1.2f));
        g.DrawLine(&crossP, hx - arm, hy, hx + arm, hy);
        g.DrawLine(&crossP, hx, hy - arm, hx, hy + arm);
    }

    // Crisp anti-aliased stage border aligned exactly with the SDF rounded mask
    Gdiplus::Pen borderPen(spec.key != 0 ? pal.accentBorder : pal.cardBorder, spec.key != 0 ? Sf(1.2f) : 1.0f);
    DrawRoundRect(g, borderPen, sx + 0.5f, sy + 0.5f, fw - 1.0f, fh - 1.0f, Sf(12.0f));

    // Compact top-left live status pill inside stage (shows hovered option name or "Live preview")
    if (drawBadge) {
        drawBadge(spec.badge.c_str(), sx + Sf(10.0f), sy + Sf(8.0f), Sf(170.0f), Sf(20.0f), spec.key != 0);
    }
}

void SettingsUI::ReleasePreviewResources() {
    livePreviewBmp_.reset();
    previewOverlayBuf_.clear();
    previewOverlayBuf_.shrink_to_fit();
    for (auto& b : cursorPreviews_) b.reset();
    for (auto& b : trailPreviews_) b.reset();
    previewSplitBackdrop_.bgra.clear();
    previewSplitBackdrop_.bgra.shrink_to_fit();
    previewSplitBackdrop_.width = 0;
    previewSplitBackdrop_.height = 0;
    previewBackdropW_ = 0;
    previewBackdropH_ = 0;
    previewCacheKey_.clear();
    previewLastDemoKey_ = -1;
}

void SettingsUI::EnsurePreviewBitmaps() {
    const float dpiScale = static_cast<float>(dpi_) / 96.0f;
    char keyBuf[640]{};
    std::snprintf(
        keyBuf, sizeof(keyBuf),
        "%d|%s|%s|%s|%s|%s|%.2f|%.2f|%.2f|%d|%u",
        static_cast<int>(currentCfg_.preset),
        currentCfg_.customColorHex.c_str(),
        currentCfg_.customAccentHex.c_str(),
        currentCfg_.customGlowColor2Hex.c_str(),
        currentCfg_.customTrailHex.c_str(),
        currentCfg_.customSkinPath.c_str(),
        currentCfg_.arrowOpacity,
        currentCfg_.glowStrength,
        currentCfg_.glowWidth,
        currentCfg_.rainbowCursor ? 1 : 0,
        dpi_);
    if (previewCacheKey_ == keyBuf && cursorPreviews_[0] && trailPreviews_[0]) {
        return;
    }
    previewCacheKey_ = keyBuf;

    const int curTileW = std::max(36, S(56));
    const int curTileH = std::max(32, S(52));
    const int trailTileW = std::max(48, S(91));
    const int trailTileH = std::max(32, S(52));

    // Render all 6 SDF CursorStyle tiles using the EXACT live SdfRasterizer (100% pixel-faithful!)
    for (int i = 0; i < 6; ++i) {
        AppConfig sampleCfg = currentCfg_;
        sampleCfg.cursorStyle = static_cast<CursorStyle>(i);
        sampleCfg.trailStyle = TrailStyle::Comet;
        sampleCfg.arrowSize = 24.0f;
        sampleCfg.glowStrength = std::max(sampleCfg.glowStrength, 0.24f);
        sampleCfg.speedColors = false;
        sampleCfg.slashEffect = false;
        sampleCfg.sparkParticles = false;
        sampleCfg.breathingEffect = false;

        MotionSnapshot snap{};
        snap.dpiScale = dpiScale;
        const float cursorPx = sampleCfg.arrowSize * dpiScale;
        const bool centered = (i == static_cast<int>(CursorStyle::Osu) || i == static_cast<int>(CursorStyle::Dot));
        if (centered) {
            snap.headX = curTileW * 0.50f;
            snap.headY = curTileH * 0.50f;
        } else {
            snap.headX = curTileW * 0.50f - cursorPx * 0.23f;
            snap.headY = curTileH * 0.50f - cursorPx * 0.44f;
        }
        snap.morph = 0.0f;
        snap.arrowAngle = kRestAngleRad;
        snap.clickScale = 1.0f;
        snap.prevShape = 0;
        snap.currShape = 0;
        snap.shapeBlend = 1.0f;
        snap.masterOpacity = 1.0f;
        snap.timeSec = 0.5f;

        cursorPreviews_[static_cast<size_t>(i)] = RenderSdfBitmap(previewRast_, curTileW, curTileH, snap, sampleCfg, true);
    }

    // Render CustomSkin tile preview if a valid skin file is configured
    customSkinPreview_.reset();
    if (!currentCfg_.customSkinPath.empty()) {
        std::wstring wSkin = Utf8ToWide(currentCfg_.customSkinPath);
        if (!wSkin.empty() && previewSkin_.LoadFromPath(wSkin)) {
            if (const SkinFrame* fr = previewSkin_.SampleFrame(CursorShape::Arrow, 0.0f)) {
                auto bmp = std::make_unique<Gdiplus::Bitmap>(curTileW, curTileH, PixelFormat32bppPARGB);
                if (bmp && bmp->GetLastStatus() == Gdiplus::Ok) {
                    Gdiplus::Rect rc(0, 0, curTileW, curTileH);
                    Gdiplus::BitmapData bd{};
                    if (bmp->LockBits(&rc, Gdiplus::ImageLockModeWrite, PixelFormat32bppPARGB, &bd) == Gdiplus::Ok) {
                        std::memset(bd.Scan0, 0, static_cast<size_t>(bd.Stride) * static_cast<size_t>(curTileH));
                        RasterTarget rt{};
                        rt.bgra = static_cast<uint8_t*>(bd.Scan0);
                        rt.width = curTileW;
                        rt.height = curTileH;
                        rt.strideBytes = bd.Stride;
                        const float targetSz = std::min(curTileW, curTileH) * 0.68f;
                        const float scale = targetSz / static_cast<float>(std::max(fr->width, fr->height));
                        const float hx = (curTileW - fr->width * scale) * 0.5f + fr->hotX * scale;
                        const float hy = (curTileH - fr->height * scale) * 0.5f + fr->hotY * scale;
                        CustomSkinManager::CompositeFrame(rt, *fr, hx, hy, targetSz, 1.0f);
                        bmp->UnlockBits(&bd);
                        customSkinPreview_ = std::move(bmp);
                    }
                }
            }
        }
    }

    // Render all 5 TrailStyle tiles using the EXACT live SdfRasterizer along an S-curve spline!
    for (int i = 0; i < 5; ++i) {
        AppConfig sampleCfg = currentCfg_;
        sampleCfg.trailStyle = static_cast<TrailStyle>(i);
        sampleCfg.trailWidth = (sampleCfg.trailStyle == TrailStyle::Minimal) ? 7.5f : 11.5f;
        sampleCfg.trailOpacity = std::max(0.72f, sampleCfg.trailOpacity);
        sampleCfg.glowStrength = std::max(sampleCfg.glowStrength, 0.34f);
        sampleCfg.speedColors = (sampleCfg.trailStyle == TrailStyle::Comet || sampleCfg.trailStyle == TrailStyle::Neon);
        sampleCfg.slashEffect = false;
        sampleCfg.sparkParticles = false;
        sampleCfg.breathingEffect = false;

        MotionSnapshot snap{};
        snap.dpiScale = dpiScale;
        snap.morph = 1.0f;
        snap.speedDip = 1250.0f;
        snap.arrowAngle = -0.35f;
        snap.clickScale = 1.0f;
        snap.masterOpacity = 1.0f;
        snap.timeSec = 1.15f;

        const int count = (sampleCfg.trailStyle == TrailStyle::Beads) ? 14 : 26;
        const float x0 = trailTileW * 0.16f;
        const float y0 = trailTileH * 0.72f;
        const float x1 = trailTileW * 0.84f;
        const float y1 = trailTileH * 0.28f;
        const float headR = (sampleCfg.trailWidth * 0.46f) * dpiScale;
        snap.trail.reserve(static_cast<size_t>(count));
        for (int k = 0; k < count; ++k) {
            // Index 0 = head (upper-right), index count-1 = tail (lower-left)
            const float u = 1.0f - static_cast<float>(k) / static_cast<float>(count - 1);
            const float px = x0 + (x1 - x0) * u;
            const float py = y0 + (y1 - y0) * u + std::sin(u * 3.14159265f * 1.35f) * (trailTileH * 0.14f);
            const float taper = std::pow(u, 0.88f);
            const float rad = std::max(0.8f * dpiScale, headR * (0.20f + 0.80f * taper));
            const float alp = std::clamp(0.14f + 0.86f * std::pow(u, 0.75f), 0.0f, 1.0f);
            snap.trail.push_back({ px, py, rad, alp });
        }
        snap.headX = snap.trail.front().x;
        snap.headY = snap.trail.front().y;

        trailPreviews_[static_cast<size_t>(i)] = RenderSdfBitmap(previewRast_, trailTileW, trailTileH, snap, sampleCfg, false);
    }
}

void SettingsUI::ClampScrollOffset() {
    if (contentMaxScrollY_ <= 0) {
        contentScrollY_ = 0;
    } else {
        contentScrollY_ = std::clamp(contentScrollY_, 0, contentMaxScrollY_);
    }
}

void SettingsUI::RecomputeHoverFromCursor() {
    if (!hwnd_ || !IsWindow(hwnd_) || !IsWindowVisible(hwnd_)) {
        hoverIndex_ = -1;
        return;
    }
    POINT pt{};
    if (GetCursorPos(&pt) && ScreenToClient(hwnd_, &pt)) {
        RECT rc{};
        GetClientRect(hwnd_, &rc);
        if (PtInRect(&rc, pt)) {
            hoverIndex_ = HitTestAt(pt.x, pt.y);
            return;
        }
    }
    hoverIndex_ = -1;
}

void SettingsUI::RebuildLayout() {
    hitItems_.clear();
    int contentBottomDip = 636;
    if (activeTab_ == 0) {
        contentBottomDip = 636;
    } else if (activeTab_ == 1) {
        contentBottomDip = advancedMotionOpen_ ? 636 : 494;
    } else {
        const bool showHwScale = currentCfg_.hardwareCursorMode || currentCfg_.autoHardwareCursorInRemote;
        const int card3Y = showHwScale ? 304 : 278;
        const int card3H = currentCfg_.capsLockIndicator ? 182 : 154;
        const int card4Y = card3Y + card3H + 8;
        contentBottomDip = card4Y + 98 + 10;
    }
    const int viewportPx = S(clientHDip_);
    contentMaxScrollY_ = std::max(0, S(contentBottomDip) - viewportPx);
    ClampScrollOffset();

    auto addRail = [&](HitKind k, int id, int x, int y, int w, int h) {
        RECT r{ S(x), S(y), S(x + w), S(y + h) };
        hitItems_.push_back({ k, id, r });
    };
    auto add = [&](HitKind k, int id, int x, int y, int w, int h) {
        RECT r{ S(x), S(y) - contentScrollY_, S(x + w), S(y + h) - contentScrollY_ };
        hitItems_.push_back({ k, id, r });
    };

    // --- Left Rail (always visible, fixed) ---
    addRail(HitKind::MasterToggle, 0, 12, 82, 148, 44);
    addRail(HitKind::NavTab, 0, 12, 140, 148, 40);
    addRail(HitKind::NavTab, 1, 12, 186, 148, 40);
    addRail(HitKind::NavTab, 2, 12, 232, 148, 40);

    addRail(HitKind::ActionButton, ACT_LANGUAGE,       12, 383, 148, 40);
    addRail(HitKind::ActionButton, ACT_RESET_DEFAULTS, 12, 446, 148, 34);
    addRail(HitKind::ActionButton, ACT_OPEN_CONFIG,    12, 486, 148, 34);
    addRail(HitKind::ActionButton, ACT_RESTORE_CURSOR, 12, 526, 148, 34);
    addRail(HitKind::ActionButton, ACT_CHECK_UPDATES,  12, 566, 148, 34);

    // Save-error / paused-writeback retry chip (top-right across any tab when active)
    if (configSaveFailed_ || configAutoSavePaused_) {
        add(HitKind::ActionButton, ACT_RETRY_SAVE, 636, 10, 86, 24);
    }

    // --- Right Content Pane (x = 190..722, card width = 532, inner = 504 -> x = 204..708) ---
    if (activeTab_ == 0) {
        // Header saved-profile quick actions (Save / Apply / Explicit Clear / Undo)
        if (!configSaveFailed_ && !configAutoSavePaused_) {
            if (currentCfg_.savedProfile.valid) {
                if (hasUndoCfg_) {
                    add(HitKind::ActionButton, ACT_UNDO_PROFILE,  438, 10, 62, 24);
                    add(HitKind::ActionButton, ACT_SAVE_PROFILE,  506, 10, 90, 24);
                    add(HitKind::ActionButton, ACT_LOAD_PROFILE,  602, 10, 90, 24);
                    add(HitKind::ActionButton, ACT_CLEAR_PROFILE, 698, 10, 24, 24);
                } else {
                    add(HitKind::ActionButton, ACT_SAVE_PROFILE,  474, 10, 106, 24);
                    add(HitKind::ActionButton, ACT_LOAD_PROFILE,  586, 10, 106, 24);
                    add(HitKind::ActionButton, ACT_CLEAR_PROFILE, 698, 10, 24, 24);
                }
            } else {
                if (hasUndoCfg_) {
                    add(HitKind::ActionButton, ACT_UNDO_PROFILE, 468, 10, 68, 24);
                    add(HitKind::ActionButton, ACT_SAVE_PROFILE, 542, 10, 96, 24);
                    add(HitKind::ActionButton, ACT_LOAD_PROFILE, 644, 10, 78, 24);
                } else {
                    add(HitKind::ActionButton, ACT_SAVE_PROFILE, 494, 10, 110, 24);
                    add(HitKind::ActionButton, ACT_LOAD_PROFILE, 612, 10, 110, 24);
                }
            }
        }

        // Live Animated Preview Stage occupies y = 40..148

        // Card 1: 8 Graphical Pointer Tiles (with short names!) + Color Mode / Custom Skin / Native (y = 156..402)
        for (int i = 0; i < 8; ++i) {
            add(HitKind::CursorTile, i, 203 + i * 64, 186, 58, 66);
        }

        if (currentCfg_.cursorStyle == CursorStyle::CustomSkin) {
            add(HitKind::ActionButton, ACT_PICK_SKIN, 580, 262, 128, 24);
            add(HitKind::Slider, SLD_SKIN_OFF_X, 204, 292, 504, 22);
            add(HitKind::Slider, SLD_SKIN_OFF_Y, 204, 318, 504, 22);
            add(HitKind::ColorSwatch, 1, 204,       348, 162, 42);
            add(HitKind::ColorSwatch, 2, 204 + 171, 348, 162, 42);
            add(HitKind::ColorSwatch, 3, 204 + 342, 348, 162, 42);
        } else if (currentCfg_.cursorStyle == CursorStyle::Native) {
            // Native cursor fill is owned by Windows: show only glow/trail colors + breathing
            add(HitKind::ColorSwatch, 1, 204,       304, 162, 42);
            add(HitKind::ColorSwatch, 2, 204 + 171, 304, 162, 42);
            add(HitKind::ColorSwatch, 3, 204 + 342, 304, 162, 42);
            add(HitKind::ToggleSwitch, TGL_BREATHING, 204, 354, 504, 34);
        } else {
            // 4-way mutually exclusive Color Mode segmented bar (Fixed / Color inv / B&W inv / Rainbow)
            for (int i = 0; i < 4; ++i) {
                add(HitKind::ColorModeSeg, i, 204 + i * 127, 264, 123, 28);
            }
            add(HitKind::ColorSwatch, 0, 204,       300, 120, 44);
            add(HitKind::ColorSwatch, 1, 204 + 128, 300, 120, 44);
            add(HitKind::ColorSwatch, 2, 204 + 256, 300, 120, 44);
            add(HitKind::ColorSwatch, 3, 204 + 384, 300, 120, 44);

            add(HitKind::ToggleSwitch, TGL_BREATHING, 204, 352, 504, 34);
        }

        // Card 2: Trail Style (with short names!) & High-Speed Effects with Header Master Switch (y = 410..626)
        add(HitKind::ToggleSwitch, TGL_ENABLE_TRAIL, 486, 418, 222, 26);
        for (int i = 0; i < 5; ++i) {
            add(HitKind::TrailTile, i, 205 + i * 102, 452, 94, 72);
        }
        add(HitKind::ToggleSwitch, TGL_SPEED_COLORS, 204,       534, 162, 36);
        add(HitKind::ToggleSwitch, TGL_SLASH_EFFECT, 204 + 171, 534, 162, 36);
        add(HitKind::ToggleSwitch, TGL_SPARKS,       204 + 342, 534, 162, 36);
    } else if (activeTab_ == 1) {
        // Live Animated Preview Stage occupies y = 40..144

        // Card 1: 5 Everyday Core Sliders (y = 152..304)
        constexpr int kCoreSliders[5] = {
            SLD_ARROW_SIZE, SLD_GLOW_WIDTH, SLD_TRAIL_WIDTH, SLD_TRAIL_DUR, SLD_TRAIL_OPACITY
        };
        for (int i = 0; i < 5; ++i) {
            add(HitKind::Slider, kCoreSliders[i], 204, 180 + i * 23, 504, 21);
        }

        // Card 2: Morph Animation (Header Master Switch) + 3 Everyday Interactions (y = 312..442)
        add(HitKind::ToggleSwitch, TGL_ENABLE_MORPH, 486, 318, 222, 24);
        add(HitKind::MorphTile, 0, 204,       348, 247, 40);
        add(HitKind::MorphTile, 1, 204 + 257, 348, 247, 40);

        add(HitKind::ToggleSwitch, TGL_CLICK_PULSE,  204,       396, 162, 34);
        add(HitKind::ToggleSwitch, TGL_PHYSICS_BLUR, 204 + 171, 396, 162, 34);
        add(HitKind::ToggleSwitch, TGL_SHAKE_LOCATE, 204 + 342, 396, 162, 34);

        // Card 3: Collapsible Advanced Tuning (6 sliders including Full Morph Speed)
        add(HitKind::ActionButton, ACT_TOGGLE_ADVANCED, 190, 450, 532, 34);
        if (advancedMotionOpen_) {
            constexpr int kAdvSliders[6] = {
                SLD_MORPH_SPEED, SLD_MORPH_FULL, SLD_MORPH_IN, SLD_MORPH_OUT, SLD_TRAIL_NODES, SLD_AUTO_HIDE
            };
            for (int i = 0; i < 6; ++i) {
                add(HitKind::Slider, kAdvSliders[i], 204, 488 + i * 22, 504, 20);
            }
        }
    } else {
        // Card 1: 3 Render Engine Cards (y = 40..154)
        add(HitKind::EngineCard, 0, 204,       72, 162, 74);
        add(HitKind::EngineCard, 1, 204 + 171, 72, 162, 74);
        add(HitKind::EngineCard, 2, 204 + 342, 72, 162, 74);

        // Card 2: Hardware Pointer Toggles + Live Status + Contextual Remote Scale Slider (y = 162..270/296)
        const bool showHwScale = currentCfg_.hardwareCursorMode || currentCfg_.autoHardwareCursorInRemote;
        add(HitKind::ToggleSwitch, TGL_HW_CURSOR,   204, 208, 504, 25);
        add(HitKind::ToggleSwitch, TGL_AUTO_REMOTE, 204, 237, 504, 25);
        if (showHwScale) {
            add(HitKind::Slider, SLD_REMOTE_SCALE, 204, 266, 504, 22);
        }

        // Card 3: System & Behavior Toggles (6 toggles incl. CapsLock OSD) + Optional CapsPos + Hotkey Pills
        const int card3Y = showHwScale ? 304 : 278;
        add(HitKind::ToggleSwitch, TGL_FULLSCREEN,   204,       card3Y + 30, 247, 25);
        add(HitKind::ToggleSwitch, TGL_EXCLUDE_CAP,  204 + 257, card3Y + 30, 247, 25);
        add(HitKind::ToggleSwitch, TGL_HOTKEYS,      204,       card3Y + 58, 247, 25);
        add(HitKind::ToggleSwitch, TGL_AUTOSTART,    204 + 257, card3Y + 58, 247, 25);
        add(HitKind::ToggleSwitch, TGL_HIDE_TRAY,    204,       card3Y + 86, 247, 25);
        add(HitKind::ToggleSwitch, TGL_CAPSLOCK_OSD, 204 + 257, card3Y + 86, 247, 25);

        int hotkeyY = card3Y + 116;
        if (currentCfg_.capsLockIndicator) {
            for (int i = 0; i < 3; ++i) {
                add(HitKind::CapsPosSeg, i, 204 + i * 171, card3Y + 115, 162, 24);
            }
            hotkeyY = card3Y + 144;
        }
        add(HitKind::HotkeyPill, 0, 204,       hotkeyY, 247, 30);
        add(HitKind::HotkeyPill, 1, 204 + 257, hotkeyY, 247, 30);

        // Card 4: UIAccess Action Button
        const int card3H = currentCfg_.capsLockIndicator ? 182 : 154;
        const int card4Y = card3Y + card3H + 8;
        add(HitKind::ActionButton, ACT_UIACCESS, 590, card4Y + 30, 118, 38);
    }

    // Validate keyboard focus still exists after layout change
    if (focusKind_ != HitKind::None) {
        bool exists = false;
        for (const auto& it : hitItems_) {
            if (it.kind == focusKind_ && it.id == focusId_) { exists = true; break; }
        }
        if (!exists) {
            focusKind_ = HitKind::None;
            focusId_ = -1;
        }
    }
    RecomputeHoverFromCursor();
}

void SettingsUI::Paint(HDC hdc, const RECT* dirtyRect) {
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    const int W = rc.right - rc.left;
    const int H = rc.bottom - rc.top;
    if (W <= 0 || H <= 0) return;

    // Fast 60 FPS preview-only partial repaint path: blits ONLY the preview box when timer ticks!
    if (dirtyRect && !languagePopupOpen_ && (activeTab_ == 0 || activeTab_ == 1)) {
        const RECT pr = LivePreviewStageRect();
        if (pr.right > pr.left && pr.bottom > pr.top &&
            dirtyRect->left >= pr.left && dirtyRect->top >= pr.top &&
            dirtyRect->right <= pr.right && dirtyRect->bottom <= pr.bottom) {
            const int pw = pr.right - pr.left;
            const int ph = pr.bottom - pr.top;
            HDC memDC = CreateCompatibleDC(hdc);
            HBITMAP memBmp = CreateCompatibleBitmap(hdc, pw, ph);
            HGDIOBJ oldBmp = SelectObject(memDC, memBmp);
            {
                Gdiplus::Graphics g(memDC);
                g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
                g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
                g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);
                const Palette pal = MakePalette(darkMode_);
                // Use g.Clear (not FillRectangle with AntiAlias) so row y=0 and col x=0 never
                // half-blend against uninitialized black bitmap memory (eliminates top/left 1px hairline!).
                g.Clear(pal.canvasBg);
                Gdiplus::FontFamily ff(L"Microsoft YaHei UI");
                Gdiplus::Font fMicro(&ff, Sf(10.0f), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
                Gdiplus::StringFormat sfLeft;
                sfLeft.SetAlignment(Gdiplus::StringAlignmentNear);
                sfLeft.SetLineAlignment(Gdiplus::StringAlignmentCenter);
                sfLeft.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
                auto drawBadge = [&](const wchar_t* text, float x, float y, float w, float h, bool active) {
                    if (!text || !*text) return;
                    Gdiplus::RectF measured{};
                    g.MeasureString(text, -1, &fMicro, Gdiplus::RectF(0, 0, w, h), &sfLeft, &measured);
                    const float pillW = std::clamp(measured.Width + Sf(14.0f), Sf(44.0f), w);
                    Gdiplus::SolidBrush pBg(active ? Gdiplus::Color(215, 16, 26, 40) : Gdiplus::Color(185, 16, 22, 34));
                    Gdiplus::Pen pBd(active ? pal.accentBorder : Gdiplus::Color(130, 80, 96, 124), 1.0f);
                    FillRoundRect(g, pBg, x, y, pillW, h, h * 0.5f);
                    DrawRoundRect(g, pBd, x + 0.5f, y + 0.5f, pillW - 1.0f, h - 1.0f, h * 0.5f);
                    Gdiplus::SolidBrush tBr(active ? pal.accent : Gdiplus::Color(230, 220, 228, 240));
                    g.DrawString(text, -1, &fMicro, Gdiplus::RectF(x + Sf(7.0f), y, pillW - Sf(10.0f), h), &sfLeft, &tBr);
                };
                RECT localRect{ 0, 0, pw, ph };
                DrawLivePreviewStage(g, localRect, {}, drawBadge);
            }
            BitBlt(hdc, pr.left, pr.top, pw, ph, memDC, 0, 0, SRCCOPY);
            SelectObject(memDC, oldBmp);
            DeleteObject(memBmp);
            DeleteDC(memDC);
            return;
        }
    }

    PaintCanvas(hdc, W, H);
}

void SettingsUI::PaintCanvas(HDC hdc, int W, int H, const TextAudit& audit) {
    if (W <= 0 || H <= 0) return;

    HDC memDC = CreateCompatibleDC(hdc);
    HBITMAP memBmp = CreateCompatibleBitmap(hdc, W, H);
    HGDIOBJ oldBmp = SelectObject(memDC, memBmp);

    {
        Gdiplus::Graphics g(memDC);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

        const Palette pal = MakePalette(darkMode_);
        const ThemeColors liveTheme = currentCfg_.ResolveTheme();
        const int engineMode = (!currentCfg_.gpuAcceleration) ? 0 : (currentCfg_.cpuRendering ? 1 : 2);

        Gdiplus::FontFamily ff(L"Microsoft YaHei UI");
        Gdiplus::Font fBrand(&ff, Sf(13.0f), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::Font fPageTitle(&ff, Sf(15.0f), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::Font fCardTitle(&ff, Sf(12.5f), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::Font fBody(&ff, Sf(12.0f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font fBodyBold(&ff, Sf(12.0f), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::Font fSmall(&ff, Sf(10.8f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font fMicro(&ff, Sf(10.0f), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::FontFamily ffMono(L"Consolas");
        Gdiplus::Font fMono(&ffMono, Sf(11.2f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);

        Gdiplus::SolidBrush brPrimary(pal.textPrimary);
        Gdiplus::SolidBrush brSecondary(pal.textSecondary);
        Gdiplus::SolidBrush brMuted(pal.textMuted);
        Gdiplus::SolidBrush brAccent(pal.accent);

        Gdiplus::StringFormat sfLeft;
        sfLeft.SetAlignment(Gdiplus::StringAlignmentNear);
        sfLeft.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        sfLeft.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
        sfLeft.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

        Gdiplus::StringFormat sfCenter;
        sfCenter.SetAlignment(Gdiplus::StringAlignmentCenter);
        sfCenter.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        sfCenter.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

        Gdiplus::StringFormat sfRight;
        sfRight.SetAlignment(Gdiplus::StringAlignmentFar);
        sfRight.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        sfRight.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

        auto drawText = [&](const wchar_t* text, INT len, const Gdiplus::Font* font,
                            const Gdiplus::RectF& rect, const Gdiplus::StringFormat* format,
                            const Gdiplus::Brush* brush) {
            if (!text || !*text || rect.Width <= 0 || rect.Height <= 0) return;
            Gdiplus::StringFormat fmt(format);
            fmt.SetTrimming(Gdiplus::StringTrimmingNone);
            const INT count = len < 0 ? static_cast<INT>(wcslen(text)) : len;
            Gdiplus::FontFamily family;
            font->GetFamily(&family);
            const float size = font->GetSize();
            const auto flags = format->GetFormatFlags();
            for (float pt = size; pt >= std::min(size, Sf(9.0f)) - 0.1f; pt -= 0.5f) {
                Gdiplus::Font candidate(&family, pt, font->GetStyle(), font->GetUnit());
                for (int wrap = 0; wrap <= 1; ++wrap) {
                    fmt.SetFormatFlags(wrap ? ((flags & ~Gdiplus::StringFormatFlagsNoWrap) | Gdiplus::StringFormatFlagsLineLimit) : (flags | Gdiplus::StringFormatFlagsNoWrap));
                    Gdiplus::RectF measured;
                    INT fitted = 0, lines = 0;
                    // Measure against an unconstrained height (and width for a single line).
                    // Measuring inside the destination rect itself can report clipped bounds.
                    Gdiplus::RectF probe(0.0f, 0.0f, wrap ? rect.Width : 16384.0f, 16384.0f);
                    g.MeasureString(text, count, &candidate, probe, &fmt, &measured, &fitted, &lines);
                    if (fitted >= count && measured.Width <= rect.Width - 1.0f && measured.Height <= rect.Height + 0.5f) {
                        if (audit) {
                            Gdiplus::RectF bounds{};
                            INT actualFit = 0, actualLines = 0;
                            auto status = g.MeasureString(text, count, &candidate, rect, &fmt,
                                                          &bounds, &actualFit, &actualLines);
                            audit(std::wstring_view(text, count),
                                  {bounds.X, bounds.Y, bounds.Width, bounds.Height},
                                  status == Gdiplus::Ok && actualFit >= count &&
                                  bounds.Width > 0 && bounds.Height > 0);
                        }
                        g.DrawString(text, count, &candidate, rect, &fmt, brush);
                        return;
                    }
                }
            }
            if (audit) audit(std::wstring_view(text, count), {rect.X, rect.Y, rect.Width, rect.Height}, false);
            // Keep a readable minimum size and wrap long community translations; the control has a full tooltip.
            Gdiplus::Font minimum(&family, std::min(size, Sf(9.0f)), font->GetStyle(), font->GetUnit());
            fmt.SetFormatFlags(flags & ~Gdiplus::StringFormatFlagsNoWrap);
            g.DrawString(text, count, &minimum, rect, &fmt, brush);
        };

        // 1. Background split: Left Navigation Rail + Right Canvas
        Gdiplus::SolidBrush canvasBr(pal.canvasBg);
        g.FillRectangle(&canvasBr, 0, 0, W, H);
        Gdiplus::SolidBrush railBr(pal.railBg);
        g.FillRectangle(&railBr, 0, 0, S(kRailWDip) - 1, H);
        Gdiplus::Pen divPen(pal.railDivider, 1.0f);
        g.DrawLine(&divPen, static_cast<float>(S(kRailWDip)), 0.0f, static_cast<float>(S(kRailWDip)), static_cast<float>(H));

        // 2. Left Rail Branding
        {
            // Glowing mini Skydive emblem
            float bx = Sf(16.0f), by = Sf(20.0f), bsz = Sf(32.0f);
            Gdiplus::SolidBrush embBg(Gdiplus::Color(255, 16, 24, 39));
            FillRoundRect(g, embBg, bx, by, bsz, bsz, Sf(9.0f));
            Gdiplus::Pen embRim(Gdiplus::Color(160, 56, 189, 248), Sf(1.1f));
            DrawRoundRect(g, embRim, bx + 0.5f, by + 0.5f, bsz - 1.0f, bsz - 1.0f, Sf(9.0f));
            if (cursorPreviews_[0]) {
                g.DrawImage(cursorPreviews_[0].get(),
                    Gdiplus::RectF(bx + Sf(1.0f), by + Sf(1.0f), bsz - Sf(2.0f), bsz - Sf(2.0f)));
            }

            drawText(L"FluidCursor", -1, &fBrand,
                Gdiplus::RectF(Sf(56.0f), Sf(18.0f), Sf(106.0f), Sf(20.0f)), &sfLeft, &brPrimary);

            // Version pill
            Gdiplus::SolidBrush vBg(pal.accentSoft);
            FillRoundRect(g, vBg, Sf(56.0f), Sf(39.0f), Sf(46.0f), Sf(16.0f), Sf(8.0f));
            std::wstring vTxt = std::wstring(L"v") + kAppVersionW;
            drawText(vTxt.c_str(), -1, &fMicro,
                Gdiplus::RectF(Sf(56.0f), Sf(39.0f), Sf(46.0f), Sf(16.0f)), &sfCenter, &brAccent);
        }

        // 3. Left Rail Status Summary Pill (shows active Pointer + Engine live on every tab)
        {
            float sx = Sf(12.0f), sy = Sf(296.0f), sw = Sf(148.0f), sh = Sf(78.0f);
            Gdiplus::SolidBrush cardBr(pal.cardBg);
            Gdiplus::Pen cardPen(pal.cardBorder, 1.0f);
            FillRoundRect(g, cardBr, sx, sy, sw, sh, Sf(10.0f));
            DrawRoundRect(g, cardPen, sx + 0.5f, sy + 0.5f, sw - 1.0f, sh - 1.0f, Sf(10.0f));

            drawText(fc::i18n::Tr(L"Pointer style"), -1, &fSmall,
                Gdiplus::RectF(sx + Sf(12.0f), sy + Sf(8.0f), sw - Sf(24.0f), Sf(16.0f)), &sfLeft, &brMuted);
            drawText(CursorStyleDisplayName(currentCfg_.cursorStyle), -1, &fBodyBold,
                Gdiplus::RectF(sx + Sf(12.0f), sy + Sf(25.0f), sw - Sf(24.0f), Sf(18.0f)), &sfLeft, &brPrimary);

            const wchar_t* engLabel = (engineMode == 0) ? fc::i18n::Tr(L"CPU only | no VRAM")
                                    : (engineMode == 1) ? fc::i18n::Tr(L"CPU+GPU")
                                                        : fc::i18n::Tr(L"GPU first");
            Gdiplus::SolidBrush eBg(pal.accentSoft);
            FillRoundRect(g, eBg, sx + Sf(10.0f), sy + Sf(49.0f), sw - Sf(20.0f), Sf(20.0f), Sf(6.0f));
            drawText(engLabel, -1, &fMicro,
                Gdiplus::RectF(sx + Sf(10.0f), sy + Sf(49.0f), sw - Sf(20.0f), Sf(20.0f)), &sfCenter, &brAccent);
        }

        // Subtle divider above rail utilities
        g.DrawLine(&divPen, Sf(16.0f), Sf(434.0f), Sf(156.0f), Sf(434.0f));

        // 4. Right Content Area: Clip to right viewport & apply vertical scroll offset
        const float syOff = -static_cast<float>(contentScrollY_);
        Gdiplus::GraphicsState rightClipState = g.Save();
        g.SetClip(Gdiplus::Rect(S(kRailWDip), 0, std::max(0, W - S(kRailWDip)), H));

        auto drawCardShell = [&](int x, int y, int w, int h, const wchar_t* title, const wchar_t* rightHint = nullptr) {
            const float fy = Sf(static_cast<float>(y)) + syOff;
            const float fh = Sf(static_cast<float>(h));
            if (fy + fh < 0.0f || fy > static_cast<float>(H)) return;
            Gdiplus::SolidBrush cBr(pal.cardBg);
            Gdiplus::Pen cPen(pal.cardBorder, 1.0f);
            FillRoundRect(g, cBr, Sf(static_cast<float>(x)), fy,
                          Sf(static_cast<float>(w)), fh, Sf(12.0f));
            DrawRoundRect(g, cPen, Sf(static_cast<float>(x)) + 0.5f, fy + 0.5f,
                          Sf(static_cast<float>(w)) - 1.0f, fh - 1.0f, Sf(12.0f));
            if (title && *title) {
                drawText(title, -1, &fCardTitle,
                    Gdiplus::RectF(Sf(static_cast<float>(x + 14)), fy + Sf(8.0f),
                                   Sf(220.0f), Sf(19.0f)), &sfLeft, &brPrimary);
            }
            if (rightHint && *rightHint) {
                drawText(rightHint, -1, &fSmall,
                    Gdiplus::RectF(Sf(static_cast<float>(x + 200)), fy + Sf(9.0f),
                                   Sf(static_cast<float>(w - 214)), Sf(18.0f)), &sfRight, &brMuted);
            }
        };

        auto drawPreviewBadge = [&](const wchar_t* text, float x, float y, float w, float h, bool active) {
            if (!text || !*text) return;
            Gdiplus::RectF measured{};
            g.MeasureString(text, -1, &fMicro, Gdiplus::RectF(0, 0, w, h), &sfLeft, &measured);
            const float pillW = std::clamp(measured.Width + Sf(14.0f), Sf(44.0f), w);
            Gdiplus::SolidBrush pBg(active ? Gdiplus::Color(215, 16, 26, 40) : Gdiplus::Color(185, 16, 22, 34));
            Gdiplus::Pen pBd(active ? pal.accentBorder : Gdiplus::Color(130, 80, 96, 124), 1.0f);
            FillRoundRect(g, pBg, x, y, pillW, h, h * 0.5f);
            DrawRoundRect(g, pBd, x + 0.5f, y + 0.5f, pillW - 1.0f, h - 1.0f, h * 0.5f);
            Gdiplus::SolidBrush tBr(active ? pal.accent : Gdiplus::Color(230, 220, 228, 240));
            drawText(text, -1, &fMicro, Gdiplus::RectF(x + Sf(7.0f), y, pillW - Sf(10.0f), h), &sfLeft, &tBr);
        };

        const bool showSaveBanner = (configSaveFailed_ || configAutoSavePaused_);
        if (showSaveBanner) {
            const float bx = Sf(190.0f), by = Sf(10.0f) + syOff, bw = Sf(438.0f), bh = Sf(24.0f);
            Gdiplus::SolidBrush bBg(Gdiplus::Color(38, 245, 158, 11));
            Gdiplus::Pen bBd(Gdiplus::Color(150, 245, 158, 11), 1.0f);
            FillRoundRect(g, bBg, bx, by, bw, bh, Sf(7.0f));
            DrawRoundRect(g, bBd, bx + 0.5f, by + 0.5f, bw - 1.0f, bh - 1.0f, Sf(7.0f));
            Gdiplus::SolidBrush warnBr(Gdiplus::Color(255, 245, 158, 11));
            const wchar_t* warnMsg = configAutoSavePaused_
                ? fc::i18n::Tr(L"config.json invalid · Auto-save paused")
                : fc::i18n::Tr(L"Applied locally · Failed to save");
            drawText(warnMsg, -1, &fSmall,
                Gdiplus::RectF(bx + Sf(10.0f), by, bw - Sf(20.0f), bh), &sfLeft, &warnBr);
        }

        if (activeTab_ == 0) {
            if (!showSaveBanner) {
                drawText(fc::i18n::Tr(L"Pointer & trail"), -1, &fPageTitle,
                    Gdiplus::RectF(Sf(190.0f), Sf(10.0f) + syOff, Sf(240.0f), Sf(24.0f)), &sfLeft, &brPrimary);
            }

            // Live Animated Preview Stage (y = 40..148)
            const RECT stageRc = LivePreviewStageRect();
            if (stageRc.bottom > 0 && stageRc.top < H) {
                DrawLivePreviewStage(g, stageRc, audit, drawPreviewBadge);
            }

            // Card 1: Pointer style + Color Mode / CustomSkin / Native (y = 156..402)
            {
                const float c1Y = Sf(156.0f) + syOff;
                Gdiplus::SolidBrush cBr(pal.cardBg);
                Gdiplus::Pen cPen(pal.cardBorder, 1.0f);
                FillRoundRect(g, cBr, Sf(190.0f), c1Y, Sf(532.0f), Sf(246.0f), Sf(12.0f));
                DrawRoundRect(g, cPen, Sf(190.0f) + 0.5f, c1Y + 0.5f, Sf(532.0f) - 1.0f, Sf(246.0f) - 1.0f, Sf(12.0f));
                drawText(fc::i18n::Tr(L"Pointer style"), -1, &fCardTitle,
                    Gdiplus::RectF(Sf(204.0f), c1Y + Sf(8.0f), Sf(200.0f), Sf(19.0f)), &sfLeft, &brPrimary);
                std::wstring activePresetTxt = currentCfg_.FormatActivePresetLabel();
                drawText(activePresetTxt.c_str(), -1, &fSmall,
                    Gdiplus::RectF(Sf(410.0f), c1Y + Sf(8.0f), Sf(298.0f), Sf(19.0f)), &sfRight, &brAccent);

                if (currentCfg_.cursorStyle == CursorStyle::CustomSkin) {
                    Gdiplus::SolidBrush pillBr(pal.tileBg);
                    Gdiplus::Pen pillPen(pal.cardBorder, 1.0f);
                    FillRoundRect(g, pillBr, Sf(204.0f), Sf(262.0f) + syOff, Sf(368.0f), Sf(24.0f), Sf(7.0f));
                    DrawRoundRect(g, pillPen, Sf(204.0f) + 0.5f, Sf(262.0f) + syOff + 0.5f, Sf(368.0f) - 1.0f, Sf(24.0f) - 1.0f, Sf(7.0f));
                    std::wstring skinLabel = fc::i18n::Tr(L"No skin file selected");
                    if (!currentCfg_.customSkinPath.empty()) {
                        std::filesystem::path sp(Utf8ToWide(currentCfg_.customSkinPath));
                        std::wstring fn = sp.filename().wstring();
                        if (!fn.empty()) skinLabel = std::move(fn);
                    }
                    drawText(skinLabel.c_str(), -1, &fSmall,
                        Gdiplus::RectF(Sf(214.0f), Sf(262.0f) + syOff, Sf(348.0f), Sf(24.0f)), &sfLeft,
                        currentCfg_.customSkinPath.empty() ? &brMuted : &brSecondary);
                } else if (currentCfg_.cursorStyle == CursorStyle::Native) {
                    Gdiplus::SolidBrush noteBg(pal.tileBg);
                    Gdiplus::Pen noteBd(pal.cardBorder, 1.0f);
                    FillRoundRect(g, noteBg, Sf(204.0f), Sf(264.0f) + syOff, Sf(504.0f), Sf(30.0f), Sf(8.0f));
                    DrawRoundRect(g, noteBd, Sf(204.0f) + 0.5f, Sf(264.0f) + syOff + 0.5f, Sf(504.0f) - 1.0f, Sf(30.0f) - 1.0f, Sf(8.0f));
                    drawText(fc::i18n::Tr(L"Native pointer appearance is controlled by Windows"), -1, &fSmall,
                        Gdiplus::RectF(Sf(216.0f), Sf(264.0f) + syOff, Sf(480.0f), Sf(30.0f)), &sfLeft, &brSecondary);
                }
            }

            // Card 2: Trail & high-speed effects (y = 410..626)
            drawCardShell(190, 410, 532, 216, fc::i18n::Tr(L"Trail & effects"));
            {
                std::wstring trailStatus = std::wstring(fc::i18n::Tr(L"Trail style")) + L": " +
                    (currentCfg_.enableTrail ? TrailStyleDisplayName(currentCfg_.trailStyle) : fc::i18n::Tr(L"Off"));
                drawText(trailStatus.c_str(), -1, &fSmall,
                    Gdiplus::RectF(Sf(204.0f), Sf(582.0f) + syOff, Sf(504.0f), Sf(20.0f)), &sfLeft,
                    currentCfg_.enableTrail ? &brSecondary : &brMuted);
            }
        } else if (activeTab_ == 1) {
            if (!showSaveBanner) {
                drawText(fc::i18n::Tr(L"Motion & behavior"), -1, &fPageTitle,
                    Gdiplus::RectF(Sf(190.0f), Sf(10.0f) + syOff, Sf(260.0f), Sf(24.0f)), &sfLeft, &brPrimary);
                drawText(fc::i18n::Tr(L"Drag track, scroll or click value to edit"), -1, &fSmall,
                    Gdiplus::RectF(Sf(455.0f), Sf(13.0f) + syOff, Sf(267.0f), Sf(18.0f)), &sfRight, &brMuted);
            }

            // Live Animated Preview Stage (y = 40..144)
            const RECT stageRc = LivePreviewStageRect();
            if (stageRc.bottom > 0 && stageRc.top < H) {
                DrawLivePreviewStage(g, stageRc, audit, drawPreviewBadge);
            }

            drawCardShell(190, 152, 532, 152, fc::i18n::Tr(L"Core tuning"), fc::i18n::Tr(L"Size, glow & trail"));
            drawCardShell(190, 312, 532, 130, fc::i18n::Tr(L"Morph & interactions"));
            drawCardShell(190, 450, 532, advancedMotionOpen_ ? 178 : 34, nullptr);
            if (advancedMotionOpen_) {
                g.DrawLine(&divPen, Sf(204.0f), Sf(484.0f) + syOff, Sf(708.0f), Sf(484.0f) + syOff);
            }
        } else {
            if (!showSaveBanner) {
                drawText(fc::i18n::Tr(L"Engine & system integration"), -1, &fPageTitle,
                    Gdiplus::RectF(Sf(190.0f), Sf(10.0f) + syOff, Sf(260.0f), Sf(24.0f)), &sfLeft, &brPrimary);
                drawText(fc::i18n::Tr(L"Low latency | low VRAM | fallback"), -1, &fSmall,
                    Gdiplus::RectF(Sf(460.0f), Sf(13.0f) + syOff, Sf(262.0f), Sf(18.0f)), &sfRight, &brMuted);
            }

            const bool showHwScale = currentCfg_.hardwareCursorMode || currentCfg_.autoHardwareCursorInRemote;
            const int card2H = showHwScale ? 134 : 108;
            const int card3Y = showHwScale ? 304 : 278;
            const int card3H = currentCfg_.capsLockIndicator ? 182 : 154;
            const int card4Y = card3Y + card3H + 8;

            drawCardShell(190, 40,     532, 114,    fc::i18n::Tr(L"Rendering mode"), fc::i18n::Tr(L"GPU driver unloaded when GPU mode is off"));
            drawCardShell(190, 162,    532, card2H, fc::i18n::Tr(L"Hardware pointer mode"));

            // Live self-explanatory Hardware Pointer status line inside Card 2
            {
                const wchar_t* hwLine = nullptr;
                bool hwActiveGreen = false;
                if (currentCfg_.cursorStyle == CursorStyle::Native) {
                    hwLine = fc::i18n::Tr(L"Active: Native Windows pointer (trails via overlay)");
                } else if (currentCfg_.cursorStyle == CursorStyle::CustomSkin) {
                    hwLine = fc::i18n::Tr(L"Active: Software pointer · Custom skin requires overlay");
                } else if (currentCfg_.invertMode == InvertMode::Color) {
                    hwLine = fc::i18n::Tr(L"Active: Software pointer · Color invert reads backdrop");
                } else if (currentCfg_.invertMode == InvertMode::BW) {
                    hwLine = fc::i18n::Tr(L"Active: Software pointer · B&W invert reads backdrop");
                } else if (currentCfg_.rainbowCursor) {
                    hwLine = fc::i18n::Tr(L"Active: Software pointer · Rainbow mode uses SDF shader");
                } else if (hwStatus_ == HwPointerStatus::HardwareRemote) {
                    hwLine = fc::i18n::Tr(L"Active: 0ms hardware pointer (remote session detected)");
                    hwActiveGreen = true;
                } else if (currentCfg_.hardwareCursorMode || hwStatus_ == HwPointerStatus::HardwareLocal) {
                    hwLine = fc::i18n::Tr(L"Active: 0ms hardware pointer (trails via overlay)");
                    hwActiveGreen = true;
                } else {
                    hwLine = fc::i18n::Tr(L"Active: Software SDF pointer (hardware mode off)");
                }
                Gdiplus::SolidBrush hwTxtBr(hwActiveGreen ? pal.success : pal.textSecondary);
                drawText(hwLine, -1, &fSmall,
                    Gdiplus::RectF(Sf(204.0f), Sf(188.0f) + syOff, Sf(504.0f), Sf(16.0f)), &sfLeft, &hwTxtBr);
            }

            const bool hideTrayRisk = currentCfg_.hideTrayIcon &&
                (!currentCfg_.enableHotkeys || hotkeyConflict_[0] || hotkeyConflict_[1]);
            drawCardShell(190, card3Y, 532, card3H, fc::i18n::Tr(L"Behavior & system"),
                hideTrayRisk ? fc::i18n::Tr(L"Run FluidCursor.exe again to reopen Settings") : nullptr);
            drawCardShell(190, card4Y, 532, 98, nullptr);

            // UIAccess Banner text inside Card 4
            const float c4y = Sf(static_cast<float>(card4Y)) + syOff;
            drawText(fc::i18n::Tr(L"System UI overlay (UIAccess)"), -1, &fCardTitle,
                Gdiplus::RectF(Sf(206.0f), c4y + Sf(12.0f), Sf(274.0f), Sf(20.0f)), &sfLeft, &brPrimary);
            {
                Gdiplus::SolidBrush stBg(currentUIAccess_ ? pal.successSoft : pal.tileBg);
                Gdiplus::SolidBrush stTxt(currentUIAccess_ ? pal.success : pal.textMuted);
                FillRoundRect(g, stBg, Sf(486.0f), c4y + Sf(13.0f), Sf(88.0f), Sf(19.0f), Sf(9.5f));
                drawText(currentUIAccess_ ? fc::i18n::Tr(L"Enabled") : fc::i18n::Tr(L"Disabled"), -1, &fMicro,
                    Gdiplus::RectF(Sf(486.0f), c4y + Sf(13.0f), Sf(88.0f), Sf(19.0f)), &sfCenter, &stTxt);
            }
            drawText(fc::i18n::Tr(L"Draw over Start, volume controls and IME windows"), -1, &fSmall,
                Gdiplus::RectF(Sf(206.0f), c4y + Sf(39.0f), Sf(372.0f), Sf(20.0f)), &sfLeft, &brSecondary);
            drawText(fc::i18n::Tr(L"Uses a locally trusted self-signed certificate; no extra service"), -1, &fSmall,
                Gdiplus::RectF(Sf(206.0f), c4y + Sf(61.0f), Sf(372.0f), Sf(22.0f)), &sfLeft, &brMuted);
        }

        // Restore full-canvas clip before rail items, then re-clip right-pane items per item
        g.Restore(rightClipState);

        // 5. Render Interactive HitItems
        auto toggleValue = [&](int tid) -> bool {
            switch (tid) {
            case TGL_SPEED_COLORS: return currentCfg_.speedColors;
            case TGL_SLASH_EFFECT: return currentCfg_.slashEffect;
            case TGL_SPARKS:       return currentCfg_.sparkParticles;
            case TGL_PHYSICS_BLUR: return currentCfg_.physicsMotionBlur;
            case TGL_CLICK_PULSE:  return currentCfg_.clickPulse;
            case TGL_SHAKE_LOCATE: return currentCfg_.shakeToLocate;
            case TGL_HW_CURSOR:    return currentCfg_.hardwareCursorMode;
            case TGL_AUTO_REMOTE:  return currentCfg_.autoHardwareCursorInRemote;
            case TGL_FULLSCREEN:   return currentCfg_.pauseInFullscreen;
            case TGL_EXCLUDE_CAP:  return currentCfg_.excludeFromCapture;
            case TGL_HOTKEYS:      return currentCfg_.enableHotkeys;
            case TGL_AUTOSTART:    return currentAutoStart_;
            case TGL_HIDE_TRAY:    return currentCfg_.hideTrayIcon;
            case TGL_ENABLE_TRAIL: return currentCfg_.enableTrail;
            case TGL_ENABLE_MORPH: return currentCfg_.enableMorph;
            case TGL_REAL_INVERT:    return currentCfg_.invertMode != InvertMode::Off;
            case TGL_RAINBOW_CURSOR: return currentCfg_.rainbowCursor;
            case TGL_BREATHING:      return currentCfg_.breathingEffect;
            case TGL_CAPSLOCK_OSD:   return currentCfg_.capsLockIndicator;
            default: return false;
            }
        };

        auto toggleLabel = [&](int tid) -> const wchar_t* {
            switch (tid) {
            case TGL_SPEED_COLORS: return fc::i18n::Tr(L"Speed colors");
            case TGL_SLASH_EFFECT: return fc::i18n::Tr(L"Speed slash");
            case TGL_SPARKS:       return fc::i18n::Tr(L"Spark particles");
            case TGL_PHYSICS_BLUR: return fc::i18n::Tr(L"Motion blur");
            case TGL_CLICK_PULSE:  return fc::i18n::Tr(L"Click glow pulse");
            case TGL_SHAKE_LOCATE: return fc::i18n::Tr(L"Shake to locate");
            case TGL_HW_CURSOR:    return fc::i18n::Tr(L"Hardware pointer throughout (overlay trail only)");
            case TGL_AUTO_REMOTE:  return fc::i18n::Tr(L"Auto hardware pointer in remote sessions (Parsec/RDP)");
            case TGL_FULLSCREEN:   return fc::i18n::Tr(L"Pause in fullscreen");
            case TGL_EXCLUDE_CAP:  return fc::i18n::Tr(L"Hide pointer in captures");
            case TGL_HOTKEYS:      return fc::i18n::Tr(L"Enable global hotkeys");
            case TGL_AUTOSTART:    return fc::i18n::Tr(L"Start with Windows");
            case TGL_HIDE_TRAY:    return fc::i18n::Tr(L"Hide tray icon");
            case TGL_ENABLE_TRAIL: return fc::i18n::Tr(L"Enable fluid trail");
            case TGL_ENABLE_MORPH: return fc::i18n::Tr(L"Enable move morph");
            case TGL_REAL_INVERT:    return fc::i18n::Tr(L"Invert");
            case TGL_RAINBOW_CURSOR: return fc::i18n::Tr(L"Rainbow pointer");
            case TGL_BREATHING:      return fc::i18n::Tr(L"Breathing glow");
            case TGL_CAPSLOCK_OSD:   return fc::i18n::Tr(L"CapsLock indicator");
            default: return L"";
            }
        };

        for (size_t idx = 0; idx < hitItems_.size(); ++idx) {
            const auto& item = hitItems_[idx];
            const bool isHover = (static_cast<int>(idx) == hoverIndex_);
            const bool isFocused = (focusKind_ == item.kind && focusId_ == item.id);
            const float x = static_cast<float>(item.rect.left);
            const float y = static_cast<float>(item.rect.top);
            const float w = static_cast<float>(item.rect.right - item.rect.left);
            const float h = static_cast<float>(item.rect.bottom - item.rect.top);
            if (y + h < 0.0f || y > static_cast<float>(H)) continue;

            Gdiplus::GraphicsState itemClip = g.Save();
            if (item.rect.left >= S(kRailWDip)) {
                g.SetClip(Gdiplus::Rect(S(kRailWDip), 0, std::max(0, W - S(kRailWDip)), H));
            }

            switch (item.kind) {
            case HitKind::MasterToggle: {
                Gdiplus::SolidBrush bg(isHover ? pal.tileHover : pal.cardBg);
                Gdiplus::Pen bd(currentEnabled_ ? pal.accentBorder : pal.cardBorder, currentEnabled_ ? Sf(1.2f) : 1.0f);
                FillRoundRect(g, bg, x, y, w, h, Sf(10.0f));
                DrawRoundRect(g, bd, x + 0.5f, y + 0.5f, w - 1.0f, h - 1.0f, Sf(10.0f));
                drawText(fc::i18n::Tr(L"Effects"), -1, &fBodyBold,
                    Gdiplus::RectF(x + Sf(12.0f), y, w - Sf(58.0f), h), &sfLeft, &brPrimary);
                DrawPillToggle(g, x + w - Sf(46.0f), y + (h - Sf(20.0f)) * 0.5f, Sf(36.0f), Sf(20.0f),
                               currentEnabled_, isHover, pal);
                break;
            }

            case HitKind::NavTab: {
                const bool sel = (item.id == activeTab_);
                if (sel || isHover) {
                    Gdiplus::SolidBrush bg(sel ? pal.accentSoft : pal.tileBg);
                    FillRoundRect(g, bg, x, y, w, h, Sf(8.0f));
                }
                if (sel) {
                    Gdiplus::SolidBrush bar(pal.accent);
                    FillRoundRect(g, bar, x + Sf(2.0f), y + Sf(10.0f), Sf(3.0f), h - Sf(20.0f), Sf(1.5f));
                }
                const wchar_t* labels[3] = { fc::i18n::Tr(L"Appearance"), fc::i18n::Tr(L"Motion"), fc::i18n::Tr(L"Engine") };
                Gdiplus::Color ic = sel ? pal.accent : (isHover ? pal.textPrimary : pal.textSecondary);
                DrawNavIcon(g, item.id, x + Sf(22.0f), y + h * 0.5f, Sf(16.0f), ic);
                Gdiplus::SolidBrush tBr(sel ? pal.textPrimary : (isHover ? pal.textPrimary : pal.textSecondary));
                drawText(labels[item.id], -1, sel ? &fBodyBold : &fBody,
                    Gdiplus::RectF(x + Sf(38.0f), y, w - Sf(44.0f), h), &sfLeft, &tBr);
                break;
            }

            case HitKind::CursorTile:
            case HitKind::TrailTile: {
                const bool isCursor = (item.kind == HitKind::CursorTile);
                const bool trailDimmed = (!isCursor && !currentCfg_.enableTrail);
                const bool sel = isCursor
                    ? (static_cast<int>(currentCfg_.cursorStyle) == item.id)
                    : (!trailDimmed && static_cast<int>(currentCfg_.trailStyle) == item.id);

                const float labelH = Sf(16.0f);
                const float imgH = std::max(Sf(24.0f), h - labelH - Sf(2.0f));

                Gdiplus::SolidBrush stageBr(pal.previewBg);
                FillRoundRect(g, stageBr, x, y, w, h, Sf(9.0f));
                if (sel) {
                    Gdiplus::SolidBrush glow(Gdiplus::Color(26, 56, 189, 248));
                    FillRoundRect(g, glow, x, y, w, h, Sf(9.0f));
                } else if (isHover && !trailDimmed) {
                    Gdiplus::SolidBrush hov(Gdiplus::Color(20, 255, 255, 255));
                    FillRoundRect(g, hov, x, y, w, h, Sf(9.0f));
                }

                Gdiplus::Bitmap* bmp = nullptr;
                if (isCursor) {
                    if (item.id >= 0 && item.id < 6) {
                        bmp = cursorPreviews_[static_cast<size_t>(item.id)].get();
                    } else if (item.id == static_cast<int>(CursorStyle::CustomSkin)) {
                        bmp = customSkinPreview_.get();
                    }
                } else {
                    bmp = trailPreviews_[static_cast<size_t>(item.id)].get();
                }

                if (bmp) {
                    Gdiplus::GraphicsPath clipP;
                    AddRoundRect(clipP, x + 1.0f, y + 1.0f, w - 2.0f, imgH, Sf(8.0f));
                    Gdiplus::GraphicsState st = g.Save();
                    g.SetClip(&clipP);
                    g.DrawImage(bmp, Gdiplus::RectF(x + 1.0f, y + 1.0f, w - 2.0f, imgH));
                    g.Restore(st);
                } else if (isCursor && item.id == static_cast<int>(CursorStyle::Native)) {
                    DrawNativeCursorGlyph(g, x + w * 0.5f, y + imgH * 0.52f, std::min(w, imgH) * 0.80f);
                } else if (isCursor && item.id == static_cast<int>(CursorStyle::CustomSkin)) {
                    DrawImportSkinGlyph(g, x + w * 0.5f, y + imgH * 0.52f, std::min(w, imgH) * 0.84f, pal.accent, Gdiplus::Color(225, 226, 232, 240));
                }

                // Short readable label under the graphic tile (white/soft-ice on dark tile stage)
                const wchar_t* tileLbl = isCursor ? CursorShortLabel(item.id) : TrailShortLabel(item.id);
                Gdiplus::SolidBrush lblBr(trailDimmed ? Gdiplus::Color(150, 148, 163, 184)
                                         : (sel ? Gdiplus::Color(255, 125, 211, 252)
                                                : Gdiplus::Color(235, 226, 232, 240)));
                drawText(tileLbl, -1, &fMicro,
                    Gdiplus::RectF(x + Sf(2.0f), y + imgH, w - Sf(4.0f), labelH), &sfCenter, &lblBr);

                if (trailDimmed) {
                    Gdiplus::SolidBrush dimBr(Gdiplus::Color(135, pal.cardBg.GetR(), pal.cardBg.GetG(), pal.cardBg.GetB()));
                    FillRoundRect(g, dimBr, x + 1.0f, y + 1.0f, w - 2.0f, h - 2.0f, Sf(8.0f));
                }

                Gdiplus::Pen bd(sel || isFocused ? pal.accentBorder : (isHover && !trailDimmed ? pal.tileBorder : pal.cardBorder),
                                sel || isFocused ? Sf(1.8f) : 1.0f);
                DrawRoundRect(g, bd, x + 0.5f, y + 0.5f, w - 1.0f, h - 1.0f, Sf(9.0f));

                if (sel) {
                    float br2 = Sf(5.5f);
                    float bx = x + w - Sf(9.0f);
                    float by = y + Sf(9.0f);
                    Gdiplus::SolidBrush cBr(pal.accent);
                    g.FillEllipse(&cBr, bx - br2, by - br2, br2 * 2.0f, br2 * 2.0f);
                    Gdiplus::Pen chk(Gdiplus::Color(255, 255, 255, 255), Sf(1.4f));
                    chk.SetLineCap(Gdiplus::LineCapRound, Gdiplus::LineCapRound, Gdiplus::DashCapRound);
                    g.DrawLine(&chk, bx - Sf(2.6f), by + Sf(0.1f), bx - Sf(0.6f), by + Sf(2.1f));
                    g.DrawLine(&chk, bx - Sf(0.6f), by + Sf(2.1f), bx + Sf(2.8f), by - Sf(1.9f));
                }
                break;
            }

            case HitKind::ColorModeSeg: {
                const int activeMode =
                    (currentCfg_.invertMode == InvertMode::Color) ? 1 :
                    (currentCfg_.invertMode == InvertMode::BW)    ? 2 :
                    (currentCfg_.rainbowCursor)                   ? 3 : 0;
                const bool sel = (item.id == activeMode);
                Gdiplus::SolidBrush bg(sel ? pal.accentSoft : (isHover ? pal.tileHover : pal.tileBg));
                Gdiplus::Pen bd((sel || isFocused) ? pal.accentBorder : (isHover ? pal.tileBorder : pal.cardBorder),
                                sel ? Sf(1.4f) : 1.0f);
                FillRoundRect(g, bg, x, y, w, h, Sf(7.0f));
                DrawRoundRect(g, bd, x + 0.5f, y + 0.5f, w - 1.0f, h - 1.0f, Sf(7.0f));
                const wchar_t* segLabels[4] = {
                    fc::i18n::Tr(L"Fixed color"),
                    fc::i18n::Tr(L"Color invert"),
                    fc::i18n::Tr(L"B&W invert"),
                    fc::i18n::Tr(L"Rainbow")
                };
                drawText(segLabels[item.id], -1, sel ? &fBodyBold : &fSmall,
                    Gdiplus::RectF(x + Sf(4.0f), y, w - Sf(8.0f), h), &sfCenter, sel ? &brAccent : &brPrimary);
                break;
            }

            case HitKind::CapsPosSeg: {
                const bool sel = (static_cast<int>(currentCfg_.capsLockIndicatorPos) == item.id);
                Gdiplus::SolidBrush bg(sel ? pal.accentSoft : (isHover ? pal.tileHover : pal.tileBg));
                Gdiplus::Pen bd((sel || isFocused) ? pal.accentBorder : (isHover ? pal.tileBorder : pal.cardBorder),
                                sel ? Sf(1.3f) : 1.0f);
                FillRoundRect(g, bg, x, y, w, h, Sf(6.0f));
                DrawRoundRect(g, bd, x + 0.5f, y + 0.5f, w - 1.0f, h - 1.0f, Sf(6.0f));
                drawText(CapsLockPosDisplayName(static_cast<CapsLockPos>(item.id)), -1, sel ? &fMicro : &fSmall,
                    Gdiplus::RectF(x + Sf(4.0f), y, w - Sf(8.0f), h), &sfCenter, sel ? &brAccent : &brSecondary);
                break;
            }

            case HitKind::ColorSwatch: {
                const bool isGradSwatch = (item.id == 2);
                const bool gradOn = isGradSwatch && !currentCfg_.customGlowColor2Hex.empty();
                const bool ptrInverted = (item.id == 0 && currentCfg_.invertMode != InvertMode::Off);
                const bool ptrRainbow = (item.id == 0 && !ptrInverted && currentCfg_.rainbowCursor);
                const bool ptrAuto = ptrInverted || ptrRainbow;
                Gdiplus::SolidBrush bg(isHover ? pal.tileHover : pal.tileBg);
                Gdiplus::Pen bd((gradOn || ptrAuto) ? pal.accentBorder : (isHover ? pal.accentBorder : pal.tileBorder), 1.0f);
                FillRoundRect(g, bg, x, y, w, h, Sf(8.0f));
                DrawRoundRect(g, bd, x + 0.5f, y + 0.5f, w - 1.0f, h - 1.0f, Sf(8.0f));

                const wchar_t* tag = (item.id == 0) ? fc::i18n::Tr(L"Pointer")
                                   : (item.id == 1) ? fc::i18n::Tr(L"Glow")
                                   : (item.id == 2) ? fc::i18n::Tr(L"Glow 2")
                                                    : fc::i18n::Tr(L"Trail");
                std::string hexStr = (item.id == 0) ? currentCfg_.customColorHex
                                   : (item.id == 1) ? currentCfg_.customAccentHex
                                   : (item.id == 2) ? currentCfg_.customGlowColor2Hex
                                                    : currentCfg_.customTrailHex;
                COLORREF cr = RGB(220, 228, 240);
                auto rgbaToCr = [](const ColorRGBA& c) -> COLORREF {
                    return RGB(
                        static_cast<BYTE>(std::clamp(std::lround(c.r * 255.0f), 0L, 255L)),
                        static_cast<BYTE>(std::clamp(std::lround(c.g * 255.0f), 0L, 255L)),
                        static_cast<BYTE>(std::clamp(std::lround(c.b * 255.0f), 0L, 255L)));
                };
                // Always display the exact rendered color from liveTheme so swatches and screen pixels never diverge!
                if (item.id == 0) {
                    cr = rgbaToCr(liveTheme.arrowFill);
                    hexStr = ConfigManager::ColorRefToHex(cr);
                } else if (item.id == 1) {
                    cr = rgbaToCr(liveTheme.arrowRim);
                    hexStr = ConfigManager::ColorRefToHex(cr);
                } else if (item.id == 2) {
                    cr = ConfigManager::ParseHexToColorRef(hexStr, RGB(168, 85, 247));
                } else {
                    cr = rgbaToCr(liveTheme.trailCore);
                    hexStr = ConfigManager::ColorRefToHex(cr);
                }

                float d = (h < Sf(38.0f)) ? Sf(16.0f) : Sf(18.0f);
                float sx = x + Sf(9.0f);
                float sy = y + (h - d) * 0.5f;
                if (ptrInverted) {
                    if (currentCfg_.invertMode == InvertMode::BW) {
                        // Crisp pure black / pure white split circle for monochrome B&W invert
                        Gdiplus::SolidBrush darkHalf(Gdiplus::Color(255, 18, 22, 28));
                        Gdiplus::SolidBrush lightHalf(Gdiplus::Color(255, 248, 250, 254));
                        g.FillPie(&darkHalf, sx, sy, d, d, 135.0f, 180.0f);
                        g.FillPie(&lightHalf, sx, sy, d, d, 315.0f, 180.0f);
                    } else {
                        // Complementary blue / coral-amber split circle for full-color invert
                        Gdiplus::SolidBrush coolHalf(Gdiplus::Color(255, 42, 132, 235));
                        Gdiplus::SolidBrush warmHalf(Gdiplus::Color(255, 248, 174, 72));
                        g.FillPie(&coolHalf, sx, sy, d, d, 135.0f, 180.0f);
                        g.FillPie(&warmHalf, sx, sy, d, d, 315.0f, 180.0f);
                    }
                    Gdiplus::Pen swBd(pal.accentBorder, 1.0f);
                    g.DrawEllipse(&swBd, sx, sy, d, d);
                } else if (ptrRainbow) {
                    Gdiplus::LinearGradientBrush rainBr(
                        Gdiplus::PointF(sx, sy),
                        Gdiplus::PointF(sx + d, sy + d),
                        Gdiplus::Color(255, 56, 189, 248),
                        Gdiplus::Color(255, 251, 146, 60));
                    Gdiplus::Color cols[4] = {
                        Gdiplus::Color(255, 56, 189, 248),
                        Gdiplus::Color(255, 168, 85, 247),
                        Gdiplus::Color(255, 244, 114, 182),
                        Gdiplus::Color(255, 250, 204, 21)
                    };
                    Gdiplus::REAL pos[4] = { 0.0f, 0.36f, 0.70f, 1.0f };
                    rainBr.SetInterpolationColors(cols, pos, 4);
                    g.FillEllipse(&rainBr, sx, sy, d, d);
                    Gdiplus::Pen swBd(Gdiplus::Color(190, 255, 255, 255), 1.0f);
                    g.DrawEllipse(&swBd, sx, sy, d, d);
                } else if (isGradSwatch && !gradOn) {
                    Gdiplus::Pen dashBd(pal.textMuted, Sf(1.2f));
                    dashBd.SetDashStyle(Gdiplus::DashStyleDash);
                    g.DrawEllipse(&dashBd, sx, sy, d, d);
                } else if (isGradSwatch && gradOn) {
                    COLORREF cr1 = ConfigManager::ParseHexToColorRef(currentCfg_.customAccentHex, RGB(71, 163, 250));
                    Gdiplus::LinearGradientBrush gradBr(
                        Gdiplus::PointF(sx, sy),
                        Gdiplus::PointF(sx + d, sy + d),
                        ColorRefToGp(cr1),
                        ColorRefToGp(cr));
                    g.FillEllipse(&gradBr, sx, sy, d, d);
                    Gdiplus::Pen swBd(Gdiplus::Color(160, 255, 255, 255), 1.0f);
                    g.DrawEllipse(&swBd, sx, sy, d, d);
                } else {
                    Gdiplus::SolidBrush swBr(ColorRefToGp(cr));
                    Gdiplus::Pen swBd(Gdiplus::Color(150, 255, 255, 255), 1.0f);
                    g.FillEllipse(&swBr, sx, sy, d, d);
                    g.DrawEllipse(&swBd, sx, sy, d, d);
                }

                const float textX = x + Sf(33.0f);
                const float topW = gradOn ? (w - Sf(54.0f)) : (w - Sf(40.0f));
                const float topY = (h < Sf(38.0f)) ? (y + Sf(2.0f)) : (y + Sf(4.0f));
                const float botY = (h < Sf(38.0f)) ? (y + Sf(16.0f)) : (y + Sf(21.0f));
                const float lineH = (h < Sf(38.0f)) ? Sf(15.0f) : Sf(17.0f);
                drawText(tag, -1, &fSmall,
                    Gdiplus::RectF(textX, topY, topW, lineH), &sfLeft, ptrAuto ? &brSecondary : &brPrimary);
                std::wstring valTxt;
                if (ptrInverted) {
                    valTxt = (currentCfg_.invertMode == InvertMode::BW)
                        ? fc::i18n::Tr(L"B&W")
                        : fc::i18n::Tr(L"Color");
                } else if (ptrRainbow) {
                    valTxt = fc::i18n::Tr(L"Rainbow");
                } else if (isGradSwatch && !gradOn) {
                    valTxt = fc::i18n::Tr(L"Off");
                } else {
                    valTxt = Utf8ToWide(hexStr);
                }
                const Gdiplus::Font* valFont = (ptrAuto || (isGradSwatch && !gradOn)) ? &fSmall : &fMono;
                const Gdiplus::Brush* valBr = ptrAuto ? &brAccent : ((isGradSwatch && !gradOn) ? &brMuted : &brSecondary);
                drawText(valTxt.c_str(), -1, valFont,
                    Gdiplus::RectF(textX, botY, w - Sf(40.0f), Sf(16.0f)), &sfLeft, valBr);

                if (gradOn) {
                    // Subtle clear 'x' affordance in top-right corner of active Glow 2 swatch
                    const float cx = x + w - Sf(11.0f);
                    const float cy = y + Sf(11.0f);
                    const float crx = Sf(3.0f);
                    Gdiplus::Pen xPen(isHover ? pal.textPrimary : pal.textMuted, Sf(1.3f));
                    xPen.SetStartCap(Gdiplus::LineCapRound);
                    xPen.SetEndCap(Gdiplus::LineCapRound);
                    g.DrawLine(&xPen, cx - crx, cy - crx, cx + crx, cy + crx);
                    g.DrawLine(&xPen, cx + crx, cy - crx, cx - crx, cy + crx);
                }
                break;
            }

            case HitKind::MorphTile: {
                const MorphAnimStyle ms = (item.id == 0) ? MorphAnimStyle::Grow : MorphAnimStyle::Spin;
                const bool morphDim = !currentCfg_.enableMorph;
                const bool sel = (!morphDim && currentCfg_.morphAnimation == ms);
                Gdiplus::SolidBrush bg(sel ? pal.accentSoft : (isHover ? pal.tileHover : pal.tileBg));
                Gdiplus::Pen bd(sel ? pal.accentBorder : (isHover ? pal.tileBorder : pal.cardBorder),
                                sel ? Sf(1.6f) : 1.0f);
                FillRoundRect(g, bg, x, y, w, h, Sf(9.0f));
                DrawRoundRect(g, bd, x + 0.5f, y + 0.5f, w - 1.0f, h - 1.0f, Sf(9.0f));

                // Mini dark preview pill on left
                float bx = x + Sf(8.0f), by = y + Sf(7.0f), bw = Sf(32.0f), bh = h - Sf(14.0f);
                Gdiplus::SolidBrush pBg(pal.previewBg);
                FillRoundRect(g, pBg, bx, by, bw, bh, Sf(7.0f));
                DrawMorphIcon(g, ms, liveTheme, bx + bw * 0.5f, by + bh * 0.5f, Sf(22.0f));

                drawText(ms == MorphAnimStyle::Grow ? fc::i18n::Tr(L"Stretch (default)") : fc::i18n::Tr(L"Arc return (classic)"),
                    -1, sel ? &fBodyBold : &fBody,
                    Gdiplus::RectF(x + Sf(48.0f), y + Sf(6.0f), w - Sf(58.0f), Sf(18.0f)), &sfLeft,
                    morphDim ? &brMuted : &brPrimary);
                drawText(ms == MorphAnimStyle::Grow ? fc::i18n::Tr(L"Keep orientation | stretch along shape") : fc::i18n::Tr(L"Face movement | arc back"),
                    -1, &fSmall,
                    Gdiplus::RectF(x + Sf(48.0f), y + Sf(24.0f), w - Sf(58.0f), Sf(16.0f)), &sfLeft,
                    sel ? &brAccent : &brMuted);
                break;
            }

            case HitKind::ToggleSwitch: {
                if (item.id == TGL_REAL_INVERT) {
                    const InvertMode im = currentCfg_.invertMode;
                    const bool active = (im != InvertMode::Off);
                    Gdiplus::SolidBrush bg(isHover ? pal.tileHover : pal.tileBg);
                    Gdiplus::Pen bd(active ? pal.accentBorder : (isHover ? pal.tileBorder : pal.cardBorder),
                                    active ? Sf(1.1f) : 1.0f);
                    FillRoundRect(g, bg, x, y, w, h, Sf(8.0f));
                    DrawRoundRect(g, bd, x + 0.5f, y + 0.5f, w - 1.0f, h - 1.0f, Sf(8.0f));

                    const float pillW = Sf(58.0f);
                    const float pillH = Sf(22.0f);
                    const float pillX = x + w - pillW - Sf(8.0f);
                    const float pillY = y + (h - pillH) * 0.5f;

                    drawText(fc::i18n::Tr(L"Invert"), -1, &fBody,
                        Gdiplus::RectF(x + Sf(10.0f), y, pillX - (x + Sf(14.0f)), h), &sfLeft, &brPrimary);

                    const wchar_t* modeLbl = (im == InvertMode::BW)
                        ? fc::i18n::Tr(L"B&W")
                        : (im == InvertMode::Color ? fc::i18n::Tr(L"Color") : fc::i18n::Tr(L"Off"));
                    Gdiplus::SolidBrush pBg(active ? pal.accent : (isHover ? pal.tileBorder : pal.toggleOffBg));
                    FillRoundRect(g, pBg, pillX, pillY, pillW, pillH, pillH * 0.5f);
                    const Gdiplus::Color activeTxtC = darkMode_
                        ? Gdiplus::Color(255, 12, 18, 28)
                        : Gdiplus::Color(255, 255, 255, 255);
                    Gdiplus::SolidBrush pTxt(active ? activeTxtC : pal.textSecondary);
                    drawText(modeLbl, -1, &fMicro,
                        Gdiplus::RectF(pillX + Sf(3.0f), pillY, pillW - Sf(6.0f), pillH), &sfCenter, &pTxt);
                    break;
                }
                const bool on = toggleValue(item.id);
                const bool subDim = (!currentCfg_.enableTrail &&
                    (item.id == TGL_SPEED_COLORS || item.id == TGL_SLASH_EFFECT || item.id == TGL_SPARKS));
                Gdiplus::SolidBrush bg(isHover ? pal.tileHover : pal.tileBg);
                Gdiplus::Pen bd((on && !subDim) ? pal.accentBorder : (isHover ? pal.tileBorder : pal.cardBorder),
                                (on && !subDim) ? Sf(1.1f) : 1.0f);
                FillRoundRect(g, bg, x, y, w, h, Sf(8.0f));
                DrawRoundRect(g, bd, x + 0.5f, y + 0.5f, w - 1.0f, h - 1.0f, Sf(8.0f));

                drawText(toggleLabel(item.id), -1, &fBody,
                    Gdiplus::RectF(x + Sf(12.0f), y, w - Sf(60.0f), h), &sfLeft, subDim ? &brMuted : &brPrimary);
                DrawPillToggle(g, x + w - Sf(44.0f), y + (h - Sf(18.0f)) * 0.5f, Sf(34.0f), Sf(18.0f),
                               on && !subDim, isHover, pal);
                break;
            }

            case HitKind::Slider: {
                const SliderSpec& spec = kSliderSpecs[item.id];
                const ParamRange& range = SliderRange(item.id);
                const float val = GetSliderValue(currentCfg_, item.id);
                const float frac = std::clamp((val - range.minVal) / std::max(range.sliderMaxVal - range.minVal, 1e-4f), 0.0f, 1.0f);
                const bool active = (activeSliderId_ == item.id);

                if (isHover || active || isFocused) {
                    Gdiplus::SolidBrush rowBg(pal.tileBg);
                    FillRoundRect(g, rowBg, x - Sf(6.0f), y, w + Sf(12.0f), h, Sf(7.0f));
                }
                if (isFocused) {
                    Gdiplus::Pen fPen(pal.accentBorder, 1.0f);
                    DrawRoundRect(g, fPen, x - Sf(5.5f), y + 0.5f, w + Sf(11.0f), h - 1.0f, Sf(7.0f));
                }

                drawText(fc::i18n::Tr(spec.label), -1, &fBody,
                    Gdiplus::RectF(x + Sf(2.0f), y, Sf(148.0f), h), &sfLeft, &brPrimary);

                const float trX = x + Sf(156.0f);
                const float trW = w - Sf(234.0f);
                const float trH = Sf(5.0f);
                const float trY = y + (h - trH) * 0.5f;

                Gdiplus::SolidBrush trBg(pal.trackBg);
                FillRoundRect(g, trBg, trX, trY, trW, trH, trH * 0.5f);

                const float fillW = std::max(trH, trW * frac);
                Gdiplus::SolidBrush trFill(pal.accent);
                FillRoundRect(g, trFill, trX, trY, fillW, trH, trH * 0.5f);

                const float thumbR = (active || isHover) ? Sf(7.2f) : Sf(5.8f);
                const float thumbX = trX + trW * frac;
                const float thumbY = y + h * 0.5f;
                Gdiplus::SolidBrush thOuter(pal.accent);
                Gdiplus::SolidBrush thInner(pal.toggleThumb);
                g.FillEllipse(&thOuter, thumbX - thumbR, thumbY - thumbR, thumbR * 2.0f, thumbR * 2.0f);
                float ir = thumbR * 0.56f;
                g.FillEllipse(&thInner, thumbX - ir, thumbY - ir, ir * 2.0f, ir * 2.0f);

                if (editingSliderId_ != item.id) {
                    std::wstring vStr = FormatSliderValue(currentCfg_, item.id);
                    const float bx = x + w - Sf(68.0f);
                    const float by = y + Sf(1.5f);
                    const float bw = Sf(66.0f);
                    const float bh = h - Sf(3.0f);
                    Gdiplus::SolidBrush badgeBg(active ? pal.accentSoft : pal.tileBg);
                    FillRoundRect(g, badgeBg, bx, by, bw, bh, Sf(6.0f));
                    if (isHover || active) {
                        Gdiplus::Pen badgeBd(active ? pal.accentBorder : pal.tileBorder, 1.0f);
                        DrawRoundRect(g, badgeBd, bx + 0.5f, by + 0.5f, bw - 1.0f, bh - 1.0f, Sf(6.0f));
                    }
                    drawText(vStr.c_str(), -1, &fMono,
                        Gdiplus::RectF(bx, by, bw, bh), &sfCenter,
                        active ? &brAccent : &brSecondary);
                }
                break;
            }

            case HitKind::EngineCard: {
                const bool sel = (engineMode == item.id);
                Gdiplus::SolidBrush bg(sel ? pal.accentSoft : (isHover ? pal.tileHover : pal.tileBg));
                Gdiplus::Pen bd(sel ? pal.accentBorder : (isHover ? pal.tileBorder : pal.cardBorder),
                                sel ? Sf(1.6f) : 1.0f);
                FillRoundRect(g, bg, x, y, w, h, Sf(10.0f));
                DrawRoundRect(g, bd, x + 0.5f, y + 0.5f, w - 1.0f, h - 1.0f, Sf(10.0f));

                const wchar_t* titles[3] = { fc::i18n::Tr(L"CPU only"), fc::i18n::Tr(L"CPU+GPU"), fc::i18n::Tr(L"GPU first") };
                const wchar_t* stat1[3]  = { fc::i18n::Tr(L"About 5 MB | no VRAM"), fc::i18n::Tr(L"4K | 11 MB VRAM"), fc::i18n::Tr(L"Lowest CPU load") };
                const wchar_t* stat2[3]  = { fc::i18n::Tr(L"No GPU driver loaded"), fc::i18n::Tr(L"Shared tiles | fallback"), fc::i18n::Tr(L"CPU fallback under load") };

                drawText(titles[item.id], -1, &fBodyBold,
                    Gdiplus::RectF(x + Sf(12.0f), y + Sf(12.0f), w - Sf(24.0f), Sf(20.0f)), &sfLeft, &brPrimary);
                if (item.id == 1) {
                    Gdiplus::SolidBrush recBg(pal.accent);
                    FillRoundRect(g, recBg, x + w - Sf(40.0f), y + Sf(12.0f), Sf(30.0f), Sf(16.0f), Sf(8.0f));
                    Gdiplus::SolidBrush recTxt(Gdiplus::Color(255, 12, 18, 28));
                    drawText(fc::i18n::Tr(L"Best"), -1, &fMicro,
                        Gdiplus::RectF(x + w - Sf(40.0f), y + Sf(12.0f), Sf(30.0f), Sf(16.0f)), &sfCenter, &recTxt);
                }
                drawText(stat1[item.id], -1, &fSmall,
                    Gdiplus::RectF(x + Sf(12.0f), y + Sf(38.0f), w - Sf(24.0f), Sf(18.0f)), &sfLeft,
                    sel ? &brAccent : &brSecondary);
                drawText(stat2[item.id], -1, &fSmall,
                    Gdiplus::RectF(x + Sf(12.0f), y + Sf(54.0f), w - Sf(24.0f), Sf(18.0f)), &sfLeft, &brMuted);
                break;
            }

            case HitKind::HotkeyPill: {
                const bool capturing = (capturingHotkeyId_ == item.id);
                const bool conflicted = !capturing && currentCfg_.enableHotkeys && hotkeyConflict_[item.id];
                const Gdiplus::Color warnColor(255, 232, 140, 48);
                Gdiplus::SolidBrush bg(capturing ? pal.accentSoft : (isHover ? pal.tileHover : pal.tileBg));
                Gdiplus::Pen bd(capturing ? pal.accentBorder : (conflicted ? warnColor : (isHover ? pal.tileBorder : pal.cardBorder)),
                                (capturing || conflicted) ? Sf(1.5f) : 1.0f);
                FillRoundRect(g, bg, x, y, w, h, Sf(8.0f));
                DrawRoundRect(g, bd, x + 0.5f, y + 0.5f, w - 1.0f, h - 1.0f, Sf(8.0f));

                const wchar_t* lbl = (item.id == 0) ? fc::i18n::Tr(L"Toggle hotkey") : fc::i18n::Tr(L"Settings hotkey");
                drawText(lbl, -1, &fBody,
                    Gdiplus::RectF(x + Sf(10.0f), y, w - Sf(116.0f), h), &sfLeft, &brPrimary);

                const float badgeW = Sf(96.0f);
                const float badgeH = h - Sf(10.0f);
                const float bx = x + w - badgeW - Sf(8.0f);
                const float by = y + Sf(5.0f);
                Gdiplus::SolidBrush bBg(capturing ? pal.accent : pal.cardBg);
                Gdiplus::Pen bBd(capturing ? pal.accent : (conflicted ? warnColor : pal.tileBorder), 1.0f);
                FillRoundRect(g, bBg, bx, by, badgeW, badgeH, Sf(6.0f));
                DrawRoundRect(g, bBd, bx + 0.5f, by + 0.5f, badgeW - 1.0f, badgeH - 1.0f, Sf(6.0f));

                std::wstring keyTxt = capturing
                    ? std::wstring(fc::i18n::Tr(L"Press keys..."))
                    : ((conflicted ? L"! " : L"") + Utf8ToWide(item.id == 0 ? currentCfg_.toggleHotkey : currentCfg_.settingsHotkey));
                Gdiplus::SolidBrush kBr(capturing ? Gdiplus::Color(255, 12, 18, 28) : (conflicted ? warnColor : pal.accent));
                drawText(keyTxt.c_str(), -1, capturing ? &fMicro : &fMono,
                    Gdiplus::RectF(bx + Sf(4.0f), by, badgeW - Sf(8.0f), badgeH), &sfCenter, &kBr);
                break;
            }

    case HitKind::ActionButton: {
        const bool isPrimary = (item.id == ACT_UIACCESS);
        if (item.id == ACT_LANGUAGE) {
            Gdiplus::SolidBrush bg(languagePopupOpen_ ? pal.tileHover : pal.tileBg);
            FillRoundRect(g, bg, x, y, w, h, Sf(8.0f));
            Gdiplus::Pen bd(languagePopupOpen_ ? pal.accentBorder : pal.tileBorder, 1.0f);
            DrawRoundRect(g, bd, x + 0.5f, y + 0.5f, w - 1.0f, h - 1.0f, Sf(8.0f));
            const wchar_t* label = fc::i18n::Tr(L"Language");
            Gdiplus::SolidBrush tBr(languagePopupOpen_ || isHover ? pal.textPrimary : pal.textSecondary);
            drawText(label, -1, &fBody, Gdiplus::RectF(x + Sf(12.0f), y, w - Sf(52.0f), h), &sfLeft, &tBr);
            Gdiplus::Pen arrow(languagePopupOpen_ ? pal.accent : pal.textSecondary, Sf(1.7f));
            arrow.SetLineCap(Gdiplus::LineCapRound, Gdiplus::LineCapRound, Gdiplus::DashCapRound);
            arrow.SetLineJoin(Gdiplus::LineJoinRound);
            const float cy = y + h * 0.5f;
            const float tailX = x + w - Sf(20.0f);
            const float tipX = x + w - Sf(6.0f);
            Gdiplus::PointF shaft[] = { { tailX, cy }, { tipX, cy } };
            Gdiplus::PointF wings[] = { { tipX - Sf(4.5f), cy - Sf(4.5f) }, { tipX, cy },
                                        { tipX - Sf(4.5f), cy + Sf(4.5f) } };
            g.DrawLines(&arrow, shaft, static_cast<INT>(std::size(shaft)));
            g.DrawLines(&arrow, wings, static_cast<INT>(std::size(wings)));
            break;
        }
        if (item.id == ACT_SAVE_PROFILE || item.id == ACT_LOAD_PROFILE ||
            item.id == ACT_CLEAR_PROFILE || item.id == ACT_UNDO_PROFILE ||
            item.id == ACT_RETRY_SAVE || item.id == ACT_PICK_SKIN) {
            const bool isLoad = (item.id == ACT_LOAD_PROFILE);
            const bool isClear = (item.id == ACT_CLEAR_PROFILE);
            const bool isRetry = (item.id == ACT_RETRY_SAVE);
            const bool enabledBtn = !isLoad || currentCfg_.savedProfile.valid;
            const bool highlight = (isLoad && currentCfg_.savedProfile.valid) || isRetry;
            const Gdiplus::Color warnC(255, 245, 158, 11);
            Gdiplus::SolidBrush bg(
                !enabledBtn ? pal.cardBg
                : (isRetry ? Gdiplus::Color(46, 245, 158, 11)
                   : (highlight ? (isHover ? pal.tileHover : pal.accentSoft)
                                : (isHover ? pal.tileHover : pal.tileBg))));
            Gdiplus::Pen bd(
                !enabledBtn ? pal.cardBorder
                : (isRetry ? warnC : (highlight || isHover || isFocused ? pal.accentBorder : pal.tileBorder)), 1.0f);
            FillRoundRect(g, bg, x, y, w, h, Sf(7.0f));
            DrawRoundRect(g, bd, x + 0.5f, y + 0.5f, w - 1.0f, h - 1.0f, Sf(7.0f));
            if (isClear) {
                const float cx = x + w * 0.5f;
                const float cy = y + h * 0.5f;
                const float r = Sf(3.6f);
                Gdiplus::Pen xp(isHover ? pal.textPrimary : pal.textSecondary, Sf(1.5f));
                xp.SetStartCap(Gdiplus::LineCapRound);
                xp.SetEndCap(Gdiplus::LineCapRound);
                g.DrawLine(&xp, cx - r, cy - r, cx + r, cy + r);
                g.DrawLine(&xp, cx + r, cy - r, cx - r, cy + r);
            } else {
                const wchar_t* lbl = (item.id == ACT_SAVE_PROFILE) ? fc::i18n::Tr(L"Save profile")
                                   : (item.id == ACT_LOAD_PROFILE) ? fc::i18n::Tr(L"Apply saved")
                                   : (item.id == ACT_UNDO_PROFILE) ? fc::i18n::Tr(L"Undo")
                                   : (item.id == ACT_RETRY_SAVE)   ? (configAutoSavePaused_ ? fc::i18n::Tr(L"Overwrite") : fc::i18n::Tr(L"Retry"))
                                                                   : fc::i18n::Tr(L"Change skin");
                Gdiplus::SolidBrush warnBr(warnC);
                const Gdiplus::Brush* tBr = !enabledBtn ? &brMuted : (isRetry ? &warnBr : (highlight ? &brAccent : &brPrimary));
                drawText(lbl, -1, &fSmall, Gdiplus::RectF(x + Sf(4.0f), y, w - Sf(8.0f), h), &sfCenter, tBr);
            }
            g.Restore(itemClip);
            continue;
        }
        if (item.id == ACT_TOGGLE_ADVANCED) {
            if (isHover) {
                Gdiplus::SolidBrush hov(pal.tileBg);
                FillRoundRect(g, hov, x + Sf(2.0f), y + Sf(2.0f), w - Sf(4.0f), h - Sf(4.0f), Sf(10.0f));
            }
            drawText(fc::i18n::Tr(L"Advanced tuning"), -1, &fCardTitle,
                Gdiplus::RectF(x + Sf(14.0f), y, Sf(186.0f), h), &sfLeft, &brPrimary);
            drawText(fc::i18n::Tr(L"Speed, transitions, path nodes & auto-hide"), -1, &fSmall,
                Gdiplus::RectF(x + Sf(208.0f), y, w - Sf(248.0f), h), &sfRight, &brMuted);
            // Expand/collapse chevron on the right
            const float cx = x + w - Sf(22.0f);
            const float cy = y + h * 0.5f;
            const float cw = Sf(5.0f);
            const float ch = Sf(3.2f);
            Gdiplus::Pen chev(isHover || advancedMotionOpen_ ? pal.accent : pal.textSecondary, Sf(1.8f));
            chev.SetLineCap(Gdiplus::LineCapRound, Gdiplus::LineCapRound, Gdiplus::DashCapRound);
            chev.SetLineJoin(Gdiplus::LineJoinRound);
            const std::array<Gdiplus::PointF, 3> pts = advancedMotionOpen_
                ? std::array<Gdiplus::PointF, 3>{{ { cx - cw, cy + ch * 0.5f }, { cx, cy - ch }, { cx + cw, cy + ch * 0.5f } }}
                : std::array<Gdiplus::PointF, 3>{{ { cx - cw, cy - ch * 0.5f }, { cx, cy + ch }, { cx + cw, cy - ch * 0.5f } }};
            g.DrawLines(&chev, pts.data(), 3);
            break;
        }
                if (isPrimary) {
                    Gdiplus::Color fillC = currentUIAccess_
                        ? (isHover ? pal.tileHover : pal.tileBg)
                        : (isHover ? Gdiplus::Color(255, 86, 204, 255) : pal.accent);
                    Gdiplus::SolidBrush bg(fillC);
                    FillRoundRect(g, bg, x, y, w, h, Sf(9.0f));
                    if (currentUIAccess_) {
                        Gdiplus::Pen bd(pal.tileBorder, 1.0f);
                        DrawRoundRect(g, bd, x + 0.5f, y + 0.5f, w - 1.0f, h - 1.0f, Sf(9.0f));
                    }
                    Gdiplus::SolidBrush tBr(currentUIAccess_ ? pal.textPrimary : Gdiplus::Color(255, 12, 18, 28));
                    drawText(currentUIAccess_ ? fc::i18n::Tr(L"Uninstall overlay") : fc::i18n::Tr(L"Enable overlay"), -1, &fBodyBold,
                        Gdiplus::RectF(x, y, w, h), &sfCenter, &tBr);
                } else {
                    Gdiplus::SolidBrush bg(isHover ? pal.tileHover : Gdiplus::Color(0, 0, 0, 0));
                    if (isHover) FillRoundRect(g, bg, x, y, w, h, Sf(7.0f));
                    const wchar_t* txt = L"";
                    if (item.id == ACT_RESET_DEFAULTS) txt = fc::i18n::Tr(L"Restore defaults");
                    else if (item.id == ACT_OPEN_CONFIG) txt = fc::i18n::Tr(L"Open config file");
                    else if (item.id == ACT_RESTORE_CURSOR) txt = fc::i18n::Tr(L"Restore cursors");
                    else if (item.id == ACT_CHECK_UPDATES) txt = fc::i18n::Tr(L"Check for updates");
                    Gdiplus::SolidBrush tBr(isHover ? pal.textPrimary : pal.textSecondary);
                    drawText(txt, -1, &fBody,
                        Gdiplus::RectF(x + Sf(12.0f), y, w - Sf(20.0f), h), &sfLeft, &tBr);
                }
                break;
            }

            default:
                break;
            }
            g.Restore(itemClip);
        }

        // Subtle thin scrollbar when right content exceeds current monitor-clamped viewport height
        if (contentMaxScrollY_ > 0 && !languagePopupOpen_) {
            const float trackX = static_cast<float>(W) - Sf(7.0f);
            const float trackY = Sf(8.0f);
            const float trackH = static_cast<float>(H) - Sf(16.0f);
            const float totalH = static_cast<float>(H + contentMaxScrollY_);
            const float thumbH = std::max(Sf(28.0f), trackH * (static_cast<float>(H) / std::max(totalH, 1.0f)));
            const float frac = static_cast<float>(contentScrollY_) / static_cast<float>(contentMaxScrollY_);
            const float thumbY = trackY + (trackH - thumbH) * frac;
            Gdiplus::SolidBrush trBr(pal.railDivider);
            FillRoundRect(g, trBr, trackX, trackY, Sf(4.0f), trackH, Sf(2.0f));
            Gdiplus::SolidBrush thBr(pal.textMuted);
            FillRoundRect(g, thBr, trackX, thumbY, Sf(4.0f), thumbH, Sf(2.0f));
        }

        if (languagePopupOpen_) {
            const auto options = LanguageOptions();
            const RECT popup = LanguagePopupBounds(W, H);
            const LanguagePopupMetrics m = GetLanguagePopupMetrics(Sf(1.0f));
            const RECT anchor = LanguagePopupAnchorHere(hitItems_, dpi_);
            const float popupX = static_cast<float>(popup.left);
            const float popupY = static_cast<float>(popup.top);
            const float popupW = static_cast<float>(popup.right - popup.left);
            const float popupH = static_cast<float>(popup.bottom - popup.top);
            const float radius = Sf(10.0f);
            for (int layer = 2; layer >= 1; --layer) {
                const float spread = Sf(layer * 2.0f);
                const auto alpha = static_cast<BYTE>(pal.popupShadow.GetA() / 3);
                Gdiplus::SolidBrush shadow(Gdiplus::Color(alpha, 0, 0, 0));
                FillRoundRect(g, shadow, popupX - spread * 0.5f + Sf(1.5f), popupY - spread * 0.5f + Sf(2.0f),
                              popupW + spread, popupH + spread, radius + spread * 0.5f);
            }
            Gdiplus::SolidBrush popupBr(pal.cardBg);
            FillRoundRect(g, popupBr, popupX, popupY, popupW, popupH, radius);
            Gdiplus::Pen popupPen(pal.tileBorder, static_cast<float>(m.border));
            DrawRoundRect(g, popupPen, popupX + m.border * 0.5f, popupY + m.border * 0.5f,
                          popupW - m.border, popupH - m.border, radius);

            const int contentTop = popup.top + m.pad + m.headerHeight + m.headerGap;
            const int contentHeight = LanguagePopupViewportHeight(options, W, H, anchor, m) + m.listStep;
            Gdiplus::GraphicsState clipped = g.Save();
            g.SetClip(Gdiplus::RectF(popupX, static_cast<float>(contentTop), popupW, static_cast<float>(contentHeight)),
                      Gdiplus::CombineModeReplace);
            for (size_t i = 0; i < options.size(); ++i) {
                const RECT ir = PopupVisibleRow(options, W, H, anchor, m, popup, i, languagePopupScroll_);
                if (IsRectEmpty(&ir)) continue;
                const bool selected = options[i].id == currentCfg_.language;
                const bool focused = languagePopupHover_ >= 0
                    ? static_cast<int>(i) == languagePopupHover_
                    : static_cast<int>(i) == languagePopupFocus_;
                const float rowX = static_cast<float>(ir.left);
                const float rowY = static_cast<float>(ir.top);
                const float rowW = static_cast<float>(ir.right - ir.left);
                const float rowH = static_cast<float>(ir.bottom - ir.top);
                if (selected) {
                    Gdiplus::SolidBrush rowBr(pal.tileHover);
                    FillRoundRect(g, rowBr, rowX, rowY, rowW, rowH, Sf(6.0f));
                    Gdiplus::Pen rowPen(pal.accentBorder, Sf(1.6f));
                    DrawRoundRect(g, rowPen, rowX + Sf(0.8f), rowY + Sf(0.8f),
                                  rowW - Sf(1.6f), rowH - Sf(1.6f), Sf(6.0f));
                } else if (focused) {
                    Gdiplus::SolidBrush rowBr(pal.tileBg);
                    FillRoundRect(g, rowBr, rowX, rowY, rowW, rowH, Sf(6.0f));
                    Gdiplus::Pen rowPen(pal.tileBorder, Sf(1.0f));
                    DrawRoundRect(g, rowPen, rowX + Sf(0.5f), rowY + Sf(0.5f),
                                  rowW - Sf(1.0f), rowH - Sf(1.0f), Sf(6.0f));
                }
                Gdiplus::SolidBrush textBr(selected ? pal.accent : (focused ? pal.textPrimary : pal.textSecondary));
                const float textW = rowW - m.labelInset - m.margin - m.border;
                const float textY = rowY + m.rowGap * 0.5f;
                const float textH = rowH - m.rowGap;
                const Gdiplus::RectF labelRect(rowX + m.labelInset, textY, textW, textH);
                if (!selected) {
                    drawText(options[i].label.c_str(), -1, &fBody, labelRect, &sfLeft, &textBr);
                } else {
                    Gdiplus::FontFamily family;
                    fBody.GetFamily(&family);
                    const float minimum = std::min(fBody.GetSize(), Sf(10.0f));
                    Gdiplus::StringFormat fitted;
                    fitted.SetAlignment(sfLeft.GetAlignment());
                    fitted.SetLineAlignment(sfLeft.GetLineAlignment());
                    fitted.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
                    fitted.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap | Gdiplus::StringFormatFlagsLineLimit);
                    const INT count = static_cast<INT>(wcslen(options[i].label.c_str()));
                    auto sizeToFit = [&](float pointSize, Gdiplus::RectF& measured, int& chars, int& lines) {
                        Gdiplus::Font candidate(&family, pointSize, fBody.GetStyle(), fBody.GetUnit());
                        const Gdiplus::RectF probe(0.0f, 0.0f, 16384.0f, textH);
                        g.MeasureString(options[i].label.c_str(), count, &candidate, probe, &fitted, &measured, &chars, &lines);
                        return chars >= count && measured.Width <= textW - 0.5f && measured.Height <= textH + 0.5f;
                    };
                    float pointSize = fBody.GetSize();
                    Gdiplus::RectF measured{};
                    int chars = 0, lines = 0;
                    bool fits = sizeToFit(pointSize, measured, chars, lines);
                    while (!fits && pointSize > minimum) {
                        pointSize = std::max(minimum, pointSize - 0.5f);
                        fits = sizeToFit(pointSize, measured, chars, lines);
                    }
                    Gdiplus::Font candidate(&family, fits ? pointSize : minimum, fBody.GetStyle(), fBody.GetUnit());
                    g.MeasureString(options[i].label.c_str(), count, &candidate, labelRect, &fitted, &measured, &chars, &lines);
                    if (audit) {
                        audit(options[i].label, { measured.X, measured.Y, measured.Width, measured.Height },
                              fits && chars >= count && measured.Width > 0 && measured.Height > 0 && lines <= 1);
                    }
                    g.DrawString(options[i].label.c_str(), count, &candidate, labelRect, &fitted, &textBr);
                }
                if (selected) {
                    const float checkX = rowX + rowW - m.margin - m.border - m.checkWidth;
                    const float checkMidY = rowY + rowH * 0.5f;
                    Gdiplus::PointF check[] = {
                        { checkX + Sf(3.0f), checkMidY },
                        { checkX + Sf(6.5f), checkMidY + Sf(3.5f) },
                        { checkX + Sf(12.5f), checkMidY - Sf(4.0f) }
                    };
                    Gdiplus::Pen checkPen(pal.accent, Sf(1.8f));
                    checkPen.SetLineCap(Gdiplus::LineCapRound, Gdiplus::LineCapRound, Gdiplus::DashCapRound);
                    g.DrawLines(&checkPen, check, 3);
                }
            }
            g.Restore(clipped);
            const int maxScroll = std::max(0, static_cast<int>(options.size()) * m.listStep - contentHeight);
            if (maxScroll > 0) {
                const RECT rail = { popup.right - m.scrollTrackDip, popup.top + m.pad + m.headerHeight + m.headerGap,
                                    popup.right - m.border, popup.bottom - m.pad };
                const int railHeight = rail.bottom - rail.top;
                const int thumbHeight = std::min(railHeight, LanguagePopupScrollbarHeight(options, W, H, anchor, m));
                const int thumbY = rail.top + static_cast<int>((railHeight - thumbHeight) *
                    std::clamp(languagePopupScroll_, 0, maxScroll) / std::max(1, maxScroll));
                Gdiplus::SolidBrush railBg(pal.railDivider);
                FillRoundRect(g, railBg, static_cast<float>(rail.left), static_cast<float>(rail.top),
                              static_cast<float>(rail.right - rail.left), static_cast<float>(railHeight), Sf(2.0f));
                Gdiplus::SolidBrush thumbBg(pal.textMuted);
                FillRoundRect(g, thumbBg, static_cast<float>(rail.left), static_cast<float>(thumbY),
                              static_cast<float>(rail.right - rail.left), static_cast<float>(thumbHeight), Sf(2.0f));
            }
        }
    }

    BitBlt(hdc, 0, 0, W, H, memDC, 0, 0, SRCCOPY);
    SelectObject(memDC, oldBmp);
    DeleteObject(memBmp);
    DeleteDC(memDC);
}

void SettingsUI::NotifyConfigChanged(bool saveToDisk, bool syncPreset) {
    if (syncPreset) {
        currentCfg_.SyncPresetFromValues();
    }
    ConfigManager::ClampConfig(currentCfg_);
    EnsurePreviewBitmaps();
    if (activeSliderId_ < 0) {
        RebuildLayout();
    }
    if (callbacks_.onConfigChanged) {
        callbacks_.onConfigChanged(currentCfg_, saveToDisk);
    }
    RequestRepaint();
}

void SettingsUI::PickColor(int swatchIdx) {
    COLORREF initial = RGB(220, 228, 240);
    if (swatchIdx == 0) {
        initial = ConfigManager::ParseHexToColorRef(currentCfg_.customColorHex, RGB(227, 232, 242));
    } else if (swatchIdx == 1) {
        initial = ConfigManager::ParseHexToColorRef(currentCfg_.customAccentHex, RGB(71, 163, 250));
    } else if (swatchIdx == 2) {
        initial = currentCfg_.customGlowColor2Hex.empty()
            ? RGB(244, 114, 182)
            : ConfigManager::ParseHexToColorRef(currentCfg_.customGlowColor2Hex, RGB(244, 114, 182));
    } else {
        ThemeColors t = currentCfg_.ResolveTheme();
        COLORREF fallback = RGB(
            static_cast<BYTE>(std::lround(t.trailCore.r * 255.0f)),
            static_cast<BYTE>(std::lround(t.trailCore.g * 255.0f)),
            static_cast<BYTE>(std::lround(t.trailCore.b * 255.0f)));
        initial = currentCfg_.customTrailHex.empty()
            ? fallback
            : ConfigManager::ParseHexToColorRef(currentCfg_.customTrailHex, fallback);
    }

    CHOOSECOLORW cc{};
    cc.lStructSize = sizeof(cc);
    cc.hwndOwner = hwnd_;
    cc.rgbResult = initial;
    cc.lpCustColors = customColorSlots_;
    cc.Flags = CC_FULLOPEN | CC_RGBINIT;
    if (!ChooseColorW(&cc)) return;

    std::string hex = ConfigManager::ColorRefToHex(cc.rgbResult);
    if (swatchIdx == 0) {
        currentCfg_.customColorHex = hex;
        currentCfg_.invertMode = InvertMode::Off;
        currentCfg_.realInvertCursor = false; // Explicitly picking a pointer fill color disables real-time invert
        currentCfg_.rainbowCursor = false;    // and rainbow pointer color cycling
    } else if (swatchIdx == 1) {
        currentCfg_.customAccentHex = hex;
    } else if (swatchIdx == 2) {
        currentCfg_.customGlowColor2Hex = hex;
    } else {
        currentCfg_.customTrailHex = hex;
    }

    NotifyConfigChanged(true, true);
}

bool SettingsUI::UpdateSliderFromX(int sliderId, int mouseX, bool saveToDisk) {
    if (sliderId < 0 || sliderId >= SLD_COUNT) return false;
    const HitItem* target = nullptr;
    for (const auto& it : hitItems_) {
        if (it.kind == HitKind::Slider && it.id == sliderId) {
            target = &it;
            break;
        }
    }
    if (!target) return false;

    const float trX = static_cast<float>(target->rect.left) + Sf(156.0f);
    const float trW = static_cast<float>(target->rect.right - target->rect.left) - Sf(234.0f);
    if (trW <= 4.0f) return false;

    const float frac = std::clamp((static_cast<float>(mouseX) - trX) / trW, 0.0f, 1.0f);
    const SliderSpec& spec = kSliderSpecs[sliderId];
    const ParamRange& range = SliderRange(sliderId);
    float raw = range.minVal + frac * (range.sliderMaxVal - range.minVal);
    float snapped = range.minVal + std::round((raw - range.minVal) / range.step) * range.step;
    snapped = std::clamp(snapped, range.minVal, range.sliderMaxVal);

    const float prevVal = GetSliderValue(currentCfg_, sliderId);
    const bool valueChanged = (std::abs(snapped - prevVal) > 1e-4f);
    if (!valueChanged && !saveToDisk) {
        return false; // Skip redundant notifications while dragging within the same discrete step!
    }
    if (valueChanged) {
        SetSliderValue(currentCfg_, sliderId, snapped);
        sliderDirtyPending_ = true;
    }
    if (saveToDisk) {
        sliderDirtyPending_ = false;
    }
    NotifyConfigChanged(saveToDisk, spec.affectsPreset);
    return valueChanged;
}

void SettingsUI::NudgeSlider(int sliderId, int stepDelta) {
    if (sliderId < 0 || sliderId >= SLD_COUNT || stepDelta == 0) return;
    const SliderSpec& spec = kSliderSpecs[sliderId];
    const ParamRange& range = SliderRange(sliderId);
    const float cur = GetSliderValue(currentCfg_, sliderId);
    // Wheel / arrow nudge honors the FULL legal config range [minVal, maxVal] (never truncates e.g. 590ms -> 500ms!)
    const float next = std::clamp(cur + static_cast<float>(stepDelta) * range.step, range.minVal, range.maxVal);
    if (std::abs(next - cur) <= 1e-4f) return;
    SetSliderValue(currentCfg_, sliderId, next);
    NotifyConfigChanged(true, spec.affectsPreset);
}

LRESULT CALLBACK SettingsUI::StaticInlineEditProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<SettingsUI*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!self) return DefWindowProcW(hwnd, msg, wParam, lParam);
    if (msg == WM_KEYDOWN) {
        if (wParam == VK_RETURN) {
            self->CommitSliderInlineEdit(true);
            return 0;
        }
        if (wParam == VK_ESCAPE) {
            self->CommitSliderInlineEdit(false);
            return 0;
        }
    } else if (msg == WM_KILLFOCUS) {
        self->CommitSliderInlineEdit(true);
        return 0;
    }
    WNDPROC orig = self->origEditProc_;
    return orig ? CallWindowProcW(orig, hwnd, msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

void SettingsUI::BeginSliderInlineEdit(int sliderId, const RECT& badgeRect) {
    CommitSliderInlineEdit(true);
    if (!hwnd_ || sliderId < 0 || sliderId >= SLD_COUNT) return;
    editingSliderId_ = sliderId;
    focusKind_ = HitKind::Slider;
    focusId_ = sliderId;

    const std::wstring initTxt = FormatSliderNumericOnly(currentCfg_, sliderId);
    inlineEditHwnd_ = CreateWindowExW(
        WS_EX_CLIENTEDGE,
        L"EDIT",
        initTxt.c_str(),
        WS_CHILD | WS_VISIBLE | ES_CENTER | ES_AUTOHSCROLL,
        badgeRect.left, badgeRect.top,
        badgeRect.right - badgeRect.left,
        badgeRect.bottom - badgeRect.top,
        hwnd_, nullptr, hInstance_, nullptr);
    if (!inlineEditHwnd_) {
        editingSliderId_ = -1;
        return;
    }
    if (inlineEditFont_) {
        DeleteObject(inlineEditFont_);
        inlineEditFont_ = nullptr;
    }
    inlineEditFont_ = CreateFontW(
        -std::max(11, S(11)), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        FIXED_PITCH | FF_MODERN, L"Consolas");
    if (inlineEditFont_) {
        SendMessageW(inlineEditHwnd_, WM_SETFONT, reinterpret_cast<WPARAM>(inlineEditFont_), TRUE);
    }
    SetWindowLongPtrW(inlineEditHwnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    origEditProc_ = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrW(inlineEditHwnd_, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(StaticInlineEditProc)));
    SetFocus(inlineEditHwnd_);
    SendMessageW(inlineEditHwnd_, EM_SETSEL, 0, -1);
    RequestRepaint();
}

void SettingsUI::CommitSliderInlineEdit(bool applyValue) {
    if (!inlineEditHwnd_) {
        editingSliderId_ = -1;
        return;
    }
    HWND edit = inlineEditHwnd_;
    const int sid = editingSliderId_;
    WNDPROC prevProc = origEditProc_;
    inlineEditHwnd_ = nullptr;
    editingSliderId_ = -1;
    origEditProc_ = nullptr;

    // Restore original EDIT WndProc BEFORE reading text so WM_GETTEXT reaches the real EDIT proc
    // and DestroyWindow cannot re-enter StaticInlineEditProc via WM_KILLFOCUS!
    if (prevProc) {
        SetWindowLongPtrW(edit, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(prevProc));
    }
    wchar_t buf[64]{};
    GetWindowTextW(edit, buf, 64);
    DestroyWindow(edit);

    if (applyValue && sid >= 0 && sid < SLD_COUNT) {
        wchar_t* endPtr = nullptr;
        double parsed = std::wcstod(buf, &endPtr);
        if (endPtr != buf && std::isfinite(parsed)) {
            const SliderSpec& spec = kSliderSpecs[sid];
            const ParamRange& range = SliderRange(sid);
            const float val = std::clamp(static_cast<float>(parsed), range.minVal, range.maxVal);
            SetSliderValue(currentCfg_, sid, val);
            NotifyConfigChanged(true, spec.affectsPreset);
            return;
        }
    }
    RequestRepaint();
}

bool SettingsUI::PickCustomSkinFile() {
    wchar_t fileBuf[MAX_PATH * 2]{};
    if (!currentCfg_.customSkinPath.empty()) {
        std::wstring existing = Utf8ToWide(currentCfg_.customSkinPath);
        wcsncpy_s(fileBuf, existing.c_str(), _TRUNCATE);
    }
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFilter = L"Cursor Skins (*.cur;*.ani;*.png)\0*.cur;*.ani;*.png\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = static_cast<DWORD>(std::size(fileBuf));
    ofn.lpstrTitle = fc::i18n::Tr(L"Select Cursor Skin (.cur / .ani / .png)");
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) {
        return false;
    }
    std::wstring chosen(fileBuf);
    {
        std::error_code ec;
        std::filesystem::path absPath = std::filesystem::weakly_canonical(std::filesystem::path(chosen), ec);
        if (ec || absPath.empty()) {
            absPath = std::filesystem::absolute(std::filesystem::path(chosen), ec);
        }
        if (!ec && !absPath.empty()) {
            chosen = absPath.wstring();
        }
    }
    if (!previewSkin_.LoadFromPath(chosen)) {
        return false;
    }
    currentCfg_.customSkinPath = WideToUtf8(chosen);
    previewCacheKey_.clear();
    return true;
}

bool SettingsUI::HandleHotkeyCaptureKey(WPARAM vk) {
    if (capturingHotkeyId_ < 0) return false;
    if (vk == VK_CONTROL || vk == VK_LCONTROL || vk == VK_RCONTROL ||
        vk == VK_MENU || vk == VK_LMENU || vk == VK_RMENU ||
        vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT ||
        vk == VK_LWIN || vk == VK_RWIN) {
        return false;
    }
    std::string keyName = ConfigManager::VkToHotkeyName(static_cast<UINT>(vk));
    if (keyName.empty()) return false;

    const bool ctrl  = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    const bool alt   = (GetKeyState(VK_MENU) & 0x8000) != 0;
    const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    const bool win   = ((GetKeyState(VK_LWIN) & 0x8000) != 0) || ((GetKeyState(VK_RWIN) & 0x8000) != 0);
    const bool isFn  = (vk >= VK_F1 && vk <= VK_F24);
    if (!ctrl && !alt && !shift && !win && !isFn) {
        return false;
    }

    std::string spec;
    if (ctrl)  spec += "Ctrl+";
    if (alt)   spec += "Alt+";
    if (shift) spec += "Shift+";
    if (win)   spec += "Win+";
    spec += keyName;

    UINT testMods = 0, testVk = 0;
    if (!ConfigManager::ParseHotkeySpec(spec, testMods, testVk)) {
        return false;
    }

    // Check internal duplicate against the other FluidCursor shortcut
    const std::string& otherSpec = (capturingHotkeyId_ == 0) ? currentCfg_.settingsHotkey : currentCfg_.toggleHotkey;
    UINT otherMods = 0, otherVk = 0;
    if (ConfigManager::ParseHotkeySpec(otherSpec, otherMods, otherVk) &&
        otherMods == testMods && otherVk == testVk) {
        capturingHotkeyId_ = -1;
        RequestRepaint();
        MessageBoxW(
            hwnd_,
            fc::i18n::Tr(L"This hotkey conflicts with the other FluidCursor shortcut. Please choose a different key combination."),
            fc::i18n::Tr(L"Hotkey conflict"),
            MB_OK | MB_ICONWARNING);
        return false;
    }

    // Test OS-level RegisterHotKey before accepting so conflicts with other apps never fail silently
    const int targetSlot = capturingHotkeyId_;
    if (currentCfg_.enableHotkeys && callbacks_.onTryRegisterHotkey) {
        if (!callbacks_.onTryRegisterHotkey(targetSlot == 1, spec)) {
            capturingHotkeyId_ = -1;
            RequestRepaint();
            std::wstring msg = std::wstring(fc::i18n::Tr(L"Hotkey is already in use by another application: ")) +
                               Utf8ToWide(spec) +
                               fc::i18n::Tr(L"\n\nPlease choose a different key combination.");
            MessageBoxW(hwnd_, msg.c_str(), fc::i18n::Tr(L"Hotkey conflict"), MB_OK | MB_ICONWARNING);
            return false;
        }
    }

    if (targetSlot == 0) {
        currentCfg_.toggleHotkey = spec;
    } else {
        currentCfg_.settingsHotkey = spec;
    }
    hotkeyConflict_[targetSlot] = false;
    capturingHotkeyId_ = -1;
    NotifyConfigChanged(true, false);
    return true;
}

void SettingsUI::HandleClick(const HitItem& item) {
    focusKind_ = item.kind;
    focusId_ = item.id;
    switch (item.kind) {
    case HitKind::NavTab:
        if (activeTab_ != item.id) {
            CommitSliderInlineEdit(true);
            activeTab_ = item.id;
            contentScrollY_ = 0;
            hoverIndex_ = -1;
            capturingHotkeyId_ = -1;
            previewLastDemoKey_ = -1;
            RebuildLayout();
            SyncPreviewTimer();
            RequestRepaint();
        }
        break;

    case HitKind::MasterToggle:
        currentEnabled_ = !currentEnabled_;
        if (callbacks_.onEnabledChanged) callbacks_.onEnabledChanged(currentEnabled_);
        RequestRepaint();
        break;

    case HitKind::CursorTile:
        if (item.id == static_cast<int>(CursorStyle::CustomSkin)) {
            if (currentCfg_.cursorStyle == CursorStyle::CustomSkin || currentCfg_.customSkinPath.empty()) {
                if (PickCustomSkinFile()) {
                    currentCfg_.cursorStyle = CursorStyle::CustomSkin;
                    NotifyConfigChanged(true, true);
                }
            } else {
                currentCfg_.cursorStyle = CursorStyle::CustomSkin;
                NotifyConfigChanged(true, true);
            }
            break;
        }
        currentCfg_.cursorStyle = static_cast<CursorStyle>(item.id);
        NotifyConfigChanged(true, true);
        break;

    case HitKind::ColorModeSeg:
        if (item.id == 0) {
            currentCfg_.invertMode = InvertMode::Off;
            currentCfg_.realInvertCursor = false;
            currentCfg_.rainbowCursor = false;
        } else if (item.id == 1) {
            currentCfg_.invertMode = InvertMode::Color;
            currentCfg_.realInvertCursor = true;
            currentCfg_.rainbowCursor = false;
        } else if (item.id == 2) {
            currentCfg_.invertMode = InvertMode::BW;
            currentCfg_.realInvertCursor = true;
            currentCfg_.rainbowCursor = false;
        } else {
            currentCfg_.invertMode = InvertMode::Off;
            currentCfg_.realInvertCursor = false;
            currentCfg_.rainbowCursor = true;
        }
        NotifyConfigChanged(true, true);
        break;

    case HitKind::CapsPosSeg:
        currentCfg_.capsLockIndicatorPos = static_cast<CapsLockPos>(std::clamp(item.id, 0, 2));
        NotifyConfigChanged(true, false);
        break;

    case HitKind::TrailTile:
        if (!currentCfg_.enableTrail) return; // Disabled while fluid trail is off (consistent with tray!)
        currentCfg_.trailStyle = static_cast<TrailStyle>(item.id);
        NotifyConfigChanged(true, true);
        break;

    case HitKind::ColorSwatch:
        PickColor(item.id);
        break;

    case HitKind::MorphTile:
        if (!currentCfg_.enableMorph) return; // Disabled while move morph is off
        currentCfg_.morphAnimation = (item.id == 0) ? MorphAnimStyle::Grow : MorphAnimStyle::Spin;
        NotifyConfigChanged(true, true);
        break;

    case HitKind::EngineCard:
        if (item.id == 0) {
            currentCfg_.cpuRendering = true;
            currentCfg_.gpuAcceleration = false;
        } else if (item.id == 1) {
            currentCfg_.cpuRendering = true;
            currentCfg_.gpuAcceleration = true;
        } else {
            currentCfg_.cpuRendering = false;
            currentCfg_.gpuAcceleration = true;
        }
        NotifyConfigChanged(true, false);
        break;

    case HitKind::ToggleSwitch: {
        bool affectsPreset = false;
        switch (item.id) {
        case TGL_SPEED_COLORS:
            if (!currentCfg_.enableTrail) return;
            currentCfg_.speedColors = !currentCfg_.speedColors;
            affectsPreset = true;
            break;
        case TGL_SLASH_EFFECT:
            if (!currentCfg_.enableTrail) return;
            currentCfg_.slashEffect = !currentCfg_.slashEffect;
            affectsPreset = true;
            break;
        case TGL_SPARKS:
            if (!currentCfg_.enableTrail) return;
            currentCfg_.sparkParticles = !currentCfg_.sparkParticles;
            affectsPreset = true;
            break;
        case TGL_PHYSICS_BLUR: currentCfg_.physicsMotionBlur = !currentCfg_.physicsMotionBlur; affectsPreset = true; break;
        case TGL_CLICK_PULSE:  currentCfg_.clickPulse = !currentCfg_.clickPulse; affectsPreset = true; break;
        case TGL_SHAKE_LOCATE: currentCfg_.shakeToLocate = !currentCfg_.shakeToLocate; affectsPreset = true; break;
        case TGL_HW_CURSOR:    currentCfg_.hardwareCursorMode = !currentCfg_.hardwareCursorMode; break;
        case TGL_AUTO_REMOTE:  currentCfg_.autoHardwareCursorInRemote = !currentCfg_.autoHardwareCursorInRemote; break;
        case TGL_FULLSCREEN:   currentCfg_.pauseInFullscreen = !currentCfg_.pauseInFullscreen; break;
        case TGL_EXCLUDE_CAP:  currentCfg_.excludeFromCapture = !currentCfg_.excludeFromCapture; break;
        case TGL_HOTKEYS:      currentCfg_.enableHotkeys = !currentCfg_.enableHotkeys; break;
        case TGL_HIDE_TRAY:
            currentCfg_.hideTrayIcon = !currentCfg_.hideTrayIcon;
            if (currentCfg_.hideTrayIcon && (!currentCfg_.enableHotkeys || hotkeyConflict_[0] || hotkeyConflict_[1])) {
                MessageBoxW(
                    hwnd_,
                    fc::i18n::Tr(L"Tray icon will be hidden while hotkeys are disabled or conflicted. You can run FluidCursor.exe again anytime to reopen Settings."),
                    fc::i18n::Tr(L"Hide tray icon"),
                    MB_OK | MB_ICONINFORMATION);
            }
            break;
        case TGL_CAPSLOCK_OSD: currentCfg_.capsLockIndicator = !currentCfg_.capsLockIndicator; break;
        case TGL_ENABLE_TRAIL: currentCfg_.enableTrail = !currentCfg_.enableTrail; affectsPreset = true; break;
        case TGL_ENABLE_MORPH: currentCfg_.enableMorph = !currentCfg_.enableMorph; affectsPreset = true; break;
        case TGL_BREATHING:    currentCfg_.breathingEffect = !currentCfg_.breathingEffect; affectsPreset = true; break;
        case TGL_AUTOSTART:
            currentAutoStart_ = !currentAutoStart_;
            if (callbacks_.onAutoStartChanged) callbacks_.onAutoStartChanged(currentAutoStart_);
            RequestRepaint();
            return;
        default:
            return;
        }
        NotifyConfigChanged(true, affectsPreset);
        break;
    }

    case HitKind::HotkeyPill:
        capturingHotkeyId_ = (capturingHotkeyId_ == item.id) ? -1 : item.id;
        RequestRepaint();
        break;

    case HitKind::ActionButton:
        if (item.id == ACT_LANGUAGE) {
            OpenLanguagePopup();
        } else if (item.id == ACT_SAVE_PROFILE) {
            if (currentCfg_.savedProfile.valid) {
                int ans = MessageBoxW(
                    hwnd_,
                    fc::i18n::Tr(L"Overwrite your existing saved profile with the current settings?"),
                    fc::i18n::Tr(L"Save profile"),
                    MB_YESNO | MB_ICONQUESTION);
                if (ans != IDYES) return;
            }
            undoCfg_ = currentCfg_;
            hasUndoCfg_ = true;
            currentCfg_.SaveCurrentToProfile();
            NotifyConfigChanged(true, false);
        } else if (item.id == ACT_LOAD_PROFILE) {
            if (currentCfg_.savedProfile.valid) {
                undoCfg_ = currentCfg_;
                hasUndoCfg_ = true;
                if (currentCfg_.ApplySavedProfile()) {
                    NotifyConfigChanged(true, false);
                }
            }
        } else if (item.id == ACT_CLEAR_PROFILE) {
            if (currentCfg_.savedProfile.valid) {
                undoCfg_ = currentCfg_;
                hasUndoCfg_ = true;
                currentCfg_.ClearSavedProfile();
                NotifyConfigChanged(true, false);
            }
        } else if (item.id == ACT_UNDO_PROFILE) {
            if (hasUndoCfg_) {
                AppConfig prev = undoCfg_;
                undoCfg_ = currentCfg_;
                currentCfg_ = std::move(prev);
                hasUndoCfg_ = false;
                NotifyConfigChanged(true, true);
            }
        } else if (item.id == ACT_RETRY_SAVE) {
            if (callbacks_.onRetrySave) {
                if (configAutoSavePaused_) {
                    int ans = MessageBoxW(
                        hwnd_,
                        fc::i18n::Tr(L"config.json currently has a syntax error. Overwrite it with the active valid settings?"),
                        fc::i18n::Tr(L"Overwrite config.json"),
                        MB_YESNO | MB_ICONWARNING);
                    if (ans != IDYES) return;
                }
                callbacks_.onRetrySave(configAutoSavePaused_);
            }
        } else if (item.id == ACT_PICK_SKIN) {
            if (PickCustomSkinFile()) {
                currentCfg_.cursorStyle = CursorStyle::CustomSkin;
                NotifyConfigChanged(true, true);
            }
        } else if (item.id == ACT_TOGGLE_ADVANCED) {
            advancedMotionOpen_ = !advancedMotionOpen_;
            RebuildLayout();
            RequestRepaint();
        }
        else if (item.id == ACT_RESET_DEFAULTS && callbacks_.onResetDefaults) {
            undoCfg_ = currentCfg_;
            hasUndoCfg_ = true;
            callbacks_.onResetDefaults();
        }
        else if (item.id == ACT_OPEN_CONFIG && callbacks_.onOpenConfigFile) callbacks_.onOpenConfigFile();
        else if (item.id == ACT_RESTORE_CURSOR && callbacks_.onRestoreCursors) callbacks_.onRestoreCursors();
        else if (item.id == ACT_CHECK_UPDATES && callbacks_.onCheckUpdates) callbacks_.onCheckUpdates();
        else if (item.id == ACT_UIACCESS && callbacks_.onToggleUIAccess) callbacks_.onToggleUIAccess();
        break;

    default:
        break;
    }
}

int SettingsUI::HitTestAt(int x, int y) const {
    POINT pt{ x, y };
    for (size_t i = 0; i < hitItems_.size(); ++i) {
        if (PtInRect(&hitItems_[i].rect, pt)) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

void SettingsUI::UpdateHover(int x, int y) {
    const int found = HitTestAt(x, y);
    if (found != hoverIndex_) {
        hoverIndex_ = found;
        if (activeTab_ == 0 || activeTab_ == 1) {
            StepLivePreview(1.0 / 60.0);
        }
        RequestRepaint();
    }
}

void SettingsUI::MoveKeyboardFocus(int delta) {
    if (hitItems_.empty()) return;
    int curIdx = -1;
    for (size_t i = 0; i < hitItems_.size(); ++i) {
        if (hitItems_[i].kind == focusKind_ && hitItems_[i].id == focusId_) {
            curIdx = static_cast<int>(i);
            break;
        }
    }
    const int n = static_cast<int>(hitItems_.size());
    int nextIdx = (curIdx < 0) ? (delta > 0 ? 0 : n - 1) : ((curIdx + delta) % n + n) % n;
    focusKind_ = hitItems_[static_cast<size_t>(nextIdx)].kind;
    focusId_ = hitItems_[static_cast<size_t>(nextIdx)].id;
    RequestRepaint();
}

bool SettingsUI::HandleFocusedKey(WPARAM vk) {
    if (focusKind_ == HitKind::None) return false;
    const HitItem* focused = nullptr;
    for (const auto& it : hitItems_) {
        if (it.kind == focusKind_ && it.id == focusId_) {
            focused = &it;
            break;
        }
    }
    if (!focused) return false;

    if (focused->kind == HitKind::Slider) {
        if (vk == VK_LEFT || vk == VK_DOWN) {
            NudgeSlider(focused->id, -1);
            return true;
        }
        if (vk == VK_RIGHT || vk == VK_UP) {
            NudgeSlider(focused->id, 1);
            return true;
        }
        if (vk == VK_RETURN || vk == VK_SPACE) {
            const RECT badgeRc{
                focused->rect.right - S(68), focused->rect.top + S(1),
                focused->rect.right - S(2), focused->rect.bottom - S(1)
            };
            BeginSliderInlineEdit(focused->id, badgeRc);
            return true;
        }
        return false;
    }

    if (vk == VK_LEFT || vk == VK_RIGHT) {
        // Cycle within sibling group (ColorModeSeg, CursorTile, TrailTile, EngineCard, CapsPosSeg, MorphTile)
        if (focused->kind == HitKind::ColorModeSeg || focused->kind == HitKind::CursorTile ||
            focused->kind == HitKind::TrailTile || focused->kind == HitKind::EngineCard ||
            focused->kind == HitKind::CapsPosSeg || focused->kind == HitKind::MorphTile) {
            std::vector<const HitItem*> group;
            int pos = -1;
            for (const auto& it : hitItems_) {
                if (it.kind == focused->kind) {
                    if (it.id == focused->id) pos = static_cast<int>(group.size());
                    group.push_back(&it);
                }
            }
            if (!group.empty() && pos >= 0) {
                const int dir = (vk == VK_RIGHT) ? 1 : -1;
                const int next = (pos + dir + static_cast<int>(group.size())) % static_cast<int>(group.size());
                HandleClick(*group[static_cast<size_t>(next)]);
                return true;
            }
        }
    }

    if (vk == VK_SPACE || vk == VK_RETURN) {
        HandleClick(*focused);
        return true;
    }
    return false;
}

std::vector<SettingsUI::LanguageOption> SettingsUI::LanguageOptions() const {
    std::vector<LanguageOption> options;
    options.push_back({ "auto", fc::i18n::Tr(L"System language") });
    for (const auto& id : fc::i18n::languages) {
        std::string code;
        for (wchar_t ch : id) code.push_back(static_cast<char>(ch));
        options.push_back({ code, fc::i18n::LanguageName(id) });
    }
    return options;
}

namespace {

// Visible rect intersected with the viewport, never a hidden list item's rect.
RECT VisiblePopupItem(const RECT& viewport, RECT item) {
    const bool visible = item.right > item.left && item.bottom > item.top &&
                         item.right > viewport.left && item.left < viewport.right &&
                         item.bottom > viewport.top && item.top < viewport.bottom;
    if (visible) {
        item.left = std::max(item.left, viewport.left);
        item.top = std::max(item.top, viewport.top);
        item.right = std::min(item.right, viewport.right);
        item.bottom = std::min(item.bottom, viewport.bottom);
    } else {
        item = {};
    }
    return item;
}

RECT LanguagePopupAnchorHere(const std::vector<SettingsUI::HitItem>& items, UINT dpi) {
    for (const auto& item : items) {
        if (item.kind == SettingsUI::HitKind::ActionButton && item.id == ACT_LANGUAGE) return item.rect;
    }
    // Keep the pixel rounding identical to the rail anchor at every DPI.
    const auto snap = [dpi](int x) { return MulDiv(x, static_cast<int>(dpi), 96); };
    return { snap(kLanguageAnchorDip.left), snap(kLanguageAnchorDip.top),
             snap(kLanguageAnchorDip.right), snap(kLanguageAnchorDip.bottom) };
}

LanguagePopupMetrics GetLanguagePopupMetrics(float scale) {
    const auto px = [scale](int dip) { return std::max(1, static_cast<int>(std::lround(dip * scale))); };
    const int pad = px(kLanguagePopupPadDip);
    const int headerHeight = 0;
    const int headerGap = 0;
    const int rowHeight = std::max(px(kLanguagePopupRowDip), static_cast<int>(std::ceil(12.0f * scale)));
    const int rowGap = px(kLanguagePopupGapDip);
    const int separatorHeight = px(kLanguagePopupSepHDip);
    const int margin = px(2);
    const int labelInset = px(6);
    const int checkWidth = px(14);
    const int scrollTrackDip = px(3);
    const int rightGapDip = px(6);
    return { pad, headerHeight, headerGap, rowHeight, rowGap, separatorHeight,
             rowHeight + std::max(rowGap, separatorHeight), px(1), px(6),
             margin, labelInset, checkWidth, kClientHDip - 2 * kLanguagePopupPadDip,
             kLanguagePopupWidthDip, scrollTrackDip, rightGapDip };
}

// Logical bounds are independent of the placement rule at the current DPI.
// Keep one viewport budget for paint, measurement, hit testing and wheel/key scroll.
int LanguagePopupViewport(const std::vector<SettingsUI::LanguageOption>& options, int width, int height,
                          const RECT& anchor, const LanguagePopupMetrics& m) {
    (void)width;
    (void)anchor;
    const float scale = static_cast<float>(m.pad) / static_cast<float>(kLanguagePopupPadDip);
    const int dpiHeight = std::max(m.headerHeight + m.headerGap + m.rowHeight,
                                   static_cast<int>(lround(m.viewportMaxDip * scale)) - m.shadowOffset);
    const int heightCap = std::min(std::max(0, height - m.pad * 2 - m.shadowOffset), dpiHeight);
    const int maximumByHeight = (heightCap - m.pad * 2 - m.listStep) / m.listStep;
    const int maxRows = std::min(kLanguagePopupMaxRows, std::max(0, maximumByHeight));
    const int rows = std::clamp(static_cast<int>(options.size()) - 1, 0, maxRows);
    return rows * m.listStep;
}

RECT LanguagePopupSurface(const std::vector<SettingsUI::LanguageOption>& options,
                          int width, int height, const RECT& anchor,
                          const LanguagePopupMetrics& m) {
    const int topLimit = m.pad + m.shadowOffset;
    const int smallestHeight = m.pad * 2 + m.listStep;
    const float scale = static_cast<float>(m.pad) / static_cast<float>(kLanguagePopupPadDip);
    int surfaceWidth = std::clamp(static_cast<int>(std::lround(m.surfaceMaxDip * scale)),
                                        m.checkWidth + m.labelInset + 2 * m.margin + 2 * m.pad,
                                        std::max(m.checkWidth + m.labelInset + 2 * m.margin + 2 * m.pad,
                                                 width - 2 * m.pad - m.shadowOffset));
    const int surfaceHeight = std::max(0, std::min(height - m.shadowOffset - topLimit,
        m.pad * 2 + m.listStep + LanguagePopupViewport(options, width, height, anchor, m)));
    const int gap = m.rightGapDip;
    const int centerY = anchor.top + (anchor.bottom - anchor.top) / 2;
    RECT surface{ anchor.right + gap, centerY - surfaceHeight / 2, 0, 0 };
    surface.right = surface.left + surfaceWidth;
    surface.bottom = surface.top + surfaceHeight;
    // If the right-side strip is exceptionally cramped, pull its left edge
    // toward the button rather than moving the panel to the left or crossing
    // the button. Never make a strip that cannot remain right of the button.
    const int minimumWidth = m.border * 2 + m.rowHeight + m.scrollTrackDip;
    if (surface.right > width) {
        const int maxLeft = std::max<int>(anchor.right, width - minimumWidth);
        if (maxLeft < width) {
            const LONG newLeft = std::min<LONG>(std::max<LONG>(surface.left, anchor.right), static_cast<LONG>(maxLeft));
            surface.left = newLeft;
            surfaceWidth = std::max(0, std::min({ surfaceWidth,
                                                 width - static_cast<int>(newLeft),
                                                 width - static_cast<int>(anchor.right) }));
            surface.right = newLeft + surfaceWidth;
        } else {
            const int railWidth = static_cast<int>(std::lround(kRailWDip * scale));
            const int railsSpace = std::max(0, width - railWidth);
            surfaceWidth = std::min(surfaceWidth, std::max(0, railsSpace - m.pad - m.shadowOffset));
            surface.left = static_cast<LONG>(width - m.pad - m.shadowOffset - surfaceWidth);
            surface.right = surface.left + surfaceWidth;
        }
    }
    if (surface.bottom + m.shadowOffset > height) ::OffsetRect(&surface, 0, height - m.shadowOffset - surface.bottom);
    if (surface.top < topLimit) ::OffsetRect(&surface, 0, topLimit - surface.top);
    if (surface.top + smallestHeight > height) surface.top = std::max(0, height - smallestHeight);
    if (surface.bottom > height && surface.top > 0) surface.top = std::max<int>(0, height - surface.bottom);
    return surface;
}

int LanguagePopupViewportHeight(const std::vector<SettingsUI::LanguageOption>& options, int width, int height,
                                const RECT& anchor, const LanguagePopupMetrics& m) {
    return LanguagePopupViewport(options, width, height, anchor, m);
}

int LanguagePopupScrollbarHeight(const std::vector<SettingsUI::LanguageOption>& options, int width, int height,
                                 const RECT& anchor, const LanguagePopupMetrics& m) {
    const int contentHeight = LanguagePopupViewportHeight(options, width, height, anchor, m) + m.listStep;
    const int maxScroll = std::max(0, static_cast<int>(options.size()) * m.listStep - contentHeight);
    if (maxScroll <= 0) return contentHeight;
    const int preferred = contentHeight * contentHeight / std::max(1, maxScroll);
    return std::clamp(preferred, std::min(maxScroll, 2 * m.listStep), maxScroll);
}

int ClampPopupScroll(const std::vector<SettingsUI::LanguageOption>& options, int width, int height,
                     const RECT& anchor, const LanguagePopupMetrics& m, int scrollTop) {
    const int contentHeight = LanguagePopupViewportHeight(options, width, height, anchor, m) + m.listStep;
    const int maxScroll = std::max(0, static_cast<int>(options.size()) * m.listStep - contentHeight);
    return std::clamp(scrollTop, 0, maxScroll);
}

int ScrollPopupToFocus(const std::vector<SettingsUI::LanguageOption>& options, int width, int height,
                       const RECT& anchor, const LanguagePopupMetrics& m, int focus, int scrollTop) {
    const int contentHeight = LanguagePopupViewportHeight(options, width, height, anchor, m) + m.listStep;
    const int maxScroll = std::max(0, static_cast<int>(options.size()) * m.listStep - contentHeight);
    scrollTop = std::clamp(scrollTop, 0, maxScroll);
    const int offset = std::max(0, focus) * m.listStep;
    if (offset < scrollTop) scrollTop = offset;
    if (offset + m.listStep > scrollTop + contentHeight) scrollTop = offset + m.listStep - contentHeight;
    return ClampPopupScroll(options, width, height, anchor, m, scrollTop);
}

RECT PopupVisibleRow(const std::vector<SettingsUI::LanguageOption>& options, int width, int height,
                     const RECT& anchor, const LanguagePopupMetrics& m, const RECT& surface,
                     size_t index, int scrollTop) {
    if (index >= options.size()) return {};
    const int contentTop = surface.top + m.pad + m.headerHeight + m.headerGap;
    const int contentHeight = LanguagePopupViewport(options, width, height, anchor, m) + m.listStep;
    const int offset = static_cast<int>(index) * m.listStep - scrollTop;
    const RECT viewport{ surface.left + m.pad, contentTop, surface.right - m.pad, contentTop + contentHeight };
    RECT row{ viewport.left + m.margin, contentTop + offset,
              viewport.right - m.margin, contentTop + offset + m.rowHeight };
    return VisiblePopupItem(viewport, row);
}

int PopupHitRow(const std::vector<SettingsUI::LanguageOption>& options, int width, int height,
                const RECT& anchor, const LanguagePopupMetrics& m, const RECT& surface, int scrollTop, const POINT& pt) {
    if (!PtInRect(&surface, pt)) return -1;
    for (size_t index = 0; index < options.size(); ++index) {
        const RECT row = PopupVisibleRow(options, width, height, anchor, m, surface, index, scrollTop);
        if (PtInRect(&row, pt)) {
            return static_cast<int>(index);
        }
    }
    return -1;
}

} // namespace

RECT SettingsUI::LanguagePopupBounds(int width, int height) {
    if (hitItems_.empty()) RebuildLayout();
    const RECT anchor = LanguagePopupAnchorHere(hitItems_, dpi_);
    return LanguagePopupSurface(LanguageOptions(), width, height, anchor, GetLanguagePopupMetrics(Sf(1.0f)));
}

RECT SettingsUI::LanguagePopupItemRect(int width, int height, size_t optionIndex) {
    const auto options = LanguageOptions();
    if (optionIndex >= options.size()) return {};
    if (hitItems_.empty()) RebuildLayout();
    const RECT anchor = LanguagePopupAnchorHere(hitItems_, dpi_);
    const LanguagePopupMetrics m = GetLanguagePopupMetrics(Sf(1.0f));
    return PopupVisibleRow(options, width, height, anchor, m,
                           LanguagePopupSurface(options, width, height, anchor, m), optionIndex, 0);
}

void SettingsUI::OpenLanguagePopup() {
    if (!hwnd_ || !IsWindow(hwnd_)) return;
    if (languagePopupOpen_) {
        CloseLanguagePopup();
        return;
    }
    activeSliderId_ = -1;
    pressedIndex_ = -1;
    capturingHotkeyId_ = -1;
    if (GetCapture() == hwnd_) ReleaseCapture();
    languagePopupOpen_ = true;
    languagePopupHover_ = -1;
    hoverIndex_ = -1;
    languagePopupScroll_ = 0;
    const auto options = LanguageOptions();
    languagePopupFocus_ = 0;
    for (size_t i = 0; i < options.size(); ++i) {
        if (options[i].id == currentCfg_.language) {
            languagePopupFocus_ = static_cast<int>(i);
            break;
        }
    }
    RECT client{};
    GetClientRect(hwnd_, &client);
    if (hitItems_.empty()) RebuildLayout();
    languagePopupScroll_ = ScrollPopupToFocus(options, client.right, client.bottom, LanguagePopupAnchorHere(hitItems_, dpi_),
                                               GetLanguagePopupMetrics(Sf(1.0f)), languagePopupFocus_, 0);
    RequestRepaint();
}

void SettingsUI::CloseLanguagePopup() {
    if (!languagePopupOpen_) return;
    languagePopupOpen_ = false;
    languagePopupHover_ = -1;
    if (hwnd_ && IsWindow(hwnd_) && IsWindowVisible(hwnd_)) {
        POINT pt{};
        if (GetCursorPos(&pt) && ScreenToClient(hwnd_, &pt)) {
            UpdateHover(pt.x, pt.y);
        } else {
            hoverIndex_ = -1;
        }
    }
    RequestRepaint();
}

void SettingsUI::SelectLanguageOption(size_t optionIndex) {
    const auto options = LanguageOptions();
    if (optionIndex >= options.size()) return;
    currentCfg_.language = options[optionIndex].id;
    fc::i18n::Select(currentCfg_.language);
    NotifyConfigChanged(true, false);
    const std::wstring title = std::wstring(L"FluidCursor v") + kAppVersionW + fc::i18n::Tr(L" Settings");
    SetWindowTextW(hwnd_, title.c_str());
    CloseLanguagePopup();
    hoverIndex_ = -1;
    RebuildLayout();
    RequestRepaint();
}

void SettingsUI::MoveLanguagePopupFocus(int delta) {
    const int count = static_cast<int>(LanguageOptions().size());
    if (count <= 0) return;
    languagePopupFocus_ = ((languagePopupFocus_ + delta) % count + count) % count;
    languagePopupHover_ = -1;
    if (hwnd_ && IsWindow(hwnd_) && IsWindowVisible(hwnd_)) {
        const auto options = LanguageOptions();
        RECT client{};
        GetClientRect(hwnd_, &client);
        languagePopupScroll_ = ScrollPopupToFocus(options, client.right, client.bottom, LanguagePopupAnchorHere(hitItems_, dpi_),
            GetLanguagePopupMetrics(Sf(1.0f)), languagePopupFocus_, languagePopupScroll_);
        RequestRepaint();
    }
}

LRESULT CALLBACK SettingsUI::StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    SettingsUI* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<SettingsUI*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    } else {
        self = reinterpret_cast<SettingsUI*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) return self->WndProc(hwnd, msg, wParam, lParam);
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT SettingsUI::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    // The in-window popup is modal for this window. Consume activation,
    // pointer, wheel, and dialog commands before they can reach a base control.
    if (languagePopupOpen_ && msg != WM_PAINT && msg != WM_PRINTCLIENT &&
        msg != WM_ERASEBKGND && msg != WM_NCCALCSIZE && msg != WM_NCHITTEST &&
        msg != WM_NCACTIVATE && msg != WM_ACTIVATE && msg != WM_CLOSE &&
        msg != WM_DESTROY && msg != WM_NCDESTROY) {
        POINT pt{};
        const UINT command = (msg == WM_SYSCOMMAND) ? static_cast<UINT>(wParam & 0xFFF0u)
                                                    : static_cast<UINT>(wParam);
        if (msg == WM_SYSCOMMAND) {
            if (command == SC_CLOSE) {
                CloseLanguagePopup();
                return DefWindowProcW(hwnd, msg, wParam, lParam);
            }
            return (command == SC_SIZE || command == SC_MOVE || command == SC_MINIMIZE ||
                    command == SC_MAXIMIZE || command == SC_RESTORE || command == SC_SCREENSAVE ||
                    command == SC_KEYMENU) ? 0 : DefWindowProcW(hwnd, msg, wParam, lParam);
        }
        if (msg == WM_COMMAND && LOWORD(wParam) == IDCANCEL) {
            CloseLanguagePopup();
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }
        if (msg == WM_SETFOCUS && GetCursorPos(&pt) && ScreenToClient(hwnd, &pt)) {
            RECT client{};
            GetClientRect(hwnd, &client);
            const int row = PopupHitRow(LanguageOptions(), client.right, client.bottom,
                LanguagePopupAnchorHere(hitItems_, dpi_), GetLanguagePopupMetrics(Sf(1.0f)),
                LanguagePopupBounds(client.right, client.bottom), languagePopupScroll_, pt);
            if (row != languagePopupHover_) {
                languagePopupHover_ = row;
                RequestRepaint();
            }
            return 0;
        }
        if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) {
            switch (wParam) {
            case VK_ESCAPE: if (msg == WM_KEYDOWN) CloseLanguagePopup(); break;
            case VK_UP: if (msg == WM_KEYDOWN) MoveLanguagePopupFocus(-1); break;
            case VK_DOWN: if (msg == WM_KEYDOWN) MoveLanguagePopupFocus(1); break;
            case VK_F4: {
                if (msg == WM_KEYDOWN || (GetKeyState(VK_MENU) & 0x8000) == 0) break;
                // Alt+F4 and the taskbar close command dismiss only the
                // transient picker. Focus must be delivered to this HWND.
                if (GetForegroundWindow() == hwnd || GetFocus() == hwnd) {
                    CloseLanguagePopup();
                }
                return 0;
            }
            case VK_HOME: {
                if (msg == WM_SYSKEYDOWN) break;
                const int count = static_cast<int>(LanguageOptions().size());
                if (count > 0) {
                    languagePopupFocus_ = 0;
                    languagePopupHover_ = -1;
                    RECT client{};
                    GetClientRect(hwnd, &client);
                    if (client.right > client.left && client.bottom > client.top) {
                        languagePopupScroll_ = ScrollPopupToFocus(LanguageOptions(), client.right, client.bottom,
                            LanguagePopupAnchorHere(hitItems_, dpi_), GetLanguagePopupMetrics(Sf(1.0f)), 0, languagePopupScroll_);
                    }
                    RequestRepaint();
                }
                break;
            }
            case VK_END: {
                if (msg == WM_SYSKEYDOWN) break;
                const int count = static_cast<int>(LanguageOptions().size());
                if (count > 0) {
                    languagePopupFocus_ = count - 1;
                    languagePopupHover_ = -1;
                    RECT client{};
                    GetClientRect(hwnd, &client);
                    if (client.right > client.left && client.bottom > client.top) {
                        languagePopupScroll_ = ScrollPopupToFocus(LanguageOptions(), client.right, client.bottom,
                            LanguagePopupAnchorHere(hitItems_, dpi_), GetLanguagePopupMetrics(Sf(1.0f)),
                            languagePopupFocus_, languagePopupScroll_);
                    }
                    RequestRepaint();
                }
                break;
            }
            case VK_RETURN: {
                if (msg == WM_SYSKEYDOWN) break;
                const int last = static_cast<int>(LanguageOptions().size()) - 1;
                if (!(lParam & (1LL << 30))) SelectLanguageOption(static_cast<size_t>(std::clamp(languagePopupFocus_, 0, last)));
                break;
            }
            default: break;
            }
            return 0;
        }
        if (msg == WM_SETCURSOR) {
            SetCursor(LoadCursorW(nullptr, (LOWORD(lParam) == HTCLIENT && languagePopupHover_ >= 0) ? IDC_HAND : IDC_ARROW));
            return TRUE;
        }
        RECT client{};
        GetClientRect(hwnd, &client);
        if (msg == WM_MOUSEMOVE || msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN || msg == WM_RBUTTONUP ||
            msg == WM_RBUTTONDBLCLK || msg == WM_LBUTTONDBLCLK) {
            pt = { static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)) };
        } else if (msg == WM_MOUSELEAVE) {
            if (languagePopupHover_ != -1) {
                languagePopupHover_ = -1;
                RequestRepaint();
            }
            return 0;
        } else if (msg == WM_MOUSEWHEEL) {
            if (!ScreenToClient(hwnd, &pt)) return 0;
            // Wheel stays disabled while the picker is modal; move only
            // through keyboard scrolling. Returning zero consumes it without
            // moving a range control or changing the popup scroll position.
        } else {
            if (!GetCursorPos(&pt) || !ScreenToClient(hwnd, &pt)) return 0;
        }
        const auto options = LanguageOptions();
        const RECT popup = LanguagePopupBounds(client.right, client.bottom);
        const RECT anchor = LanguagePopupAnchorHere(hitItems_, dpi_);
        const LanguagePopupMetrics m = GetLanguagePopupMetrics(Sf(1.0f));
        const int found = PopupHitRow(options, client.right, client.bottom, anchor, m, popup, languagePopupScroll_, pt);
        const bool overPopup = PtInRect(&popup, pt) != FALSE;
        if (msg == WM_MOUSEMOVE) {
            if (!trackingMouse_) {
                TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hwnd, 0 };
                TrackMouseEvent(&tme);
                trackingMouse_ = true;
            }
            if (found != languagePopupHover_) {
                languagePopupHover_ = found;
                RequestRepaint();
            }
        } else if (msg == WM_LBUTTONDOWN) {
            if (languagePopupHover_ != -1) {
                languagePopupHover_ = -1;
                RequestRepaint();
            }
            if (found >= 0) {
                SelectLanguageOption(static_cast<size_t>(found));
                return 0;
            }
            if (overPopup) return 0;
            CloseLanguagePopup();
            // Let this click activate the underlying control, not a popup
            // selection made while dismissing it.
        } else if ((msg == WM_RBUTTONDOWN || msg == WM_RBUTTONDBLCLK) && !overPopup) {
            CloseLanguagePopup();
            // Forward the right-button click that dismissed the popup.
        }
        if (msg == WM_RBUTTONUP) {
            if (overPopup) return 0;
            UINT hit = HTCAPTION;
            if (LOWORD(DefWindowProcW(hwnd, WM_NCHITTEST, 0, lParam)) == HTCLIENT) hit = HTCLIENT;
            return DefWindowProcW(hwnd, WM_NCLBUTTONUP, hit, lParam);
        }
        if (msg == WM_LBUTTONUP || msg == WM_MOUSEWHEEL || msg == WM_MOUSELEAVE || msg == WM_MOUSEMOVE ||
               msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK || msg == WM_SYSCHAR ||
               msg == WM_SYSKEYUP || msg == WM_MBUTTONDOWN || msg == WM_MBUTTONUP ||
               msg == WM_XBUTTONDOWN || msg == WM_XBUTTONUP || msg == WM_MOUSEHWHEEL ||
               msg == WM_IME_CHAR) return 0;
        if (msg == WM_KEYUP && wParam != VK_ESCAPE) return 0;
        if (msg == WM_LBUTTONDBLCLK) return 0;
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
    switch (msg) {
    case WM_GETDLGCODE:
        return DLGC_WANTALLKEYS;

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hwnd, &ps);
        Paint(hdc, &ps.rcPaint);
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_TIMER:
        if (wParam == kPreviewTimerId && !languagePopupOpen_ && (activeTab_ == 0 || activeTab_ == 1)) {
            LARGE_INTEGER freq{}, now{};
            QueryPerformanceFrequency(&freq);
            QueryPerformanceCounter(&now);
            const double nowSec = (freq.QuadPart > 0) ? (static_cast<double>(now.QuadPart) / static_cast<double>(freq.QuadPart)) : 0.0;
            const double dt = (previewLastTickSec_ > 0.0) ? (nowSec - previewLastTickSec_) : (1.0 / 60.0);
            previewLastTickSec_ = nowSec;
            StepLivePreview(dt);
            RequestPreviewRepaint();
            return 0;
        }
        break;

    case WM_PRINTCLIENT:
        if (wParam) {
            Paint(reinterpret_cast<HDC>(wParam));
            return 0;
        }
        break;

    case WM_SETCURSOR:
        if (LOWORD(lParam) == HTCLIENT) {
            SetCursor(LoadCursorW(nullptr, (hoverIndex_ >= 0 || languagePopupHover_ >= 0) ? IDC_HAND : IDC_ARROW));
            return TRUE;
        }
        break;

    case WM_MOUSEMOVE: {
        int x = static_cast<short>(LOWORD(lParam));
        int y = static_cast<short>(HIWORD(lParam));
        if (!trackingMouse_) {
            TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hwnd, 0 };
            TrackMouseEvent(&tme);
            trackingMouse_ = true;
        }
        if (activeSliderId_ >= 0) {
            UpdateSliderFromX(activeSliderId_, x, false);
            return 0;
        }
        UpdateHover(x, y);
        return 0;
    }

    case WM_MOUSELEAVE:
        trackingMouse_ = false;
        if (activeSliderId_ < 0 && hoverIndex_ != -1) {
            hoverIndex_ = -1;
            if (activeTab_ == 0 || activeTab_ == 1) {
                StepLivePreview(1.0 / 60.0);
            }
            RequestRepaint();
        }
        return 0;

    case WM_SIZE:
        minimized_ = (wParam == SIZE_MINIMIZED);
        SyncPreviewTimer();
        return 0;

    case WM_LBUTTONDOWN: {
        CommitSliderInlineEdit(true);
        int x = static_cast<short>(LOWORD(lParam));
        int y = static_cast<short>(HIWORD(lParam));
        UpdateHover(x, y);
        if (hoverIndex_ >= 0 && static_cast<size_t>(hoverIndex_) < hitItems_.size()) {
            const HitItem item = hitItems_[static_cast<size_t>(hoverIndex_)];
            if (item.kind != HitKind::HotkeyPill && capturingHotkeyId_ >= 0) {
                capturingHotkeyId_ = -1;
                RequestRepaint();
            }
            if (item.kind == HitKind::Slider) {
                focusKind_ = HitKind::Slider;
                focusId_ = item.id;
                const int trLeft = item.rect.left + S(148);
                const int trRight = item.rect.right - S(72);
                const int badgeLeft = item.rect.right - S(68);
                if (x >= badgeLeft) {
                    // Clicking the right value badge opens inline numeric editing across full config range
                    const RECT badgeRc{
                        item.rect.right - S(68), item.rect.top + S(1),
                        item.rect.right - S(2), item.rect.bottom - S(1)
                    };
                    BeginSliderInlineEdit(item.id, badgeRc);
                } else if (x >= trLeft && x <= trRight) {
                    // Only the track & thumb zone initiates dragging (clicking label just focuses!)
                    activeSliderId_ = item.id;
                    sliderDirtyPending_ = false;
                    SetCapture(hwnd);
                    UpdateSliderFromX(activeSliderId_, x, false);
                } else {
                    RequestRepaint();
                }
            } else if (item.kind == HitKind::ColorSwatch && item.id == 2 &&
                       !currentCfg_.customGlowColor2Hex.empty() &&
                       x >= item.rect.right - S(22) && y <= item.rect.top + S(20)) {
                currentCfg_.customGlowColor2Hex.clear();
                NotifyConfigChanged(true, true);
            } else {
                pressedIndex_ = hoverIndex_;
                HandleClick(item);
            }
        } else if (capturingHotkeyId_ >= 0) {
            capturingHotkeyId_ = -1;
            RequestRepaint();
        }
        return 0;
    }

    case WM_RBUTTONUP: {
        int x = static_cast<short>(LOWORD(lParam));
        int y = static_cast<short>(HIWORD(lParam));
        UpdateHover(x, y);
        if (hoverIndex_ >= 0 && static_cast<size_t>(hoverIndex_) < hitItems_.size()) {
            const HitItem& item = hitItems_[static_cast<size_t>(hoverIndex_)];
            if (item.kind == HitKind::ColorSwatch && item.id == 2 && !currentCfg_.customGlowColor2Hex.empty()) {
                currentCfg_.customGlowColor2Hex.clear();
                NotifyConfigChanged(true, true);
            }
        }
        return 0;
    }

    case WM_LBUTTONUP: {
        int x = static_cast<short>(LOWORD(lParam));
        if (activeSliderId_ >= 0) {
            int sid = activeSliderId_;
            const bool needCommit = sliderDirtyPending_;
            activeSliderId_ = -1;
            sliderDirtyPending_ = false;
            ReleaseCapture();
            if (!UpdateSliderFromX(sid, x, true) && needCommit) {
                NotifyConfigChanged(true, kSliderSpecs[sid].affectsPreset);
            }
        }
        pressedIndex_ = -1;
        return 0;
    }

    case WM_CAPTURECHANGED:
        if (activeSliderId_ >= 0) {
            int sid = activeSliderId_;
            const bool needCommit = sliderDirtyPending_;
            activeSliderId_ = -1;
            sliderDirtyPending_ = false;
            if (needCommit) {
                NotifyConfigChanged(true, kSliderSpecs[sid].affectsPreset);
            }
        }
        pressedIndex_ = -1;
        RequestRepaint();
        return 0;

    case WM_MOUSEWHEEL: {
        POINT pt{ static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)) };
        ScreenToClient(hwnd, &pt);
        const int hitIdx = HitTestAt(pt.x, pt.y);
        const int delta = GET_WHEEL_DELTA_WPARAM(wParam);
        if (hitIdx >= 0 && static_cast<size_t>(hitIdx) < hitItems_.size() &&
            hitItems_[static_cast<size_t>(hitIdx)].kind == HitKind::Slider) {
            wheelAccum_ += delta;
            const int steps = wheelAccum_ / WHEEL_DELTA;
            if (steps != 0) {
                wheelAccum_ -= steps * WHEEL_DELTA;
                NudgeSlider(hitItems_[static_cast<size_t>(hitIdx)].id, steps);
            }
            return 0;
        }
        if (contentMaxScrollY_ > 0 && pt.x >= S(kRailWDip)) {
            CommitSliderInlineEdit(true);
            const int stepPx = std::max(16, S(36));
            const int prevScroll = contentScrollY_;
            contentScrollY_ = std::clamp(contentScrollY_ - (delta * stepPx) / WHEEL_DELTA, 0, contentMaxScrollY_);
            if (contentScrollY_ != prevScroll) {
                RebuildLayout();
                RequestRepaint();
            }
            return 0;
        }
        return 0;
    }

    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        if (capturingHotkeyId_ >= 0) {
            if (wParam == VK_ESCAPE) {
                capturingHotkeyId_ = -1;
                RequestRepaint();
                return 0;
            }
            HandleHotkeyCaptureKey(wParam);
            return 0;
        }
        if (msg == WM_SYSKEYDOWN) break;
        if (wParam == VK_ESCAPE) {
            if (inlineEditHwnd_) {
                CommitSliderInlineEdit(false);
                return 0;
            }
            DestroyWindow(hwnd);
            return 0;
        }
        if (wParam == VK_TAB) {
            const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            MoveKeyboardFocus(shift ? -1 : 1);
            return 0;
        }
        if (HandleFocusedKey(wParam)) {
            return 0;
        }
        if (wParam == '1' || wParam == '2' || wParam == '3') {
            int nextTab = static_cast<int>(wParam - '1');
            if (nextTab != activeTab_) {
                CommitSliderInlineEdit(true);
                activeTab_ = nextTab;
                contentScrollY_ = 0;
                hoverIndex_ = -1;
                previewLastDemoKey_ = -1;
                RebuildLayout();
                SyncPreviewTimer();
                RequestRepaint();
            }
            return 0;
        }
        break;

    case WM_COMMAND:
        if (LOWORD(wParam) == IDCANCEL) {
            DestroyWindow(hwnd);
            return 0;
        }
        break;

    case WM_SETTINGCHANGE:
        RefreshSystemTheme();
        ApplyWindowTheme();
        RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW | RDW_FRAME);
        return 0;

    case WM_THEMECHANGED:
        ApplyWindowTheme();
        RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW | RDW_FRAME);
        return 0;

    case WM_DPICHANGED: {
        UINT newDpi = HIWORD(wParam);
        if (newDpi >= 96 && newDpi != dpi_) {
            dpi_ = newDpi;
            if (auto* prc = reinterpret_cast<const RECT*>(lParam)) {
                SetWindowPos(hwnd, nullptr, prc->left, prc->top,
                             prc->right - prc->left, prc->bottom - prc->top,
                             SWP_NOZORDER | SWP_NOACTIVATE);
            }
            EnsurePreviewBitmaps();
            livePreviewBmp_.reset();
            previewLastDemoKey_ = -1;
            RebuildLayout();
            if (languagePopupOpen_) {
                RECT client{};
                GetClientRect(hwnd, &client);
                languagePopupScroll_ = ScrollPopupToFocus(LanguageOptions(), client.right, client.bottom,
                    LanguagePopupAnchorHere(hitItems_, dpi_), GetLanguagePopupMetrics(Sf(1.0f)), languagePopupFocus_, languagePopupScroll_);
            }
            RequestRepaint();
        }
        return 0;
    }

    case WM_ACTIVATE:
        if (LOWORD(wParam) == WA_INACTIVE && languagePopupOpen_) {
            CloseLanguagePopup();
            hoverIndex_ = -1;
            RequestRepaint();
        }
        break;

    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;

    case WM_DESTROY:
        CommitSliderInlineEdit(false);
        if (previewTimerRunning_) {
            KillTimer(hwnd, kPreviewTimerId);
            previewTimerRunning_ = false;
        }
        ReleasePreviewResources();
        SetProcessWorkingSetSizeEx(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1), 0);
        activeSliderId_ = -1;
        sliderDirtyPending_ = false;
        wheelAccum_ = 0;
        hoverIndex_ = -1;
        focusKind_ = HitKind::None;
        focusId_ = -1;
        minimized_ = false;
        languagePopupOpen_ = false;
        languagePopupHover_ = -1;
        languagePopupFocus_ = 0;
        languagePopupScroll_ = 0;
        capturingHotkeyId_ = -1;
        trackingMouse_ = false;
        hwnd_ = nullptr;
        if (callbacks_.onSettingsClosed) {
            callbacks_.onSettingsClosed();
        }
        return 0;

    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace fc
