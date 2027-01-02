#pragma once

#include "gpu_monitor.hpp"
#include "icon_cache.hpp"
#include "nt_snapshot.hpp"
#include "process_utils.hpp"
#include "theme.hpp"
#include "imgui.h"

#include <d3d11.h>

#include <cstdint>
#include <span>
#include <string>

namespace taskbai {

struct PriorityOption {
    const char* label;
    uint32_t value;
};

inline constexpr PriorityOption kPriorityOptions[] = {
    {"Idle", kPriorityIdle},
    {"Below Normal", kPriorityBelowNormal},
    {"Normal", kPriorityNormal},
    {"Above Normal", kPriorityAboveNormal},
    {"High", kPriorityHigh},
    {"Realtime", kPriorityRealtime},
};

enum class NavIcon {
    Hamburger,
    Dashboard,
    Processes,
    Performance,
    Cpu,
    Memory,
    Disk,
    Network,
    Gpu,
    Tools,
    Hardware,
    Services,
    Startup,
    Settings,
    Search
};

enum class WinCtrlIcon { Minimize, Maximize, Restore, Close, MiniMode };

struct LoadedFonts {
    ImFont* regular = nullptr;
    ImFont* bold = nullptr;
    ImFont* hero = nullptr;
};

ImTextureID ToImGuiTex(ID3D11ShaderResourceView* srv);
void DrawIconRef(const IconRef& icon, float size_px);
ImVec4 AccentImVec4(ThemeMode mode);
void RightAlignedText(const char* text);
void DrawStatusPill(const char* text, const ImVec4& bg_col, const ImVec4& text_col);
void DrawFixedBadge(const char* text, float fixed_w, float fixed_h, const ImVec4& bg_col, const ImVec4& text_col);
void DrawAlignedTableHeader(const char* id, const char* label, int align);
void DrawKeyValueRow(const char* label, const std::string& value);
ImU32 Win10MetricCellBg(ThemeMode mode, double intensity_0_to_1, bool is_group_row);
std::string FormatGpuSensorLine(const GpuLiveMetrics& gpu);
void DrawChevronIcon(const ImVec2& center, bool expanded, ImU32 color);
void DrawNavIcon(NavIcon icon, const ImVec2& c, ImU32 col);
bool DrawWindowControlButton(const char* id, WinCtrlIcon icon, float w, float h, bool light_theme);
void DrawDonutRing(const ImVec2& center, float radius, float thickness, float fraction, const ImVec4& fg, bool light_theme);
bool DrawToggleSwitch(const char* id, bool value, const ImVec4& accent, bool light_theme);
void DrawMiniSparkline(std::span<const float> values, float max_val, const ImVec2& p0, const ImVec2& p1, const ImVec4& line_col, bool light_theme);
void DrawSmoothAreaChart(
    const char* id,
    std::span<const float> values,
    float max_val,
    const ImVec4& line_col,
    bool light_theme,
    float height,
    const char* unit_suffix = "%",
    uint32_t interval_ms = 1000u
);
void DrawDualSparklineCard(
    const char* id,
    std::span<const float> cpu_vals,
    std::span<const float> ram_vals,
    const ImVec4& cpu_col,
    const ImVec4& ram_col,
    bool light_theme,
    float height,
    uint32_t interval_ms = 1000u
);
LoadedFonts LoadUiFonts(float base_px);
std::string ResolveAppDataFilePath(const wchar_t* filename);

}  // namespace taskbai
