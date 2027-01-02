#pragma once

#include <cstdint>

namespace taskbai {

struct UserPrefs {
    bool has_window_rect = false;
    int32_t win_x = 0;
    int32_t win_y = 0;
    int32_t win_w = 1260;
    int32_t win_h = 760;
    bool win_maximized = false;

    bool minimize_to_tray = true;
    bool detailed_process_columns = false;
    bool show_heat_tint = true;
    bool reset_to_dashboard_on_tray_restore = true;
    uint32_t refresh_interval_ms = 1000;
};

UserPrefs LoadUserPrefs();
void SaveUserPrefs(const UserPrefs& prefs);

}  // namespace taskbai
