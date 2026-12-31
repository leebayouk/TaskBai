#include "tray_icon.hpp"

#include <shellapi.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace taskbai {

TrayIcon::~TrayIcon() {
    Destroy();
}

HICON TrayIcon::CreateCpuMeterIcon(int fill_rows, double cpu_percent) {
    constexpr int kSize = 16;
    HDC screen_dc = GetDC(nullptr);
    HDC mem_dc = CreateCompatibleDC(screen_dc);
    if (mem_dc == nullptr) {
        if (screen_dc != nullptr) ReleaseDC(nullptr, screen_dc);
        return nullptr;
    }

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = kSize;
    bmi.bmiHeader.biHeight = -kSize;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP color_bmp = CreateDIBSection(mem_dc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    uint8_t mask_bits[kSize * 2]{};
    HBITMAP mask_bmp = CreateBitmap(kSize, kSize, 1, 1, mask_bits);
    if (color_bmp == nullptr || bits == nullptr || mask_bmp == nullptr) {
        if (color_bmp) DeleteObject(color_bmp);
        if (mask_bmp) DeleteObject(mask_bmp);
        DeleteDC(mem_dc);
        if (screen_dc) ReleaseDC(nullptr, screen_dc);
        return nullptr;
    }

    auto* px = static_cast<uint32_t*>(bits);
    // BGRA packed: 0xAARRGGBB on little-endian
    const uint32_t bg = 0xE810141Au;
    const uint32_t border = 0xFF3E4A5Eu;
    uint32_t bar_col = 0xFF2ED8E8u;  // cyan
    if (cpu_percent >= 85.0) bar_col = 0xFFE8463Eu;       // red
    else if (cpu_percent >= 60.0) bar_col = 0xFFF0B432u;  // amber

    const int clamped_rows = std::clamp(fill_rows, 0, 12);
    for (int y = 0; y < kSize; ++y) {
        for (int x = 0; x < kSize; ++x) {
            const bool is_border = (x == 0 || y == 0 || x == kSize - 1 || y == kSize - 1);
            if (is_border) {
                px[y * kSize + x] = border;
            } else if (x >= 2 && x <= kSize - 3 && y >= (kSize - 2 - clamped_rows) && y <= kSize - 3) {
                px[y * kSize + x] = bar_col;
            } else {
                px[y * kSize + x] = bg;
            }
        }
    }

    ICONINFO ii{};
    ii.fIcon = TRUE;
    ii.hbmColor = color_bmp;
    ii.hbmMask = mask_bmp;
    HICON icon = CreateIconIndirect(&ii);

    DeleteObject(color_bmp);
    DeleteObject(mask_bmp);
    DeleteDC(mem_dc);
    if (screen_dc != nullptr) ReleaseDC(nullptr, screen_dc);
    return icon;
}

bool TrayIcon::Create(HWND hwnd, HICON fallback_icon, const wchar_t* initial_tip) {
    Destroy();
    hwnd_ = hwnd;
    fallback_icon_ = fallback_icon;
    last_tip_ = initial_tip != nullptr ? initial_tip : L"TaskBai";
    last_fill_rows_ = -1;
    last_color_band_ = -1;

    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd_;
    nid.uID = 1;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = kTrayCallbackMsg;
    nid.hIcon = fallback_icon_;
    wcsncpy_s(nid.szTip, last_tip_.c_str(), _TRUNCATE);

    created_ = (Shell_NotifyIconW(NIM_ADD, &nid) != FALSE);
    return created_;
}

void TrayIcon::Destroy() {
    if (created_ && hwnd_ != nullptr) {
        NOTIFYICONDATAW nid{};
        nid.cbSize = sizeof(nid);
        nid.hWnd = hwnd_;
        nid.uID = 1;
        Shell_NotifyIconW(NIM_DELETE, &nid);
    }
    created_ = false;
    if (dynamic_icon_ != nullptr) {
        DestroyIcon(dynamic_icon_);
        dynamic_icon_ = nullptr;
    }
    last_fill_rows_ = -1;
    last_color_band_ = -1;
}

void TrayIcon::RecreateAfterExplorerRestart() {
    if (hwnd_ == nullptr || fallback_icon_ == nullptr) return;
    created_ = false;
    Create(hwnd_, fallback_icon_, last_tip_.c_str());
}

void TrayIcon::UpdateLiveTelemetry(double cpu_percent, const wchar_t* tip) {
    if (!created_ || hwnd_ == nullptr) return;

    const int fill_rows = std::clamp(static_cast<int>(std::lround((cpu_percent / 100.0) * 12.0)), 0, 12);
    const int color_band = (cpu_percent >= 85.0) ? 2 : (cpu_percent >= 60.0 ? 1 : 0);
    const bool icon_changed = (fill_rows != last_fill_rows_ || color_band != last_color_band_);
    const bool tip_changed = (tip != nullptr && last_tip_ != tip);
    if (!icon_changed && !tip_changed) return;

    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd_;
    nid.uID = 1;

    if (icon_changed) {
        HICON next_icon = CreateCpuMeterIcon(fill_rows, cpu_percent);
        if (next_icon != nullptr) {
            if (dynamic_icon_ != nullptr) DestroyIcon(dynamic_icon_);
            dynamic_icon_ = next_icon;
            last_fill_rows_ = fill_rows;
            last_color_band_ = color_band;
            nid.uFlags |= NIF_ICON;
            nid.hIcon = dynamic_icon_;
        }
    }

    if (tip_changed) {
        last_tip_ = tip;
        nid.uFlags |= NIF_TIP;
        wcsncpy_s(nid.szTip, last_tip_.c_str(), _TRUNCATE);
    }

    if (nid.uFlags != 0) {
        Shell_NotifyIconW(NIM_MODIFY, &nid);
    }
}

void TrayIcon::ShowContextMenu(HWND hwnd, bool always_on_top) const {
    HMENU menu = CreatePopupMenu();
    if (menu == nullptr) return;

    AppendMenuW(menu, MF_STRING, kTrayCmdRestore, L"Open TaskBai");
    AppendMenuW(menu, MF_STRING | (always_on_top ? MF_CHECKED : 0), kTrayCmdTogglePin, L"Always on Top");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kTrayCmdExit, L"Exit");

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, hwnd, nullptr);
    PostMessageW(hwnd, WM_NULL, 0, 0);
    DestroyMenu(menu);
}

}  // namespace taskbai
