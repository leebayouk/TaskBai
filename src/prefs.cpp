#include "prefs.hpp"

#include <windows.h>

namespace taskbai {
namespace {

constexpr const wchar_t* kPrefsSubkey = L"Software\\TaskBai";

bool ReadDword(HKEY key, const wchar_t* name, DWORD& out_val) {
    DWORD type = 0;
    DWORD size = sizeof(out_val);
    return RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<LPBYTE>(&out_val), &size) == ERROR_SUCCESS &&
           type == REG_DWORD;
}

void WriteDword(HKEY key, const wchar_t* name, DWORD val) {
    RegSetValueExW(key, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&val), sizeof(val));
}

}  // namespace

UserPrefs LoadUserPrefs() {
    UserPrefs p{};
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kPrefsSubkey, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) {
        return p;
    }

    DWORD x = 0, y = 0, w = 0, h = 0, v = 0;
    if (ReadDword(key, L"WinX", x) && ReadDword(key, L"WinY", y) &&
        ReadDword(key, L"WinW", w) && ReadDword(key, L"WinH", h)) {
        const int32_t iw = static_cast<int32_t>(w);
        const int32_t ih = static_cast<int32_t>(h);
        if (iw >= 820 && iw <= 7680 && ih >= 520 && ih <= 4320) {
            p.has_window_rect = true;
            p.win_x = static_cast<int32_t>(x);
            p.win_y = static_cast<int32_t>(y);
            p.win_w = iw;
            p.win_h = ih;
        }
    }
    if (ReadDword(key, L"WinMaximized", v)) p.win_maximized = (v != 0);
    if (ReadDword(key, L"DetailedColumns", v)) p.detailed_process_columns = (v != 0);
    if (ReadDword(key, L"LastTab", v)) p.last_tab = v;
    if (ReadDword(key, L"AccentPreset", v) && v <= 5) p.accent_preset = v;
    if (ReadDword(key, L"RowDensity", v) && v <= 2) p.row_density = v;

    // Minimize-to-tray and Windows 10 resource heat shading are always enabled by default
    p.minimize_to_tray = true;
    p.show_heat_tint = true;

    RegCloseKey(key);
    return p;
}

void SaveUserPrefs(const UserPrefs& p) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(
            HKEY_CURRENT_USER, kPrefsSubkey, 0, nullptr, REG_OPTION_NON_VOLATILE,
            KEY_SET_VALUE, nullptr, &key, nullptr
        ) != ERROR_SUCCESS) {
        return;
    }

    if (p.has_window_rect) {
        WriteDword(key, L"WinX", static_cast<DWORD>(p.win_x));
        WriteDword(key, L"WinY", static_cast<DWORD>(p.win_y));
        WriteDword(key, L"WinW", static_cast<DWORD>(p.win_w));
        WriteDword(key, L"WinH", static_cast<DWORD>(p.win_h));
    }
    WriteDword(key, L"WinMaximized", p.win_maximized ? 1u : 0u);
    WriteDword(key, L"DetailedColumns", p.detailed_process_columns ? 1u : 0u);
    WriteDword(key, L"LastTab", p.last_tab);
    WriteDword(key, L"AccentPreset", p.accent_preset);
    WriteDword(key, L"RowDensity", p.row_density);

    RegCloseKey(key);
}

}  // namespace taskbai
