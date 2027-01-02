#pragma once

#include "prefs.hpp"
#include "tray_icon.hpp"

#include <windows.h>

#include <cstdint>

namespace taskbai {

class AppWindow {
public:
    AppWindow() = default;
    ~AppWindow();

    AppWindow(const AppWindow&) = delete;
    AppWindow& operator=(const AppWindow&) = delete;

    bool Create(HINSTANCE instance, UINT activate_msg, bool start_minimized, const UserPrefs& prefs);
    void Destroy();

    HWND Handle() const noexcept { return hwnd_; }
    HINSTANCE Instance() const noexcept { return instance_; }
    bool ConsumePendingResize(uint32_t& out_width, uint32_t& out_height);
    bool ConsumePendingDpi(uint32_t& out_dpi);
    bool ConsumePendingTrayRestore();
    uint32_t CurrentDpi() const noexcept { return current_dpi_; }

    bool IsMinimized() const noexcept;
    bool IsHiddenToTray() const noexcept { return hidden_to_tray_; }
    bool IsFocused() const noexcept { return focused_; }
    bool IsAlwaysOnTop() const noexcept { return always_on_top_; }
    void SetAlwaysOnTop(bool enabled);
    bool IsMiniMode() const noexcept { return mini_mode_; }
    void SetMiniMode(bool enabled);
    void SetDarkMode(bool dark) const;

    void UpdateTrayTelemetry(double cpu_percent, const wchar_t* tip);
    void HideToTray();
    void RestoreFromTray();
    void CaptureGeometry(UserPrefs& out_prefs) const;

    void SetTitleBarHeight(int height_px) noexcept { title_bar_height_ = height_px; }
    void SetTitleBarButtonsWidth(int width_px) noexcept { title_bar_buttons_width_ = width_px; }
    void SetTitleBarInteractiveSpan(int left_px, int right_px) noexcept { title_interactive_left_ = left_px; title_interactive_right_ = right_px; }

    void ToggleMaximize() const;
    void Minimize();
    void Close() const;
    bool IsMaximized() const noexcept;
    bool UsesNativeDwmRounding() const noexcept { return dwm_native_round_; }

private:
    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
    LRESULT HandleMessage(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
    LRESULT HandleNcHitTest(HWND hwnd, LPARAM lparam) const;
    void SnapshotPlacement();
    void ForceForeground();

    HINSTANCE instance_ = nullptr;
    HWND hwnd_ = nullptr;
    HICON icon_big_ = nullptr;
    HICON icon_small_ = nullptr;
    TrayIcon tray_;
    UINT activate_msg_ = 0;
    UINT taskbar_created_msg_ = 0;

    WINDOWPLACEMENT last_placement_{};
    bool has_last_placement_ = false;
    uint32_t pending_width_ = 0;
    uint32_t pending_height_ = 0;
    uint32_t current_dpi_ = 96;
    uint32_t pending_dpi_ = 0;
    bool focused_ = true;
    bool always_on_top_ = false;
    bool minimize_to_tray_ = true;
    bool hidden_to_tray_ = false;
    bool dwm_native_round_ = false;
    bool pending_tray_restore_ = false;
    bool mini_mode_ = false;
    bool mini_prev_topmost_ = false;
    RECT mini_restore_rect_{};
    bool mini_restore_maximized_ = false;
    int title_bar_height_ = 40;
    int title_bar_buttons_width_ = 160;
    int title_interactive_left_ = 0;
    int title_interactive_right_ = 0;
};

}  // namespace taskbai
