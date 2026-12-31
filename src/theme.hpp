#pragma once
#include <cstdint>
namespace taskbai {
enum class ThemeMode : uint32_t { OledDark = 0, Slate = 1 };
const char* ThemeModeName(ThemeMode mode);
void ApplyImGuiTheme(ThemeMode mode, float out_clear_color[4]);
ThemeMode LoadSavedThemeMode();
void SaveThemeMode(ThemeMode mode);
}  // namespace taskbai
