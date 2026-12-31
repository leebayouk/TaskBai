#pragma once

#include <cstdint>

namespace taskbai {

struct UserPrefs {
    bool has_window_rect = false;
    int32_t win_x = 0;
    int32_t win_y = 0;
    int32_t win_w = 1180;
    int32_t win_h = 720;
    bool win_maximized = false;

    bool minimize_to_tray = true;
    bool detailed_process_columns = false;
    uint32_t last_tab = 0;

    uint32_t accent_preset = 1;  // 1=Windows 10 Blue default
    uint32_t row_density = 1;    // 0=Compact, 1=Normal, 2=Comfortable
    bool show_heat_tint = true;
};

UserPrefs LoadUserPrefs();
void SaveUserPrefs(const UserPrefs& prefs);

}  // namespace taskbai
