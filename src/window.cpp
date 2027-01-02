#include "window.hpp"
#include "resource.h"
#include "single_instance.hpp"
#include <dwmapi.h>
#include <windowsx.h>
#include <algorithm>
#undef IsMinimized
#undef IsMaximized
#include "imgui_impl_win32.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace taskbai {
namespace {
constexpr int kDefaultWidth = 1260;
constexpr int kDefaultHeight = 760;
constexpr int kMinWidth = 1080;
constexpr int kMinHeight = 680;
constexpr int kResizeBorder = 6;

void UpdateRoundedRegion(HWND hwnd) {
    if (hwnd == nullptr) return;
    if (IsZoomed(hwnd)) {
        SetWindowRgn(hwnd, nullptr, TRUE);
        return;
    }
    RECT rc{};
    if (!GetWindowRect(hwnd, &rc)) return;
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    if (w > 0 && h > 0) {
        HRGN rgn = CreateRoundRectRgn(0, 0, w + 1, h + 1, 16, 16);
        if (rgn != nullptr && SetWindowRgn(hwnd, rgn, TRUE) == 0) {
            DeleteObject(rgn);
        }
    }
}

bool ApplyDwmPreferences(HWND hwnd) {
    const BOOL dark_mode = TRUE;
    DwmSetWindowAttribute(hwnd, 20, &dark_mode, sizeof(dark_mode));
    const DWORD corner_pref = 2;  // DWMWCP_ROUND on Windows 11
    return SUCCEEDED(DwmSetWindowAttribute(hwnd, 33, &corner_pref, sizeof(corner_pref)));
}

uint32_t QueryWindowDpi(HWND hwnd) {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32 != nullptr) {
        using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
        auto fn = reinterpret_cast<GetDpiForWindowFn>(GetProcAddress(user32, "GetDpiForWindow"));
        if (fn != nullptr) {
            const UINT dpi = fn(hwnd);
            if (dpi >= 72 && dpi <= 480) return dpi;
        }
    }
    return 96;
}
}  // namespace

AppWindow::~AppWindow() { Destroy(); }

