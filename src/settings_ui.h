#pragma once

#include "config.h"
#include "custom_skin.h"
#include "motion_engine.h"
#include "sdf_rasterizer.h"

#include <Windows.h>
#include <array>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace Gdiplus {
class Bitmap;
class Graphics;
}

namespace fc {

struct SettingsCallbacks {
    std::function<void(const AppConfig& cfg, bool saveToDisk)> onConfigChanged;
    std::function<void(bool enabled)> onEnabledChanged;
    std::function<void()> onResetDefaults;
    std::function<void()> onOpenConfigFile;
    std::function<void()> onRestoreCursors;
    std::function<void(bool enabled)> onAutoStartChanged;
    std::function<void()> onToggleUIAccess;
    std::function<void()> onCheckUpdates;
    std::function<void()> onSettingsClosed;
    std::function<bool(bool isSettingsHotkey, const std::string& spec)> onTryRegisterHotkey;
};

class SettingsUI {
public:
    SettingsUI();
    ~SettingsUI();

    void ShowOrFocus(
        HINSTANCE hInstance,
        HICON windowIcon,
        bool enabled,
        const AppConfig& cfg,
        bool autoStart,
        bool uiAccessActive,
        const SettingsCallbacks& callbacks);

    // Sync UI when config/enabled changes externally (hotkey, tray menu, config.json hot-reload)
    void SyncFromState(bool enabled, const AppConfig& cfg, bool autoStart, bool uiAccessActive);
    void SetHotkeyConflicts(bool toggleConflict, bool settingsConflict);

    void Close();
    bool IsOpen() const { return hwnd_ != nullptr && IsWindow(hwnd_); }
    HWND Handle() const { return hwnd_; }

    enum class HitKind {
        None,
        NavTab,
        MasterToggle,
        CursorTile,
        TrailTile,
        ColorSwatch,
        MorphTile,
        ToggleSwitch,
        Slider,
        EngineCard,
        HotkeyPill,
        ActionButton
    };

    struct HitItem {
        HitKind kind = HitKind::None;
        int id = 0;
        RECT rect{};
    };
    struct LanguageOption {
        std::string id;
        std::wstring label;
    };

private:
    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    void RefreshSystemTheme();
    void ApplyWindowTheme();
    void EnsurePreviewBitmaps();
    void RebuildLayout();
    void Paint(HDC hdc, const RECT* dirtyRect = nullptr);
    // Optional measurement observer used by the off-screen layout regression test.
    struct TextBounds { float x, y, width, height; };
    using TextAudit = std::function<void(std::wstring_view, TextBounds, bool)>;
    void PaintCanvas(HDC hdc, int width, int height, const TextAudit& audit = {});
    void DrawLivePreviewStage(Gdiplus::Graphics& g, const RECT& stageRect, const TextAudit& audit,
                              const std::function<void(const wchar_t*, float, float, float, float, bool)>& drawBadge);
    void StepLivePreview(double dtSec);
    void SyncPreviewTimer();
    void ReleasePreviewResources();
    RECT LivePreviewStageRect() const;
    friend struct SettingsLayoutTest;
    void HandleClick(const HitItem& item);
    void UpdateSliderFromX(int sliderId, int mouseX, bool saveToDisk);
    void NudgeSlider(int sliderId, int stepDelta);
    void PickColor(int swatchIdx);
    bool PickCustomSkinFile();
    bool HandleHotkeyCaptureKey(WPARAM vk);
    void NotifyConfigChanged(bool saveToDisk, bool syncPreset);
    void UpdateHover(int x, int y);
    std::vector<LanguageOption> LanguageOptions() const;
    RECT LanguagePopupBounds(int width, int height);
    RECT LanguagePopupItemRect(int width, int height, size_t optionIndex);
    void OpenLanguagePopup();
    void CloseLanguagePopup();
    void SelectLanguageOption(size_t optionIndex);
    void MoveLanguagePopupFocus(int delta);
    void RequestRepaint();
    void RequestPreviewRepaint();

    int S(int dip) const;
    float Sf(float dip) const;

    HINSTANCE hInstance_ = nullptr;
    HWND hwnd_ = nullptr;
    UINT dpi_ = 96;
    ULONG_PTR gdiplusToken_ = 0;

    bool darkMode_ = true;
    int activeTab_ = 0; // 0 = 外观预设, 1 = 手感微调, 2 = 引擎与系统
    bool advancedMotionOpen_ = false; // Collapsible advanced tuning section on Tab 1
    int hoverIndex_ = -1;
    int activeSliderId_ = -1;
    int pressedIndex_ = -1;
    bool languagePopupOpen_ = false;
    int languagePopupHover_ = -1;
    int languagePopupFocus_ = 0;
    int languagePopupScroll_ = 0;
    int capturingHotkeyId_ = -1; // -1 = none, 0 = toggleHotkey, 1 = settingsHotkey
    bool hotkeyConflict_[2]{ false, false };
    bool trackingMouse_ = false;
    bool previewTimerRunning_ = false;

    // Live 60 FPS animated effect preview engine
    MotionEngine previewMotion_;
    MotionSnapshot previewSnap_;
    double previewClockSec_ = 1.35;
    double previewDemoElapsed_ = 1.35;
    double previewLastTickSec_ = 0.0;
    int previewLastDemoKey_ = -1;
    bool previewPrevDown_ = false;
    std::unique_ptr<Gdiplus::Bitmap> livePreviewBmp_;
    BackdropSnapshot previewSplitBackdrop_;
    int previewBackdropW_ = 0;
    int previewBackdropH_ = 0;
    bool previewBackdropSplit_ = false;

    SettingsCallbacks callbacks_{};
    AppConfig currentCfg_{};
    bool currentEnabled_ = true;
    bool currentAutoStart_ = false;
    bool currentUIAccess_ = false;
    COLORREF customColorSlots_[16]{};

    std::vector<HitItem> hitItems_;

    // Live SDF-rendered preview bitmaps (guaranteed 100% pixel-identical to screen cursor & trail)
    SdfRasterizer previewRast_;
    CustomSkinManager previewSkin_;
    std::array<std::unique_ptr<Gdiplus::Bitmap>, 6> cursorPreviews_;
    std::unique_ptr<Gdiplus::Bitmap> customSkinPreview_;
    std::array<std::unique_ptr<Gdiplus::Bitmap>, 5> trailPreviews_;
    std::string previewCacheKey_;
};

} // namespace fc
