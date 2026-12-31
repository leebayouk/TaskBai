#pragma once

#include <cstdint>

namespace taskbai {

enum class ThemeMode : uint32_t {
    OledDark = 0,
    Slate = 1,
    Light = 2
};

enum class AccentPreset : uint32_t {
    Cyan = 0,
    Blue = 1,
    Emerald = 2,
    Amber = 3,
    Rose = 4,
    Violet = 5
};

const char* ThemeModeName(ThemeMode mode);
const char* ThemeModeShortLabel(ThemeMode mode);
const char* AccentPresetName(uint32_t preset);
bool IsDarkTheme(ThemeMode mode);
ThemeMode NextThemeMode(ThemeMode mode);
void GetAccentRgba(ThemeMode mode, uint32_t accent_preset, float out_rgba[4]);
void ApplyImGuiTheme(ThemeMode mode, uint32_t accent_preset, float out_clear_color[4]);

ThemeMode LoadSavedThemeMode();
void SaveThemeMode(ThemeMode mode);

}  // namespace taskbai