bool AppWindow::Create(HINSTANCE instance, UINT activate_msg, bool start_minimized, const UserPrefs& prefs) {
    instance_ = instance;
    activate_msg_ = activate_msg;
    minimize_to_tray_ = prefs.minimize_to_tray;
    taskbar_created_msg_ = RegisterWindowMessageW(L"TaskbarCreated");

    icon_big_ = static_cast<HICON>(LoadImageW(
        instance_, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON,
        GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR));
    icon_small_ = static_cast<HICON>(LoadImageW(
        instance_, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_CLASSDC | CS_DBLCLKS;
    wc.lpfnWndProc = &AppWindow::StaticWndProc;
    wc.hInstance = instance_;
    wc.hIcon = icon_big_;
    wc.hIconSm = icon_small_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kWindowClassName;
    if (RegisterClassExW(&wc) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;

    int win_w = kDefaultWidth;
    int win_h = kDefaultHeight;
    int pos_x = (GetSystemMetrics(SM_CXSCREEN) - win_w) / 2;
    int pos_y = (GetSystemMetrics(SM_CYSCREEN) - win_h) / 2;

    if (prefs.has_window_rect) {
        RECT candidate{prefs.win_x, prefs.win_y, prefs.win_x + prefs.win_w, prefs.win_y + prefs.win_h};
        if (MonitorFromRect(&candidate, MONITOR_DEFAULTTONULL) != nullptr) {
            pos_x = prefs.win_x;
            pos_y = prefs.win_y;
            win_w = std::max(prefs.win_w, kMinWidth);
            win_h = std::max(prefs.win_h, kMinHeight);
        }
    }

    const DWORD style = WS_POPUP | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU;
    hwnd_ = CreateWindowExW(
        WS_EX_APPWINDOW, kWindowClassName, L"TaskBai", style,
        pos_x, pos_y, win_w, win_h, nullptr, nullptr, instance_, this);
    if (hwnd_ == nullptr) return false;

    current_dpi_ = QueryWindowDpi(hwnd_);

    if (icon_big_ != nullptr) SendMessageW(hwnd_, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(icon_big_));
    if (icon_small_ != nullptr) SendMessageW(hwnd_, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(icon_small_));

    dwm_native_round_ = ApplyDwmPreferences(hwnd_);
    SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
    if (!dwm_native_round_) UpdateRoundedRegion(hwnd_);

    // Allow non-elevated launches (e.g. Ctrl+Shift+Esc) to wake an elevated TaskBai instance across UIPI
    if (activate_msg_ != 0) {
        ChangeWindowMessageFilterEx(hwnd_, activate_msg_, MSGFLT_ALLOW, nullptr);
    }
    if (taskbar_created_msg_ != 0) {
        ChangeWindowMessageFilterEx(hwnd_, taskbar_created_msg_, MSGFLT_ALLOW, nullptr);
    }

    if (icon_small_ != nullptr) {
        tray_.Create(hwnd_, icon_small_, L"TaskBai");
    }

    if (start_minimized) {
        if (minimize_to_tray_) HideToTray();
        else ShowWindow(hwnd_, SW_SHOWMINIMIZED);
    } else {
        ShowWindow(hwnd_, prefs.win_maximized ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL);
        ForceForeground();
    }
    UpdateWindow(hwnd_);
    SnapshotPlacement();
    return true;
}

void AppWindow::Destroy() {
    tray_.Destroy();
    if (hwnd_ != nullptr) {
        SnapshotPlacement();
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    if (instance_ != nullptr) { UnregisterClassW(kWindowClassName, instance_); instance_ = nullptr; }
    if (icon_big_ != nullptr) { DestroyIcon(icon_big_); icon_big_ = nullptr; }
    if (icon_small_ != nullptr) { DestroyIcon(icon_small_); icon_small_ = nullptr; }
}

void AppWindow::SetDarkMode(bool dark) const {
    if (hwnd_ != nullptr) {
        const BOOL val = dark ? TRUE : FALSE;
        DwmSetWindowAttribute(hwnd_, 20, &val, sizeof(val));
    }
}

void AppWindow::SetAlwaysOnTop(bool enabled) {
    always_on_top_ = enabled;
    if (hwnd_ != nullptr) {
        SetWindowPos(hwnd_, enabled ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
}

void AppWindow::UpdateTrayTelemetry(double cpu_percent, const wchar_t* tip) {
    tray_.UpdateLiveTelemetry(cpu_percent, tip);
}

void AppWindow::HideToTray() {
    if (hwnd_ == nullptr) return;
    SnapshotPlacement();
    hidden_to_tray_ = true;
    ShowWindow(hwnd_, SW_HIDE);
}

void AppWindow::ForceForeground() {
    if (hwnd_ == nullptr || !IsWindow(hwnd_)) return;
    if (SetForegroundWindow(hwnd_) && GetForegroundWindow() == hwnd_) {
        BringWindowToTop(hwnd_);
        return;
    }

    HWND fg = GetForegroundWindow();
    const DWORD cur_tid = GetCurrentThreadId();
    const DWORD fg_tid = (fg != nullptr) ? GetWindowThreadProcessId(fg, nullptr) : 0;

    bool attached = false;
    if (fg_tid != 0 && fg_tid != cur_tid) {
        attached = (AttachThreadInput(fg_tid, cur_tid, TRUE) != FALSE);
    }

    BringWindowToTop(hwnd_);
    SetForegroundWindow(hwnd_);
    SetActiveWindow(hwnd_);

    if (attached) {
        AttachThreadInput(fg_tid, cur_tid, FALSE);
    }

    // Final z-order fallback if Windows still kept another window above us
    if (GetForegroundWindow() != hwnd_ && !always_on_top_) {
        SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
        SetWindowPos(hwnd_, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
        SetForegroundWindow(hwnd_);
    }
}

void AppWindow::RestoreFromTray() {
    if (hwnd_ == nullptr) return;
    const bool was_hidden = hidden_to_tray_ || (IsIconic(hwnd_) != FALSE);
    hidden_to_tray_ = false;
    if (was_hidden) pending_tray_restore_ = true;
    if (IsIconic(hwnd_)) {
        ShowWindow(hwnd_, SW_RESTORE);
    } else if (!mini_mode_ && has_last_placement_ && last_placement_.showCmd == SW_SHOWMAXIMIZED) {
        ShowWindow(hwnd_, SW_SHOWMAXIMIZED);
    } else {
        ShowWindow(hwnd_, SW_SHOW);
    }
    ForceForeground();
}

bool AppWindow::ConsumePendingTrayRestore() {
    if (!pending_tray_restore_) return false;
    pending_tray_restore_ = false;
    return true;
}

void AppWindow::SetMiniMode(bool enabled) {
    if (hwnd_ == nullptr || mini_mode_ == enabled) return;
    mini_mode_ = enabled;
    const int dpi = static_cast<int>(current_dpi_ >= 72 ? current_dpi_ : 96u);
    if (enabled) {
        mini_prev_topmost_ = always_on_top_;
        mini_restore_maximized_ = IsMaximized();
        if (mini_restore_maximized_) ShowWindow(hwnd_, SW_RESTORE);
        GetWindowRect(hwnd_, &mini_restore_rect_);
        const int w = MulDiv(420, dpi, 96);
        const int h = MulDiv(44, dpi, 96);
        SetAlwaysOnTop(true);
        SetWindowPos(hwnd_, HWND_TOPMOST, mini_restore_rect_.left, mini_restore_rect_.top, w, h, SWP_SHOWWINDOW);
    } else {
        SetAlwaysOnTop(mini_prev_topmost_);
        const int rw = std::max(kMinWidth, static_cast<int>(mini_restore_rect_.right - mini_restore_rect_.left));
        const int rh = std::max(kMinHeight, static_cast<int>(mini_restore_rect_.bottom - mini_restore_rect_.top));
        SetWindowPos(hwnd_, mini_prev_topmost_ ? HWND_TOPMOST : HWND_NOTOPMOST,
                     mini_restore_rect_.left, mini_restore_rect_.top, rw, rh, SWP_SHOWWINDOW);
        if (mini_restore_maximized_) ShowWindow(hwnd_, SW_SHOWMAXIMIZED);
    }
}

void AppWindow::SnapshotPlacement() {
    if (hwnd_ == nullptr || !IsWindow(hwnd_) || mini_mode_) return;
    WINDOWPLACEMENT wp{};
    wp.length = sizeof(wp);
    if (GetWindowPlacement(hwnd_, &wp)) {
        last_placement_ = wp;
        has_last_placement_ = true;
    }
}

void AppWindow::CaptureGeometry(UserPrefs& out_prefs) const {
    WINDOWPLACEMENT wp{};
    wp.length = sizeof(wp);
    bool valid = false;
    if (!mini_mode_ && hwnd_ != nullptr && IsWindow(hwnd_) && GetWindowPlacement(hwnd_, &wp)) {
        valid = true;
    } else if (has_last_placement_) {
        wp = last_placement_;
        valid = true;
    } else if (mini_mode_ && (mini_restore_rect_.right - mini_restore_rect_.left) >= kMinWidth) {
        out_prefs.has_window_rect = true;
        out_prefs.win_x = mini_restore_rect_.left;
        out_prefs.win_y = mini_restore_rect_.top;
        out_prefs.win_w = mini_restore_rect_.right - mini_restore_rect_.left;
        out_prefs.win_h = mini_restore_rect_.bottom - mini_restore_rect_.top;
        out_prefs.win_maximized = mini_restore_maximized_;
        return;
    }
    if (valid) {
        out_prefs.has_window_rect = true;
        out_prefs.win_x = wp.rcNormalPosition.left;
        out_prefs.win_y = wp.rcNormalPosition.top;
        out_prefs.win_w = wp.rcNormalPosition.right - wp.rcNormalPosition.left;
        out_prefs.win_h = wp.rcNormalPosition.bottom - wp.rcNormalPosition.top;
        out_prefs.win_maximized = (wp.showCmd == SW_SHOWMAXIMIZED);
    }
}

bool AppWindow::ConsumePendingResize(uint32_t& out_width, uint32_t& out_height) {
    if (pending_width_ == 0 || pending_height_ == 0) return false;
    out_width = pending_width_;
    out_height = pending_height_;
    pending_width_ = 0;
    pending_height_ = 0;
    return true;
}

bool AppWindow::ConsumePendingDpi(uint32_t& out_dpi) {
    if (pending_dpi_ == 0) return false;
    out_dpi = pending_dpi_;
    pending_dpi_ = 0;
    return true;
}

bool AppWindow::IsMinimized() const noexcept {
    return hidden_to_tray_ || (hwnd_ != nullptr && IsIconic(hwnd_) != FALSE);
}

bool AppWindow::IsMaximized() const noexcept { return hwnd_ != nullptr && IsZoomed(hwnd_) != FALSE; }
void AppWindow::ToggleMaximize() const { if (hwnd_ != nullptr) ShowWindow(hwnd_, IsMaximized() ? SW_RESTORE : SW_MAXIMIZE); }

void AppWindow::Minimize() {
    if (hwnd_ == nullptr) return;
    if (minimize_to_tray_) HideToTray();
    else ShowWindow(hwnd_, SW_MINIMIZE);
}

void AppWindow::Close() const { if (hwnd_ != nullptr) PostMessageW(hwnd_, WM_CLOSE, 0, 0); }

LRESULT CALLBACK AppWindow::StaticWndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    AppWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        self = static_cast<AppWindow*>(reinterpret_cast<const CREATESTRUCTW*>(lparam)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<AppWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    return self ? self->HandleMessage(hwnd, msg, wparam, lparam) : DefWindowProcW(hwnd, msg, wparam, lparam);
}

LRESULT AppWindow::HandleMessage(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    if (activate_msg_ != 0 && msg == activate_msg_) {
        RestoreFromTray();
        return 0;
    }
    if (taskbar_created_msg_ != 0 && msg == taskbar_created_msg_) {
        tray_.RecreateAfterExplorerRestart();
        return 0;
    }
    if (msg == kTrayCallbackMsg) {
        if (lparam == WM_LBUTTONUP || lparam == WM_LBUTTONDBLCLK) RestoreFromTray();
        else if (lparam == WM_RBUTTONUP) tray_.ShowContextMenu(hwnd, always_on_top_);
        return 0;
    }
    if (msg == WM_COMMAND) {
        switch (LOWORD(wparam)) {
            case kTrayCmdRestore:   RestoreFromTray(); return 0;
            case kTrayCmdTogglePin: SetAlwaysOnTop(!always_on_top_); return 0;
            case kTrayCmdExit:      PostMessageW(hwnd, WM_CLOSE, 0, 0); return 0;
            default: break;
        }
    }

    if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wparam, lparam)) {
        return 1;
    }

    switch (msg) {
        case WM_DPICHANGED: {
            const uint32_t new_dpi = HIWORD(wparam);
            if (new_dpi >= 72 && new_dpi <= 480) {
                current_dpi_ = new_dpi;
                pending_dpi_ = new_dpi;
            }
            const auto* suggested = reinterpret_cast<const RECT*>(lparam);
            if (suggested != nullptr) {
                SetWindowPos(
                    hwnd, nullptr,
                    suggested->left, suggested->top,
                    suggested->right - suggested->left,
                    suggested->bottom - suggested->top,
                    SWP_NOZORDER | SWP_NOACTIVATE
                );
            }
            return 0;
        }

        case WM_NCCALCSIZE:
            if (wparam == TRUE) {
                if (IsZoomed(hwnd)) {
                    auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(lparam);
                    HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
                    MONITORINFO mi{};
                    mi.cbSize = sizeof(mi);
                    if (GetMonitorInfoW(mon, &mi)) params->rgrc[0] = mi.rcWork;
                }
                return 0;
            }
            break;

        case WM_NCHITTEST:
            return HandleNcHitTest(hwnd, lparam);

        case WM_GETMINMAXINFO: {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lparam);
            const int dpi = static_cast<int>(current_dpi_ >= 72 ? current_dpi_ : 96u);
            int min_w = MulDiv(mini_mode_ ? 340 : kMinWidth, dpi, 96);
            int min_h = MulDiv(mini_mode_ ? 40 : kMinHeight, dpi, 96);
            HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
            MONITORINFO mi{};
            mi.cbSize = sizeof(mi);
            if (GetMonitorInfoW(mon, &mi)) {
                const int work_w = mi.rcWork.right - mi.rcWork.left;
                const int work_h = mi.rcWork.bottom - mi.rcWork.top;
                mmi->ptMaxPosition.x = mi.rcWork.left - mi.rcMonitor.left;
                mmi->ptMaxPosition.y = mi.rcWork.top - mi.rcMonitor.top;
                mmi->ptMaxSize.x = work_w;
                mmi->ptMaxSize.y = work_h;
                min_w = std::min(min_w, std::max(640, work_w));
                min_h = std::min(min_h, std::max(480, work_h));
            }
            mmi->ptMinTrackSize.x = min_w;
            mmi->ptMinTrackSize.y = min_h;
            return 0;
        }

        case WM_SIZE:
            if (wparam == SIZE_MINIMIZED && minimize_to_tray_) {
                HideToTray();
                return 0;
            }
            if (wparam != SIZE_MINIMIZED) {
                pending_width_ = LOWORD(lparam);
                pending_height_ = HIWORD(lparam);
                if (!dwm_native_round_) UpdateRoundedRegion(hwnd);
                SnapshotPlacement();
            }
            return 0;

        case WM_CLOSE:
            SnapshotPlacement();
            break;

        case WM_SETFOCUS: focused_ = true; return 0;
        case WM_KILLFOCUS: focused_ = false; return 0;
        case WM_SYSCOMMAND: if ((wparam & 0xfff0) == SC_KEYMENU) return 0; break;
        case WM_DESTROY:
            SnapshotPlacement();
            tray_.Destroy();
            PostQuitMessage(0);
            return 0;
        case WM_NCDESTROY:
            hwnd_ = nullptr;
            break;
        default: break;
    }

    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

LRESULT AppWindow::HandleNcHitTest(HWND hwnd, LPARAM lparam) const {
    POINT pt{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
    RECT rc{};
    GetWindowRect(hwnd, &rc);
    if (!IsMaximized()) {
        const bool l = pt.x >= rc.left && pt.x < rc.left + kResizeBorder;
        const bool r = pt.x < rc.right && pt.x >= rc.right - kResizeBorder;
        const bool t = pt.y >= rc.top && pt.y < rc.top + kResizeBorder;
        const bool b = pt.y < rc.bottom && pt.y >= rc.bottom - kResizeBorder;
        if (t && l) return HTTOPLEFT;
        if (t && r) return HTTOPRIGHT;
        if (b && l) return HTBOTTOMLEFT;
        if (b && r) return HTBOTTOMRIGHT;
        if (l) return HTLEFT;
        if (r) return HTRIGHT;
        if (t) return HTTOP;
        if (b) return HTBOTTOM;
    }
    const int rel_y = pt.y - rc.top;
    const int rel_x = pt.x - rc.left;
    const int width = rc.right - rc.left;
    if (rel_y >= 0 && rel_y < title_bar_height_ && rel_x < (width - title_bar_buttons_width_)) {
        if (title_interactive_right_ > title_interactive_left_ &&
            rel_x >= title_interactive_left_ && rel_x <= title_interactive_right_) {
            return HTCLIENT;
        }
        return HTCAPTION;
    }
    return HTCLIENT;
}
}  // namespace taskbai
