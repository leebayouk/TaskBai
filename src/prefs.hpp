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

    bool minimize_to_tray = false;
    bool detailed_process_columns = false;
    uint32_t last_tab = 0;

    // Custom UI tweaks
    uint32_t accent_preset = 0;     // 0=Cyan, 1=Blue, 2=Emerald, 3=Amber, 4=Rose, 5=Violet
    uint32_t row_density = 1;       // 0=Compact, 1=Normal, 2=Comfortable
    uint32_t ui_scale_pct = 100;    // 90, 100, 110, 120
    uint32_t window_opacity_pct = 100;  // 80..100
    bool show_heat_tint = true;
};

UserPrefs LoadUserPrefs();
void SaveUserPrefs(const UserPrefs& prefs);

}  // namespace taskbai
