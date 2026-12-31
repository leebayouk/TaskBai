#pragma once
#include <windows.h>
#include <cstdint>
namespace taskbai {
class AppWindow {
public:
    AppWindow() = default;
    ~AppWindow();
    AppWindow(const AppWindow&) = delete;
    AppWindow& operator=(const AppWindow&) = delete;
    bool Create(HINSTANCE instance, UINT activate_msg, bool start_minimized);
    void Destroy();
    HWND Handle() const noexcept { return hwnd_; }
    bool ConsumePendingResize(uint32_t& out_width, uint32_t& out_height);
    bool IsMinimized() const noexcept;
    bool IsFocused() const noexcept { return focused_; }
    bool IsAlwaysOnTop() const noexcept { return always_on_top_; }
    void SetAlwaysOnTop(bool enabled);
    void SetDarkMode(bool dark) const;
    HINSTANCE Instance() const noexcept { return instance_; }
    void SetTitleBarHeight(int height_px) noexcept { title_bar_height_ = height_px; }
    void SetTitleBarButtonsWidth(int width_px) noexcept { title_bar_buttons_width_ = width_px; }
    void ToggleMaximize() const;
    void Minimize() const;
    void Close() const;
    bool IsMaximized() const noexcept;
private:
    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
    LRESULT HandleMessage(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
    LRESULT HandleNcHitTest(HWND hwnd, LPARAM lparam) const;
    HINSTANCE instance_ = nullptr; HWND hwnd_ = nullptr; HICON icon_big_ = nullptr; HICON icon_small_ = nullptr;
    UINT activate_msg_ = 0; uint32_t pending_width_ = 0; uint32_t pending_height_ = 0;
    bool focused_ = true; bool always_on_top_ = false; int title_bar_height_ = 38; int title_bar_buttons_width_ = 262;
};
}  // namespace taskbai
