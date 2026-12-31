#pragma once

#include <windows.h>

#include <string>

namespace taskbai {

inline constexpr UINT kTrayCallbackMsg = WM_APP + 42;
inline constexpr UINT kTrayCmdRestore = 40001;
inline constexpr UINT kTrayCmdTogglePin = 40002;
inline constexpr UINT kTrayCmdExit = 40003;

class TrayIcon {
public:
    TrayIcon() = default;
    ~TrayIcon();

    TrayIcon(const TrayIcon&) = delete;
    TrayIcon& operator=(const TrayIcon&) = delete;

    bool Create(HWND hwnd, HICON fallback_icon, const wchar_t* initial_tip);
    void Destroy();
    void RecreateAfterExplorerRestart();
    void UpdateLiveTelemetry(double cpu_percent, const wchar_t* tip);
    void ShowContextMenu(HWND hwnd, bool always_on_top) const;

private:
    static HICON CreateCpuMeterIcon(int fill_rows, double cpu_percent);

    HWND hwnd_ = nullptr;
    HICON fallback_icon_ = nullptr;
    HICON dynamic_icon_ = nullptr;
    int last_fill_rows_ = -1;
    int last_color_band_ = -1;
    std::wstring last_tip_;
    bool created_ = false;
};

}  // namespace taskbai
