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
    uint32_t CurrentDpi() const noexcept { return current_dpi_; }

    bool IsMinimized() const noexcept;
    bool IsHiddenToTray() const noexcept { return hidden_to_tray_; }
    bool IsFocused() const noexcept { return focused_; }
    bool IsAlwaysOnTop() const noexcept { return always_on_top_; }
    void SetAlwaysOnTop(bool enabled);
    void SetDarkMode(bool dark) const;
    void SetOpacityPercent(uint32_t pct) const;

    void SetMinimizeToTray(bool enabled) noexcept { minimize_to_tray_ = enabled; }
    bool MinimizeToTray() const noexcept { return minimize_to_tray_; }
    void UpdateTrayTelemetry(double cpu_percent, const wchar_t* tip);
    void HideToTray();
    void RestoreFromTray();
    void CaptureGeometry(UserPrefs& out_prefs) const;

    void SetTitleBarHeight(int height_px) noexcept { title_bar_height_ = height_px; }
    void SetTitleBarButtonsWidth(int width_px) noexcept { title_bar_buttons_width_ = width_px; }

    void ToggleMaximize() const;
    void Minimize();
    void Close() const;
    bool IsMaximized() const noexcept;
    bool UsesNativeDwmRounding() const noexcept { return dwm_native_round_; }

private:
    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
    LRESULT HandleMessage(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
    LRESULT HandleNcHitTest(HWND hwnd, LPARAM lparam) const;

    HINSTANCE instance_ = nullptr;
    HWND hwnd_ = nullptr;
    HICON icon_big_ = nullptr;
    HICON icon_small_ = nullptr;
    TrayIcon tray_;
    UINT activate_msg_ = 0;
    UINT taskbar_created_msg_ = 0;

    uint32_t pending_width_ = 0;
    uint32_t pending_height_ = 0;
    uint32_t current_dpi_ = 96;
    uint32_t pending_dpi_ = 0;
    bool focused_ = true;
    bool always_on_top_ = false;
    bool minimize_to_tray_ = false;
    bool hidden_to_tray_ = false;
    bool dwm_native_round_ = false;
    int title_bar_height_ = 42;
    int title_bar_buttons_width_ = 280;
};

}  // namespace taskbai
