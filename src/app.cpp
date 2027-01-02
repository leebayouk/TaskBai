#include "app.hpp"
#include "metrics.hpp"
#include "version.hpp"
#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"

#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <span>
#include <string>

namespace taskbai {
namespace {

struct PriorityOption {
    const char* label;
    uint32_t value;
};

constexpr PriorityOption kPriorityOptions[] = {
    {"Idle", kPriorityIdle},
    {"Below Normal", kPriorityBelowNormal},
    {"Normal", kPriorityNormal},
    {"Above Normal", kPriorityAboveNormal},
    {"High", kPriorityHigh},
    {"Realtime", kPriorityRealtime},
};

ImTextureID ToImGuiTex(ID3D11ShaderResourceView* srv) {
    return static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(srv));
}

ImVec4 AccentImVec4(ThemeMode mode) {
    float rgba[4]{};
    GetAccentRgba(mode, rgba);
    return ImVec4(rgba[0], rgba[1], rgba[2], rgba[3]);
}

void RightAlignedText(const char* text) {
    const float text_w = ImGui::CalcTextSize(text).x;
    const float avail_w = ImGui::GetContentRegionAvail().x;
    if (avail_w > text_w) {
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (avail_w - text_w));
    }
    ImGui::TextUnformatted(text);
}

void DrawStatusPill(const char* text, const ImVec4& bg_col, const ImVec4& text_col) {
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const ImVec2 txt_sz = ImGui::CalcTextSize(text);
    const float pad_x = 7.0f;
    const float pad_y = 2.0f;
    const ImVec2 box_sz(txt_sz.x + pad_x * 2.0f, txt_sz.y + pad_y * 2.0f);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(pos, ImVec2(pos.x + box_sz.x, pos.y + box_sz.y), ImGui::GetColorU32(bg_col), 5.0f);
    dl->AddText(ImVec2(pos.x + pad_x, pos.y + pad_y), ImGui::GetColorU32(text_col), text);
    ImGui::Dummy(box_sz);
}

void DrawFixedBadge(const char* text, float fixed_w, float fixed_h, const ImVec4& bg_col, const ImVec4& text_col) {
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const ImVec2 txt_sz = ImGui::CalcTextSize(text);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p1(pos.x + fixed_w, pos.y + fixed_h);
    dl->AddRectFilled(pos, p1, ImGui::GetColorU32(bg_col), 5.0f);
    dl->PushClipRect(ImVec2(pos.x + 2.0f, pos.y), ImVec2(std::max(pos.x + 2.0f, p1.x - 2.0f), p1.y), true);
    dl->AddText(
        ImVec2(pos.x + (fixed_w - txt_sz.x) * 0.5f, pos.y + (fixed_h - txt_sz.y) * 0.5f),
        ImGui::GetColorU32(text_col),
        text
    );
    dl->PopClipRect();
    ImGui::Dummy(ImVec2(fixed_w, fixed_h));
}

void DrawAlignedTableHeader(const char* id, const char* label, int align) {
    const ImVec2 cell_scr = ImGui::GetCursorScreenPos();
    const float cell_w = ImGui::GetContentRegionAvail().x;
    ImGui::TableHeader(id);
    const ImVec2 txt_sz = ImGui::CalcTextSize(label);
    float x = cell_scr.x;
    if (align == 1 && cell_w > txt_sz.x) {
        x += (cell_w - txt_sz.x) * 0.5f;
    } else if (align == 2 && cell_w > txt_sz.x) {
        x += (cell_w - txt_sz.x);
    }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->PushClipRect(ImVec2(cell_scr.x, cell_scr.y - 2.0f), ImVec2(cell_scr.x + std::max(0.0f, cell_w), cell_scr.y + txt_sz.y + 4.0f), true);
    dl->AddText(ImVec2(std::floor(x), cell_scr.y), ImGui::GetColorU32(ImGuiCol_Text), label);
    dl->PopClipRect();
}

void DrawKeyValueRow(const char* label, const std::string& value) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TextDisabled("%s", label);
    ImGui::TableNextColumn();
    ImGui::TextWrapped("%s", value.empty() ? "Unavailable" : value.c_str());
}

ImU32 Win10MetricCellBg(ThemeMode mode, double intensity_0_to_1, bool is_group_row) {
    const float t = static_cast<float>(std::clamp(intensity_0_to_1, 0.0, 1.0));
    if (mode == ThemeMode::Light) {
        if (is_group_row) return ImGui::GetColorU32(ImVec4(1.000f, 0.992f, 0.945f, 1.00f));
        const float r = 1.000f;
        const float g = 0.969f - 0.245f * t;
        const float b = 0.820f - 0.515f * t;
        return ImGui::GetColorU32(ImVec4(r, g, b, 1.00f));
    } else {
        if (is_group_row) return ImGui::GetColorU32(ImVec4(0.24f, 0.21f, 0.12f, 0.20f));
        const float r = 0.55f + 0.35f * t;
        const float g = 0.46f - 0.14f * t;
        const float b = 0.16f;
        const float a = 0.10f + 0.22f * t;
        return ImGui::GetColorU32(ImVec4(r, g, b, a));
    }
}

std::string FormatGpuSensorLine(const GpuLiveMetrics& gpu) {
    std::string out;
    auto append = [&out](const std::string& part) {
        if (!out.empty()) out += "   |   ";
        out += part;
    };
    if (gpu.temperature_c >= 0) append("Temp " + std::to_string(gpu.temperature_c) + " C");
    if (gpu.core_clock_mhz > 0) append("Core " + std::to_string(gpu.core_clock_mhz) + " MHz");
    if (gpu.mem_clock_mhz > 0) append("Mem " + std::to_string(gpu.mem_clock_mhz) + " MHz");
    if (gpu.fan_rpm >= 0) {
        std::string fan = "Fan " + std::to_string(gpu.fan_rpm) + " RPM";
        if (gpu.fan_percent >= 0) fan += " (" + std::to_string(gpu.fan_percent) + "%)";
        append(fan);
    } else if (gpu.fan_percent >= 0) {
        append("Fan " + std::to_string(gpu.fan_percent) + "%");
    }
    return out;
}

void DrawChevronIcon(const ImVec2& center, bool expanded, ImU32 color) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (expanded) {
        dl->AddLine(ImVec2(center.x - 3.5f, center.y - 1.5f), ImVec2(center.x, center.y + 2.0f), color, 1.4f);
        dl->AddLine(ImVec2(center.x, center.y + 2.0f), ImVec2(center.x + 3.5f, center.y - 1.5f), color, 1.4f);
    } else {
        dl->AddLine(ImVec2(center.x - 1.5f, center.y - 3.5f), ImVec2(center.x + 2.0f, center.y), color, 1.4f);
        dl->AddLine(ImVec2(center.x + 2.0f, center.y), ImVec2(center.x - 1.5f, center.y + 3.5f), color, 1.4f);
    }
}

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
    Hardware,
    Services,
    Startup,
    Settings,
    Search
};

void DrawNavIcon(NavIcon icon, const ImVec2& c, ImU32 col) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    switch (icon) {
        case NavIcon::Hamburger:
            dl->AddLine(ImVec2(c.x - 6.0f, c.y - 4.0f), ImVec2(c.x + 6.0f, c.y - 4.0f), col, 1.5f);
            dl->AddLine(ImVec2(c.x - 6.0f, c.y),        ImVec2(c.x + 6.0f, c.y),        col, 1.5f);
            dl->AddLine(ImVec2(c.x - 6.0f, c.y + 4.0f), ImVec2(c.x + 6.0f, c.y + 4.0f), col, 1.5f);
            break;
        case NavIcon::Dashboard:
            dl->AddRect(ImVec2(c.x - 6.0f, c.y - 6.0f), ImVec2(c.x - 1.0f, c.y - 1.0f), col, 1.5f, 0, 1.3f);
            dl->AddRect(ImVec2(c.x + 1.0f, c.y - 6.0f), ImVec2(c.x + 6.0f, c.y - 1.0f), col, 1.5f, 0, 1.3f);
            dl->AddRect(ImVec2(c.x - 6.0f, c.y + 1.0f), ImVec2(c.x - 1.0f, c.y + 6.0f), col, 1.5f, 0, 1.3f);
            dl->AddRect(ImVec2(c.x + 1.0f, c.y + 1.0f), ImVec2(c.x + 6.0f, c.y + 6.0f), col, 1.5f, 0, 1.3f);
            break;
        case NavIcon::Processes:
            dl->AddCircleFilled(ImVec2(c.x - 5.0f, c.y - 4.0f), 1.3f, col);
            dl->AddLine(ImVec2(c.x - 2.0f, c.y - 4.0f), ImVec2(c.x + 6.0f, c.y - 4.0f), col, 1.4f);
            dl->AddCircleFilled(ImVec2(c.x - 5.0f, c.y), 1.3f, col);
            dl->AddLine(ImVec2(c.x - 2.0f, c.y),        ImVec2(c.x + 6.0f, c.y),        col, 1.4f);
            dl->AddCircleFilled(ImVec2(c.x - 5.0f, c.y + 4.0f), 1.3f, col);
            dl->AddLine(ImVec2(c.x - 2.0f, c.y + 4.0f), ImVec2(c.x + 6.0f, c.y + 4.0f), col, 1.4f);
            break;
        case NavIcon::Performance: {
            ImVec2 pts[5] = {
                {c.x - 6.5f, c.y + 1.5f},
                {c.x - 3.0f, c.y + 1.5f},
                {c.x - 1.0f, c.y - 4.5f},
                {c.x + 2.0f, c.y + 4.5f},
                {c.x + 6.5f, c.y - 0.5f},
            };
            dl->AddPolyline(pts, 5, col, ImDrawFlags_None, 1.5f);
            break;
        }
        case NavIcon::Cpu:
            dl->AddRect(ImVec2(c.x - 4.0f, c.y - 4.0f), ImVec2(c.x + 4.0f, c.y + 4.0f), col, 1.2f, 0, 1.3f);
            dl->AddLine(ImVec2(c.x - 2.0f, c.y - 6.0f), ImVec2(c.x - 2.0f, c.y - 4.0f), col, 1.2f);
            dl->AddLine(ImVec2(c.x + 2.0f, c.y - 6.0f), ImVec2(c.x + 2.0f, c.y - 4.0f), col, 1.2f);
            dl->AddLine(ImVec2(c.x - 2.0f, c.y + 4.0f), ImVec2(c.x - 2.0f, c.y + 6.0f), col, 1.2f);
            dl->AddLine(ImVec2(c.x + 2.0f, c.y + 4.0f), ImVec2(c.x + 2.0f, c.y + 6.0f), col, 1.2f);
            break;
        case NavIcon::Memory:
            dl->AddRect(ImVec2(c.x - 5.5f, c.y - 3.5f), ImVec2(c.x + 5.5f, c.y + 3.5f), col, 1.2f, 0, 1.3f);
            dl->AddLine(ImVec2(c.x - 2.5f, c.y - 1.5f), ImVec2(c.x - 2.5f, c.y + 1.5f), col, 1.3f);
            dl->AddLine(ImVec2(c.x + 0.5f, c.y - 1.5f), ImVec2(c.x + 0.5f, c.y + 1.5f), col, 1.3f);
            dl->AddLine(ImVec2(c.x + 3.0f, c.y - 1.5f), ImVec2(c.x + 3.0f, c.y + 1.5f), col, 1.3f);
            break;
        case NavIcon::Disk:
            dl->AddRect(ImVec2(c.x - 5.0f, c.y - 4.5f), ImVec2(c.x + 5.0f, c.y + 4.5f), col, 1.5f, 0, 1.3f);
            dl->AddLine(ImVec2(c.x - 5.0f, c.y + 1.5f), ImVec2(c.x + 5.0f, c.y + 1.5f), col, 1.2f);
            dl->AddCircleFilled(ImVec2(c.x + 2.5f, c.y + 3.0f), 1.0f, col);
            break;
        case NavIcon::Network:
            dl->AddCircle(c, 5.5f, col, 16, 1.2f);
            dl->AddLine(ImVec2(c.x - 5.5f, c.y), ImVec2(c.x + 5.5f, c.y), col, 1.1f);
            dl->AddLine(ImVec2(c.x, c.y - 5.5f), ImVec2(c.x, c.y + 5.5f), col, 1.1f);
            break;
        case NavIcon::Gpu:
            dl->AddRect(ImVec2(c.x - 6.0f, c.y - 4.0f), ImVec2(c.x + 6.0f, c.y + 4.0f), col, 1.2f, 0, 1.3f);
            dl->AddCircle(ImVec2(c.x - 1.5f, c.y), 2.2f, col, 12, 1.2f);
            dl->AddCircleFilled(ImVec2(c.x + 3.2f, c.y), 1.1f, col);
            break;
        case NavIcon::Hardware:
            dl->AddRect(ImVec2(c.x - 5.5f, c.y - 5.5f), ImVec2(c.x + 5.5f, c.y + 5.5f), col, 1.5f, 0, 1.3f);
            dl->AddRectFilled(ImVec2(c.x - 2.5f, c.y - 2.5f), ImVec2(c.x + 2.5f, c.y + 2.5f), col, 1.0f);
            break;
        case NavIcon::Services:
            dl->AddCircle(c, 4.5f, col, 14, 1.4f);
            dl->AddCircleFilled(c, 1.8f, col);
            break;
        case NavIcon::Startup: {
            ImVec2 pts[4] = {
                {c.x + 1.0f, c.y - 6.0f},
                {c.x - 3.5f, c.y + 0.5f},
                {c.x + 0.5f, c.y + 0.5f},
                {c.x - 1.0f, c.y + 6.0f},
            };
            dl->AddPolyline(pts, 4, col, ImDrawFlags_None, 1.6f);
            break;
        }
        case NavIcon::Settings:
            dl->AddLine(ImVec2(c.x - 6.0f, c.y - 3.5f), ImVec2(c.x + 6.0f, c.y - 3.5f), col, 1.3f);
            dl->AddCircleFilled(ImVec2(c.x - 2.0f, c.y - 3.5f), 2.1f, col);
            dl->AddLine(ImVec2(c.x - 6.0f, c.y + 3.5f), ImVec2(c.x + 6.0f, c.y + 3.5f), col, 1.3f);
            dl->AddCircleFilled(ImVec2(c.x + 2.5f, c.y + 3.5f), 2.1f, col);
            break;
        case NavIcon::Search:
            dl->AddCircle(ImVec2(c.x - 1.5f, c.y - 1.5f), 4.2f, col, 16, 1.4f);
            dl->AddLine(ImVec2(c.x + 1.6f, c.y + 1.6f), ImVec2(c.x + 5.5f, c.y + 5.5f), col, 1.6f);
            break;
    }
}

enum class WinCtrlIcon { Minimize, Maximize, Restore, Close };

bool DrawWindowControlButton(const char* id, WinCtrlIcon icon, float w, float h, bool light_theme) {
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const bool clicked = ImGui::InvisibleButton(id, ImVec2(w, h));
    const bool hovered = ImGui::IsItemHovered();
    const bool held = ImGui::IsItemActive();

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p1(p0.x + w, p0.y + h);

    if (hovered || held) {
        ImVec4 bg;
        if (icon == WinCtrlIcon::Close) {
            bg = held ? ImVec4(0.76f, 0.11f, 0.16f, 1.0f) : ImVec4(0.91f, 0.07f, 0.14f, 1.0f);
        } else if (light_theme) {
            bg = held ? ImVec4(0.82f, 0.84f, 0.87f, 1.0f) : ImVec4(0.88f, 0.89f, 0.91f, 1.0f);
        } else {
            bg = held ? ImVec4(0.22f, 0.25f, 0.30f, 1.0f) : ImVec4(0.15f, 0.17f, 0.21f, 1.0f);
        }
        dl->AddRectFilled(p0, p1, ImGui::GetColorU32(bg), 5.0f);
    }

    ImVec4 fg = light_theme ? ImVec4(0.10f, 0.10f, 0.10f, 1.0f) : ImVec4(0.90f, 0.92f, 0.95f, 1.0f);
    if (icon == WinCtrlIcon::Close && (hovered || held)) fg = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
    const ImU32 col = ImGui::GetColorU32(fg);
    const ImVec2 c(p0.x + w * 0.5f, p0.y + h * 0.5f);

    if (icon == WinCtrlIcon::Minimize) {
        dl->AddLine(ImVec2(c.x - 5.0f, c.y + 0.5f), ImVec2(c.x + 5.0f, c.y + 0.5f), col, 1.3f);
    } else if (icon == WinCtrlIcon::Maximize) {
        dl->AddRect(ImVec2(c.x - 4.5f, c.y - 4.5f), ImVec2(c.x + 4.5f, c.y + 4.5f), col, 1.2f, 0, 1.3f);
    } else if (icon == WinCtrlIcon::Restore) {
        dl->AddRect(ImVec2(c.x - 4.5f, c.y - 2.5f), ImVec2(c.x + 2.5f, c.y + 4.5f), col, 1.0f, 0, 1.2f);
        dl->AddLine(ImVec2(c.x - 2.0f, c.y - 4.5f), ImVec2(c.x + 4.5f, c.y - 4.5f), col, 1.2f);
        dl->AddLine(ImVec2(c.x + 4.5f, c.y - 4.5f), ImVec2(c.x + 4.5f, c.y + 2.0f), col, 1.2f);
    } else if (icon == WinCtrlIcon::Close) {
        dl->AddLine(ImVec2(c.x - 4.5f, c.y - 4.5f), ImVec2(c.x + 4.5f, c.y + 4.5f), col, 1.4f);
        dl->AddLine(ImVec2(c.x + 4.5f, c.y - 4.5f), ImVec2(c.x - 4.5f, c.y + 4.5f), col, 1.4f);
    }
    return clicked;
}

void DrawDonutRing(const ImVec2& center, float radius, float thickness, float fraction, const ImVec4& fg, bool light_theme) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 track_col = ImGui::GetColorU32(light_theme ? ImVec4(0.89f, 0.91f, 0.94f, 1.0f) : ImVec4(0.16f, 0.19f, 0.24f, 1.0f));
    dl->AddCircle(center, radius, track_col, 32, thickness);

    const float clamped = std::clamp(fraction, 0.0f, 1.0f);
    if (clamped > 0.005f) {
        constexpr float kPi = 3.14159265f;
        const float start_a = -kPi * 0.5f;
        const float end_a = start_a + clamped * 2.0f * kPi;
        dl->PathArcTo(center, radius, start_a, end_a, 32);
        dl->PathStroke(ImGui::GetColorU32(fg), ImDrawFlags_None, thickness);
    }
}

bool DrawToggleSwitch(const char* id, bool value, const ImVec4& accent, bool light_theme) {
    const float w = 36.0f;
    const float h = 20.0f;
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const bool clicked = ImGui::InvisibleButton(id, ImVec2(w, h));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p1(p0.x + w, p0.y + h);

    const ImVec4 track = value
        ? accent
        : (light_theme ? ImVec4(0.76f, 0.79f, 0.84f, 1.0f) : ImVec4(0.22f, 0.25f, 0.31f, 1.0f));
    dl->AddRectFilled(p0, p1, ImGui::GetColorU32(track), h * 0.5f);

    const float knob_r = 7.0f;
    const float knob_x = value ? (p1.x - knob_r - 3.0f) : (p0.x + knob_r + 3.0f);
    dl->AddCircleFilled(ImVec2(knob_x, p0.y + h * 0.5f), knob_r, ImGui::GetColorU32(ImVec4(1.0f, 1.0f, 1.0f, 1.0f)));
    return clicked;
}

void DrawMiniSparkline(std::span<const float> values, float max_val, const ImVec2& p0, const ImVec2& p1, const ImVec4& line_col, bool light_theme) {
    if (values.size() < 2 || max_val <= 0.0f) return;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float w = std::max(1.0f, p1.x - p0.x);
    const float h = std::max(1.0f, p1.y - p0.y);
    const size_t n = std::min<size_t>(values.size(), kHistoryLength);

    ImVec2 pts[kHistoryLength];
    for (size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(n - 1);
        const float norm = std::clamp(values[i] / max_val, 0.0f, 1.0f);
        pts[i] = ImVec2(p0.x + t * w, p0.y + (1.0f - norm) * h);
    }

    const ImU32 fill_col = ImGui::GetColorU32(ImVec4(line_col.x, line_col.y, line_col.z, light_theme ? 0.14f : 0.20f));
    for (size_t i = 0; i + 1 < n; ++i) {
        dl->AddQuadFilled(pts[i], pts[i + 1], ImVec2(pts[i + 1].x, p1.y), ImVec2(pts[i].x, p1.y), fill_col);
    }
    dl->AddPolyline(pts, static_cast<int>(n), ImGui::GetColorU32(line_col), ImDrawFlags_None, 1.8f);
}

void DrawSmoothAreaChart(
    const char* id,
    std::span<const float> values,
    float max_val,
    const ImVec4& line_col,
    bool light_theme,
    float height,
    const char* unit_suffix = "%",
    uint32_t interval_ms = 1000u
) {
    const float avail_w = std::max(60.0f, ImGui::GetContentRegionAvail().x);
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 p1(p0.x + avail_w, p0.y + height);
    ImGui::InvisibleButton(id, ImVec2(avail_w, height));
    const bool hovered = ImGui::IsItemHovered();

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 bg_col = ImGui::GetColorU32(light_theme ? ImVec4(0.968f, 0.974f, 0.984f, 1.0f) : ImVec4(0.045f, 0.052f, 0.068f, 0.85f));
    const ImU32 border_col = ImGui::GetColorU32(light_theme ? ImVec4(0.875f, 0.890f, 0.914f, 1.0f) : ImVec4(0.160f, 0.185f, 0.230f, 0.70f));
    const ImU32 grid_col = ImGui::GetColorU32(light_theme ? ImVec4(0.875f, 0.890f, 0.914f, 0.65f) : ImVec4(0.220f, 0.250f, 0.310f, 0.35f));

    dl->AddRectFilled(p0, p1, bg_col, 6.0f);
    for (int g = 1; g <= 3; ++g) {
        const float gy = p0.y + height * (static_cast<float>(g) / 4.0f);
        dl->AddLine(ImVec2(p0.x + 1.0f, gy), ImVec2(p1.x - 1.0f, gy), grid_col, 1.0f);
    }

    if (values.size() >= 2 && max_val > 0.0f) {
        const size_t n = std::min<size_t>(values.size(), kHistoryLength);
        const float inner_x0 = p0.x + 2.0f;
        const float inner_w = std::max(1.0f, avail_w - 4.0f);
        const float inner_y0 = p0.y + 4.0f;
        const float inner_h = std::max(1.0f, height - 6.0f);

        ImVec2 pts[kHistoryLength];
        for (size_t i = 0; i < n; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(n - 1);
            const float norm = std::clamp(values[i] / max_val, 0.0f, 1.0f);
            pts[i] = ImVec2(inner_x0 + t * inner_w, inner_y0 + (1.0f - norm) * inner_h);
        }

        const ImU32 fill_col = ImGui::GetColorU32(ImVec4(line_col.x, line_col.y, line_col.z, light_theme ? 0.16f : 0.22f));
        const float bottom_y = p1.y - 2.0f;
        for (size_t i = 0; i + 1 < n; ++i) {
            dl->AddQuadFilled(pts[i], pts[i + 1], ImVec2(pts[i + 1].x, bottom_y), ImVec2(pts[i].x, bottom_y), fill_col);
        }

        dl->AddPolyline(pts, static_cast<int>(n), ImGui::GetColorU32(line_col), ImDrawFlags_None, 2.0f);
        dl->AddCircleFilled(pts[n - 1], 3.2f, ImGui::GetColorU32(line_col));

        if (hovered) {
            const float mx = std::clamp(ImGui::GetIO().MousePos.x, inner_x0, inner_x0 + inner_w);
            const size_t idx = std::min<size_t>(n - 1, static_cast<size_t>(std::lround(((mx - inner_x0) / inner_w) * static_cast<float>(n - 1))));
            const ImVec2 hp = pts[idx];
            const ImU32 guide_col = ImGui::GetColorU32(ImVec4(line_col.x, line_col.y, line_col.z, 0.45f));
            dl->AddLine(ImVec2(hp.x, p0.y + 2.0f), ImVec2(hp.x, p1.y - 2.0f), guide_col, 1.0f);
            dl->AddCircleFilled(hp, 4.2f, ImGui::GetColorU32(line_col));
            dl->AddCircle(hp, 4.2f, ImGui::GetColorU32(ImVec4(1.0f, 1.0f, 1.0f, 0.9f)), 12, 1.2f);

            const double sec_ago = static_cast<double>(n - 1 - idx) * (static_cast<double>(interval_ms) / 1000.0);
            if (sec_ago < 0.25) {
                ImGui::SetTooltip("%.1f%s  (Now)", values[idx], unit_suffix);
            } else {
                ImGui::SetTooltip("%.1f%s  (%.0fs ago)", values[idx], unit_suffix, sec_ago);
            }
        }
    }

    dl->AddRect(p0, p1, border_col, 6.0f, 0, 1.0f);
}

void DrawDualSparklineCard(
    const char* id,
    std::span<const float> cpu_vals,
    std::span<const float> ram_vals,
    const ImVec4& cpu_col,
    const ImVec4& ram_col,
    bool light_theme,
    float height,
    uint32_t interval_ms = 1000u
) {
    const float avail_w = std::max(60.0f, ImGui::GetContentRegionAvail().x);
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 p1(p0.x + avail_w, p0.y + height);
    ImGui::InvisibleButton(id, ImVec2(avail_w, height));
    const bool hovered = ImGui::IsItemHovered();

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 bg_col = ImGui::GetColorU32(light_theme ? ImVec4(0.968f, 0.974f, 0.984f, 1.0f) : ImVec4(0.045f, 0.052f, 0.068f, 0.85f));
    const ImU32 border_col = ImGui::GetColorU32(light_theme ? ImVec4(0.875f, 0.890f, 0.914f, 1.0f) : ImVec4(0.160f, 0.185f, 0.230f, 0.70f));
    const ImU32 grid_col = ImGui::GetColorU32(light_theme ? ImVec4(0.875f, 0.890f, 0.914f, 0.65f) : ImVec4(0.220f, 0.250f, 0.310f, 0.35f));

    dl->AddRectFilled(p0, p1, bg_col, 6.0f);
    for (int g = 1; g <= 2; ++g) {
        const float gy = p0.y + height * (static_cast<float>(g) / 3.0f);
        dl->AddLine(ImVec2(p0.x + 1.0f, gy), ImVec2(p1.x - 1.0f, gy), grid_col, 1.0f);
    }

    const ImVec2 inner0(p0.x + 2.0f, p0.y + 4.0f);
    const ImVec2 inner1(p1.x - 2.0f, p1.y - 2.0f);
    DrawMiniSparkline(ram_vals, 100.0f, inner0, inner1, ram_col, light_theme);
    DrawMiniSparkline(cpu_vals, 100.0f, inner0, inner1, cpu_col, light_theme);

    const size_t n = std::min<size_t>({cpu_vals.size(), ram_vals.size(), kHistoryLength});
    if (hovered && n >= 2) {
        const float inner_w = std::max(1.0f, inner1.x - inner0.x);
        const float inner_h = std::max(1.0f, inner1.y - inner0.y);
        const float mx = std::clamp(ImGui::GetIO().MousePos.x, inner0.x, inner1.x);
        const size_t idx = std::min<size_t>(n - 1, static_cast<size_t>(std::lround(((mx - inner0.x) / inner_w) * static_cast<float>(n - 1))));
        const float t = static_cast<float>(idx) / static_cast<float>(n - 1);
        const float hx = inner0.x + t * inner_w;
        const float cy = inner0.y + (1.0f - std::clamp(cpu_vals[idx] / 100.0f, 0.0f, 1.0f)) * inner_h;
        const float ry = inner0.y + (1.0f - std::clamp(ram_vals[idx] / 100.0f, 0.0f, 1.0f)) * inner_h;

        dl->AddLine(ImVec2(hx, p0.y + 2.0f), ImVec2(hx, p1.y - 2.0f), ImGui::GetColorU32(ImGuiCol_TextDisabled), 1.0f);
        dl->AddCircleFilled(ImVec2(hx, ry), 3.6f, ImGui::GetColorU32(ram_col));
        dl->AddCircleFilled(ImVec2(hx, cy), 3.6f, ImGui::GetColorU32(cpu_col));

        const double sec_ago = static_cast<double>(n - 1 - idx) * (static_cast<double>(interval_ms) / 1000.0);
        if (sec_ago < 0.25) {
            ImGui::SetTooltip("CPU: %.1f%%  |  Memory: %.1f%%  (Now)", cpu_vals[idx], ram_vals[idx]);
        } else {
            ImGui::SetTooltip("CPU: %.1f%%  |  Memory: %.1f%%  (%.0fs ago)", cpu_vals[idx], ram_vals[idx], sec_ago);
        }
    }

    dl->AddRect(p0, p1, border_col, 6.0f, 0, 1.0f);
}

struct LoadedFonts {
    ImFont* regular = nullptr;
    ImFont* bold = nullptr;
    ImFont* hero = nullptr;
};

LoadedFonts LoadUiFonts(float base_px) {
    LoadedFonts out{};
    ImGuiIO& io = ImGui::GetIO();
    io.Fonts->Clear();
    io.Fonts->Flags |= ImFontAtlasFlags_NoPowerOfTwoHeight;

    ImFontConfig cfg{};
    cfg.OversampleH = 2;
    cfg.OversampleV = 1;
    cfg.PixelSnapH = true;

    static constexpr ImWchar kUiRanges[] = {
        0x0020, 0x007E,  // Basic ASCII
        0x2022, 0x2022,  // Bullet dot
        0,
    };
    static constexpr ImWchar kHeroRanges[] = {
        0x0020, 0x007E,  // Basic ASCII only for large KPI hero readouts
        0,
    };

    const char* reg_candidates[] = {
        "C:\\Windows\\Fonts\\segoeui.ttf",
        "C:\\Windows\\Fonts\\arial.ttf",
    };
    const char* reg_path = nullptr;
    for (const char* path : reg_candidates) {
        if (GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES) {
            out.regular = io.Fonts->AddFontFromFileTTF(path, base_px, &cfg, kUiRanges);
            if (out.regular != nullptr) { reg_path = path; break; }
        }
    }
    if (out.regular == nullptr) out.regular = io.Fonts->AddFontDefault();

    const char* bold_candidates[] = {
        "C:\\Windows\\Fonts\\seguisb.ttf",
        "C:\\Windows\\Fonts\\segoeuib.ttf",
        "C:\\Windows\\Fonts\\arialbd.ttf",
    };
    const char* bold_path = nullptr;
    for (const char* path : bold_candidates) {
        if (GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES) {
            out.bold = io.Fonts->AddFontFromFileTTF(path, base_px, &cfg, kUiRanges);
            if (out.bold != nullptr) { bold_path = path; break; }
        }
    }
    if (out.bold == nullptr) out.bold = out.regular;

    const char* hero_src = bold_path != nullptr ? bold_path : reg_path;
    if (hero_src != nullptr) {
        ImFontConfig hero_cfg = cfg;
        hero_cfg.OversampleH = 1;
        out.hero = io.Fonts->AddFontFromFileTTF(hero_src, base_px * 1.62f, &hero_cfg, kHeroRanges);
    }
    if (out.hero == nullptr) out.hero = out.bold;
    return out;
}

std::string ResolveImGuiIniPath() {
    PWSTR appdata = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &appdata)) || appdata == nullptr) {
        return {};
    }
    std::wstring dir = std::wstring(appdata) + L"\\TaskBai";
    CoTaskMemFree(appdata);
    CreateDirectoryW(dir.c_str(), nullptr);

    const std::wstring full_w = dir + L"\\layout.ini";
    const int needed = WideCharToMultiByte(CP_UTF8, 0, full_w.data(), static_cast<int>(full_w.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, full_w.data(), static_cast<int>(full_w.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

}  // namespace

Application::Application(
    AppWindow& window,
    Dx11Context& dx11,
    SnapshotEngine& snapshot_engine,
    AutoUpdater& updater,
    const PrivilegeStatus& priv_status,
    const LaunchOptions& launch_opts,
    UserPrefs& prefs,
    void* wake_event_handle
)
    : window_(window),
      dx11_(dx11),
      snapshot_engine_(snapshot_engine),
      updater_(updater),
      priv_status_(priv_status),
      launch_opts_(launch_opts),
      prefs_(prefs),
      wake_event_(wake_event_handle) {
    theme_mode_ = LoadSavedThemeMode();
    ifeo_status_ = QueryIfeoStatus();
    active_tab_ = ActiveTab::Dashboard;
    SyncPollingScope();
}

Application::~Application() {
    ShutdownImGui();
}

bool Application::InitializeImGui() {
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    ini_path_ = ResolveImGuiIniPath();
    io.IniFilename = ini_path_.empty() ? nullptr : ini_path_.c_str();
    io.ConfigMemoryCompactTimer = 15.0f;

    const LoadedFonts fonts = LoadUiFonts(15.0f * (static_cast<float>(window_.CurrentDpi()) / 96.0f));
    font_bold_ = fonts.bold;
    font_hero_ = fonts.hero;
    SetTheme(theme_mode_, false);

    if (!ImGui_ImplWin32_Init(window_.Handle())) {
        ImGui::DestroyContext();
        return false;
    }
    if (!ImGui_ImplDX11_Init(dx11_.Device(), dx11_.Context())) {
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
        return false;
    }

    icon_cache_.Initialize(dx11_.Device(), window_.Instance(), wake_event_);
    imgui_initialized_ = true;
    return true;
}

void Application::ShutdownImGui() {
    if (service_worker_.joinable()) service_worker_.join();
    if (inspector_worker_.joinable()) inspector_worker_.join();
    window_.CaptureGeometry(prefs_);
    SaveUserPrefs(prefs_);

    icon_cache_.Shutdown();
    if (!imgui_initialized_) return;
    if (!ini_path_.empty()) {
        ImGui::SaveIniSettingsToDisk(ini_path_.c_str());
    }
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    imgui_initialized_ = false;
}

void Application::SetTheme(ThemeMode mode, bool persist) {
    theme_mode_ = mode;
    ApplyImGuiTheme(mode, clear_color_);
    window_.SetDarkMode(IsDarkTheme(mode));
    if (persist) SaveThemeMode(mode);
}

void Application::SwitchTab(ActiveTab tab) {
    active_tab_ = tab;
    SyncPollingScope();
    if (tab == ActiveTab::Connections && !connections_loaded_) {
        conn_items_ = EnumerateNetworkConnections();
        connections_loaded_ = true;
        last_conn_refresh_ms_ = GetTickCount64();
    } else if (tab == ActiveTab::Hardware && !hardware_loaded_) {
        hardware_profile_ = CollectHardwareProfile();
        hardware_loaded_ = true;
    } else if (tab == ActiveTab::Services && !services_loaded_) {
        service_items_ = EnumerateServices();
        services_loaded_ = true;
    } else if (tab == ActiveTab::Startup && !startup_loaded_) {
        startup_items_ = EnumerateStartupItems();
        startup_loaded_ = true;
    } else if (tab == ActiveTab::Settings) {
        ifeo_status_ = QueryIfeoStatus();
    }
}

void Application::RebuildFontsForDpi(uint32_t dpi) {
    const float scale = static_cast<float>(dpi) / 96.0f;
    const LoadedFonts fonts = LoadUiFonts(15.0f * scale);
    font_bold_ = fonts.bold;
    font_hero_ = fonts.hero;
    ImGui_ImplDX11_InvalidateDeviceObjects();
}

void Application::SyncPollingScope() {
    const bool want_gpu_pdh = (active_tab_ == ActiveTab::Dashboard ||
                               active_tab_ == ActiveTab::Processes ||
                               active_tab_ == ActiveTab::Performance ||
                               active_tab_ == ActiveTab::Hardware);
    const bool want_sensors = (active_tab_ == ActiveTab::Performance ||
                               active_tab_ == ActiveTab::Hardware);
    snapshot_engine_.SetGpuPollingScope(want_gpu_pdh, want_sensors);
    snapshot_engine_.SetNetEtwCaptureEnabled(active_tab_ == ActiveTab::Processes && !window_.IsMinimized());
}

void Application::HandleKeyboardShortcuts(const SystemSnapshot* snap) {
    const ImGuiIO& io = ImGui::GetIO();
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_F, false)) {
        focus_search_next_ = true;
    }
    if (io.KeyCtrl && io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_N, false)) {
        open_run_task_popup_ = true;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_F5, false)) {
        snapshot_engine_.RequestImmediateRefresh();
        if (active_tab_ == ActiveTab::Services) service_items_ = EnumerateServices();
        else if (active_tab_ == ActiveTab::Startup) startup_items_ = EnumerateStartupItems();
        else if (active_tab_ == ActiveTab::Hardware) hardware_profile_ = CollectHardwareProfile();
        else if (active_tab_ == ActiveTab::Connections) { conn_items_ = EnumerateNetworkConnections(); last_conn_refresh_ms_ = GetTickCount64(); }
    }

    if (io.KeyCtrl && !io.WantTextInput) {
        if (ImGui::IsKeyPressed(ImGuiKey_1, false)) SwitchTab(ActiveTab::Dashboard);
        if (ImGui::IsKeyPressed(ImGuiKey_2, false)) SwitchTab(ActiveTab::Processes);
        if (ImGui::IsKeyPressed(ImGuiKey_3, false)) { perf_focus_ = PerfFocus::All; SwitchTab(ActiveTab::Performance); }
        if (ImGui::IsKeyPressed(ImGuiKey_4, false)) SwitchTab(ActiveTab::Connections);
        if (ImGui::IsKeyPressed(ImGuiKey_5, false)) SwitchTab(ActiveTab::Hardware);
        if (ImGui::IsKeyPressed(ImGuiKey_6, false)) SwitchTab(ActiveTab::Services);
        if (ImGui::IsKeyPressed(ImGuiKey_7, false)) SwitchTab(ActiveTab::Startup);
        if (ImGui::IsKeyPressed(ImGuiKey_8, false)) SwitchTab(ActiveTab::Settings);
    }

    if (!io.WantTextInput &&
        (active_tab_ == ActiveTab::Processes || active_tab_ == ActiveTab::Dashboard) &&
        has_selection_ && snap != nullptr) {
        if (ImGui::IsKeyPressed(ImGuiKey_Delete, false)) {
            if (io.KeyShift) SetStatusBanner(TerminateTargetProcessTree(BuildNodeRefs(*snap), selected_pid_));
            else SetStatusBanner(TerminateTargetProcess(selected_pid_));
            snapshot_engine_.RequestImmediateRefresh();
        }
    }
}

bool Application::UpdateSmoothMeters(const SystemSnapshot* snap) {
    if (snap == nullptr) return false;
    const bool animate = window_.IsFocused() && (active_tab_ == ActiveTab::Performance || active_tab_ == ActiveTab::Dashboard);
    constexpr float alpha = 0.34f;
    bool moving = false;

    auto step = [&](float& cur, float target) {
        if (!animate) {
            cur = target;
            return;
        }
        const float diff = target - cur;
        if (std::fabs(diff) > 0.45f) {
            cur += diff * alpha;
            moving = true;
        } else {
            cur = target;
        }
    };

    step(smooth_cpu_, static_cast<float>(snap->total_cpu_percent));
    step(smooth_ram_, static_cast<float>(snap->memory.memory_load_percent));
    step(smooth_gpu_, static_cast<float>(snap->gpu.utilization_percent));

    const float vram_target = (snap->gpu.vram_dedicated_bytes > 0)
        ? static_cast<float>(std::clamp((static_cast<double>(snap->gpu.vram_used_bytes) /
                                         static_cast<double>(snap->gpu.vram_dedicated_bytes)) * 100.0, 0.0, 100.0))
        : 0.0f;
    step(smooth_vram_, vram_target);

    if (smooth_cores_.size() != snap->core_cpu_percent.size()) {
        smooth_cores_.assign(snap->core_cpu_percent.size(), 0.0f);
    }
    for (size_t i = 0; i < snap->core_cpu_percent.size(); ++i) {
        step(smooth_cores_[i], static_cast<float>(snap->core_cpu_percent[i]));
    }

    return moving && (active_tab_ == ActiveTab::Performance || active_tab_ == ActiveTab::Dashboard);
}

void Application::SetStatusBanner(const ActionResult& res) {
    status_ok_ = res.ok;
    status_message_ = res.message;
}

void Application::OpenAffinityDialog(uint32_t pid, const std::string& name) {
    uint64_t pm = 0, sm = 0;
    if (!QueryTargetAffinity(pid, pm, sm)) {
        SetStatusBanner({false, "Unable to query CPU affinity."});
        return;
    }
    affinity_pid_ = pid;
    affinity_proc_name_ = name;
    affinity_proc_mask_ = pm;
    affinity_sys_mask_ = sm;
    open_affinity_popup_ = true;
}

std::vector<ProcessNodeRef> Application::BuildNodeRefs(const SystemSnapshot& snap) const {
    std::vector<ProcessNodeRef> refs;
    refs.reserve(snap.processes.size());
    for (size_t i = 0; i < snap.processes.size(); ++i) {
        refs.push_back(ProcessNodeRef{snap.processes[i].pid, snap.processes[i].parent_pid, i});
    }
    return refs;
}

int Application::Run() {
    updater_.CheckForUpdatesAsync();

    MSG msg{};
    bool running = true;
    int burst_frames = 3;
    bool trimmed_while_hidden = false;
    bool startup_trimmed = false;
    int rendered_frames = 0;

    while (running) {
        const bool minimized = window_.IsMinimized();
        const bool hidden_tray = window_.IsHiddenToTray();
        snapshot_engine_.SetWindowMinimized(minimized && !hidden_tray);
        snapshot_engine_.SetTrayOnlyMode(hidden_tray);
        snapshot_engine_.SetNetEtwCaptureEnabled(active_tab_ == ActiveTab::Processes && !minimized);

        const auto latest = snapshot_engine_.LatestSnapshot();
        if (latest != nullptr && latest->sequence != last_tray_sequence_) {
            last_tray_sequence_ = latest->sequence;
            wchar_t tip[128]{};
            swprintf_s(tip, L"TaskBai - CPU %.1f%% | RAM %.0f%%", latest->total_cpu_percent, latest->memory.memory_load_percent);
            window_.UpdateTrayTelemetry(latest->total_cpu_percent, tip);
        }

        if (minimized || occluded_) {
            if (!trimmed_while_hidden) {
                dx11_.Trim();
                SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
                trimmed_while_hidden = true;
            }
            if (occluded_ && !minimized && dx11_.Present(false) == PresentStatus::Ok) {
                occluded_ = false;
                trimmed_while_hidden = false;
                burst_frames = 2;
            }
            if (wake_event_ != nullptr) {
                HANDLE h = static_cast<HANDLE>(wake_event_);
                MsgWaitForMultipleObjects(1, &h, FALSE, 500, QS_ALLINPUT);
            } else {
                WaitMessage();
            }
        } else if (burst_frames <= 0) {
            trimmed_while_hidden = false;
            if (!startup_trimmed && rendered_frames >= 3) {
                dx11_.Trim();
                SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
                startup_trimmed = true;
            }
            if (wake_event_ != nullptr) {
                HANDLE h = static_cast<HANDLE>(wake_event_);
                if (MsgWaitForMultipleObjects(1, &h, FALSE, INFINITE, QS_ALLINPUT) == WAIT_OBJECT_0) {
                    burst_frames = window_.IsFocused() ? 2 : 1;
                }
            } else {
                WaitMessage();
            }
        }

        bool saw_message = false;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            saw_message = true;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (msg.message == WM_QUIT) running = false;
        }
        if (!running) break;

        if (saw_message) burst_frames = std::max(burst_frames, 2);
        if (window_.IsMinimized() || occluded_) continue;

        uint32_t new_dpi = 0;
        if (window_.ConsumePendingDpi(new_dpi)) {
            RebuildFontsForDpi(new_dpi);
            burst_frames = std::max(burst_frames, 4);
        }
        uint32_t nw = 0, nh = 0;
        if (window_.ConsumePendingResize(nw, nh)) {
            dx11_.Resize(nw, nh);
            burst_frames = std::max(burst_frames, 4);
        }

        if (burst_frames > 0) {
            const bool more_icons = icon_cache_.PumpUploads();
            RenderFrame();
            ++rendered_frames;
            --burst_frames;
            if (more_icons) burst_frames = std::max(burst_frames, 1);

            const auto snap = snapshot_engine_.LatestSnapshot();
            if (UpdateSmoothMeters(snap.get())) {
                burst_frames = std::max(burst_frames, 1);
            }

            const PresentStatus st = dx11_.Present(true);
            if (st == PresentStatus::Occluded) {
                occluded_ = true;
            } else if (st == PresentStatus::DeviceLost) {
                RECT rc{};
                GetClientRect(window_.Handle(), &rc);
                const uint32_t w = static_cast<uint32_t>(rc.right - rc.left);
                const uint32_t h = static_cast<uint32_t>(rc.bottom - rc.top);
                if (w > 0 && h > 0) {
                    ShutdownImGui();
                    if (dx11_.Initialize(window_.Handle(), w, h)) {
                        InitializeImGui();
                        burst_frames = 4;
                    }
                }
            }
        }
    }
    return static_cast<int>(msg.wParam);
}

void Application::RenderFrame() {
    const std::shared_ptr<const SystemSnapshot> snap = snapshot_engine_.LatestSnapshot();

    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();

    HandleKeyboardShortcuts(snap.get());

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(vp->Size);

    constexpr ImGuiWindowFlags root_flags =
        ImGuiWindowFlags_NoDecoration |
        ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoBringToFrontOnFocus;

    const float root_round = window_.IsMaximized() ? 0.0f : 8.0f;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, root_round);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));

    if (ImGui::Begin("##TaskBaiRoot", nullptr, root_flags)) {
        DrawTitleBar(snap.get());

        // Split body: Left Fluent Sidebar | Right Main Workspace
        DrawSidebar(snap.get());
        ImGui::SameLine(0.0f, 0.0f);

        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        ImGui::BeginChild("##MainShell", ImVec2(0.0f, 0.0f), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        {
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(9.0f, 7.0f));
            DrawActionToolbar(snap.get());

            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(22.0f, 18.0f));
            const bool lock_outer_scroll =
                (active_tab_ == ActiveTab::Processes ||
                 active_tab_ == ActiveTab::Connections ||
                 active_tab_ == ActiveTab::Hardware ||
                 active_tab_ == ActiveTab::Services ||
                 active_tab_ == ActiveTab::Startup);
            const ImGuiWindowFlags content_flags = lock_outer_scroll
                ? (ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)
                : ImGuiWindowFlags_None;

            ImGui::BeginChild("##ContentArea", ImVec2(0.0f, 0.0f), ImGuiChildFlags_AlwaysUseWindowPadding, content_flags);
            switch (active_tab_) {
                case ActiveTab::Dashboard:   DrawDashboardTab(snap.get()); break;
                case ActiveTab::Processes:   DrawProcessesTab(snap.get()); break;
                case ActiveTab::Performance: DrawPerformanceTab(snap.get()); break;
                case ActiveTab::Connections: DrawConnectionsTab(snap.get()); break;
                case ActiveTab::Hardware:    DrawHardwareTab(snap.get()); break;
                case ActiveTab::Services:    DrawServicesTab(); break;
                case ActiveTab::Startup:     DrawStartupTab(); break;
                case ActiveTab::Settings:    DrawSettingsTab(); break;
            }
            DrawAffinityModal();
            DrawRunTaskModal();
            DrawProcessInspectorModal();
            ImGui::EndChild();
            ImGui::PopStyleVar(2);
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(2);

        if (!window_.IsMaximized() && !window_.UsesNativeDwmRounding()) {
            ImDrawList* fg_dl = ImGui::GetForegroundDrawList();
            const ImVec2 p0(vp->Pos.x + 0.5f, vp->Pos.y + 0.5f);
            const ImVec2 p1(vp->Pos.x + vp->Size.x - 0.5f, vp->Pos.y + vp->Size.y - 0.5f);
            fg_dl->AddRect(p0, p1, ImGui::GetColorU32(ImGuiCol_Border), 8.0f, 0, 1.0f);
        }
    }
    ImGui::End();
    ImGui::PopStyleVar(4);

    ImGui::Render();
    dx11_.BeginFrame(clear_color_);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
}

void Application::DrawTitleBar(const SystemSnapshot* snap) {
    (void)snap;
    constexpr float kBarHeight = 46.0f;
    constexpr float btn_w = 38.0f;
    constexpr float btn_h = 28.0f;
    constexpr float gap = 4.0f;
    constexpr float right_pad = 14.0f;

    const UpdateSnapshot upd = updater_.Snapshot();
    const bool has_update = (upd.phase == UpdatePhase::UpdateAvailable);
    const bool is_updating = (upd.phase == UpdatePhase::Downloading ||
                              upd.phase == UpdatePhase::Verifying ||
                              upd.phase == UpdatePhase::ReadyToRestart);
    const float upd_w = has_update ? 104.0f : (is_updating ? 214.0f : 0.0f);

    const float right_cluster_w =
        ((has_update || is_updating) ? (upd_w + gap * 2.0f) : 0.0f) +
        btn_w * 3.0f + gap * 2.0f + right_pad + 8.0f;

    window_.SetTitleBarHeight(static_cast<int>(kBarHeight));
    window_.SetTitleBarButtonsWidth(static_cast<int>(right_cluster_w));

    const bool light = (theme_mode_ == ThemeMode::Light);
    ImVec4 bar_bg;
    if (light) bar_bg = ImVec4(0.957f, 0.965f, 0.976f, 1.00f);
    else if (theme_mode_ == ThemeMode::OledDark) bar_bg = ImVec4(0.016f, 0.020f, 0.028f, 1.00f);
    else bar_bg = ImVec4(0.045f, 0.052f, 0.066f, 1.00f);

    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    ImGui::BeginChild("##TitleBar", ImVec2(0.0f, kBarHeight), false, ImGuiWindowFlags_NoScrollbar);
    {
        const ImVec2 wp = ImGui::GetWindowPos();
        const ImVec2 ws = ImGui::GetWindowSize();
        const float r = window_.IsMaximized() ? 0.0f : 8.0f;
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(wp, ImVec2(wp.x + ws.x, wp.y + ws.y), ImGui::GetColorU32(bar_bg), r, ImDrawFlags_RoundCornersTop);
        dl->AddLine(ImVec2(wp.x, wp.y + ws.y - 1.0f), ImVec2(wp.x + ws.x, wp.y + ws.y - 1.0f), ImGui::GetColorU32(ImGuiCol_Border), 1.0f);
    }

    const float line_h = ImGui::GetTextLineHeight();
    const float text_y = (kBarHeight - line_h) * 0.5f;
    const float btn_y = (kBarHeight - btn_h) * 0.5f;

    // Left: Logo + TaskBai title
    float cur_x = 16.0f;
    if (ID3D11ShaderResourceView* logo = icon_cache_.AppLogoSrv(); logo != nullptr) {
        constexpr float logo_sz = 20.0f;
        ImGui::SetCursorPos(ImVec2(cur_x, (kBarHeight - logo_sz) * 0.5f));
        ImGui::Image(ToImGuiTex(logo), ImVec2(logo_sz, logo_sz));
        cur_x += logo_sz + 9.0f;
    }

    ImGui::SetCursorPos(ImVec2(cur_x, text_y));
    if (font_bold_ != nullptr) ImGui::PushFont(font_bold_);
    ImGui::TextUnformatted("TaskBai");
    if (font_bold_ != nullptr) ImGui::PopFont();
    ImGui::SameLine(0.0f, 6.0f);
    ImGui::TextDisabled("- Task Manager");

    const float win_w = ImGui::GetWindowWidth();
    const float start_x = win_w - (((has_update || is_updating) ? (upd_w + gap * 2.0f) : 0.0f) + btn_w * 3.0f + gap * 2.0f + right_pad);

    // Center: Rounded Search Bar (clamped so it never overlaps title or right buttons)
    const float left_limit = 230.0f;
    const float max_search_w = std::min(400.0f, start_x - left_limit - 24.0f);
    if (max_search_w >= 180.0f) {
        const float right_bound = start_x - max_search_w - 16.0f;
        const float search_x = std::clamp((win_w - max_search_w) * 0.5f, left_limit, std::max(left_limit, right_bound));
        const float search_h = 30.0f;
        const float search_y = (kBarHeight - search_h) * 0.5f;
        window_.SetTitleBarInteractiveSpan(static_cast<int>(search_x) - 2, static_cast<int>(search_x + max_search_w) + 2);

        const ImVec2 wp = ImGui::GetWindowPos();
        const ImVec2 sp0(wp.x + search_x, wp.y + search_y);
        const ImVec2 sp1(sp0.x + max_search_w, sp0.y + search_h);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(sp0, sp1, ImGui::GetColorU32(light ? ImVec4(1.0f, 1.0f, 1.0f, 1.0f) : ImVec4(0.08f, 0.095f, 0.12f, 1.0f)), 7.0f);
        dl->AddRect(sp0, sp1, ImGui::GetColorU32(ImGuiCol_Border), 7.0f, 0, 1.0f);
        DrawNavIcon(NavIcon::Search, ImVec2(sp0.x + 15.0f, sp0.y + search_h * 0.5f), ImGui::GetColorU32(ImGuiCol_TextDisabled));

        const float input_y = search_y + (search_h - ImGui::GetFrameHeight()) * 0.5f;
        ImGui::SetCursorPos(ImVec2(search_x + 26.0f, input_y));
        if (focus_search_next_) {
            ImGui::SetKeyboardFocusHere();
            focus_search_next_ = false;
        }
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        ImGui::PushStyleColor(ImGuiCol_FrameBgActive, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        ImGui::SetNextItemWidth(max_search_w - 52.0f);
        if (ImGui::InputTextWithHint("##GlobalSearch", "Search processes, PIDs, or services (Ctrl+F)", filter_buf_, sizeof(filter_buf_))) {
            rows_dirty_ = true;
            if (filter_buf_[0] != '\0' && active_tab_ == ActiveTab::Dashboard) {
                SwitchTab(ActiveTab::Processes);
            }
        }
        ImGui::PopStyleColor(3);

        if (filter_buf_[0] != '\0') {
            ImGui::SetCursorPos(ImVec2(search_x + max_search_w - 24.0f, search_y + (search_h - 20.0f) * 0.5f));
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, 0.0f));
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
            if (ImGui::Button("x##ClrSearch", ImVec2(20.0f, 20.0f))) {
                filter_buf_[0] = '\0';
                rows_dirty_ = true;
            }
            ImGui::PopStyleColor();
            ImGui::PopStyleVar();
        }
    } else {
        window_.SetTitleBarInteractiveSpan(0, 0);
    }

    // Right: Auto-update button / progress + window controls
    ImGui::SetCursorPos(ImVec2(start_x, btn_y));
    if (has_update) {
        const ImVec4 cy = AccentImVec4(theme_mode_);
        ImGui::PushStyleColor(ImGuiCol_Button, cy);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(cy.x * 0.90f, cy.y * 0.90f, cy.z * 0.90f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
        char u_lbl[48]{};
        std::snprintf(u_lbl, sizeof(u_lbl), "Update %s", upd.release.tag_name.c_str());
        if (ImGui::Button(u_lbl, ImVec2(upd_w, btn_h))) {
            updater_.DownloadAndInstallAsync(window_.Handle());
        }
        ImGui::PopStyleColor(3);
        ImGui::SameLine(0.0f, gap * 2.0f);
    } else if (is_updating) {
        const ImVec4 cy = AccentImVec4(theme_mode_);
        char pct_lbl[32]{};
        if (upd.phase == UpdatePhase::Verifying) std::snprintf(pct_lbl, sizeof(pct_lbl), "Verifying...");
        else if (upd.phase == UpdatePhase::ReadyToRestart) std::snprintf(pct_lbl, sizeof(pct_lbl), "Restarting...");
        else std::snprintf(pct_lbl, sizeof(pct_lbl), "Updating %d%%", static_cast<int>(upd.progress * 100.0f));

        ImGui::SetCursorPosY(text_y);
        ImGui::TextColored(cy, "%s", pct_lbl);
        ImGui::SameLine(0.0f, 8.0f);

        const float bar_w = std::max(72.0f, upd_w - ImGui::CalcTextSize(pct_lbl).x - 10.0f);
        const float bar_h = 8.0f;
        const ImVec2 bp0(ImGui::GetCursorScreenPos().x, ImGui::GetWindowPos().y + (kBarHeight - bar_h) * 0.5f);
        const ImVec2 bp1(bp0.x + bar_w, bp0.y + bar_h);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(bp0, bp1, ImGui::GetColorU32(light ? ImVec4(0.82f, 0.85f, 0.89f, 1.0f) : ImVec4(0.14f, 0.17f, 0.22f, 1.0f)), 4.0f);
        const float fill_w = std::max(6.0f, bar_w * std::clamp(upd.progress, 0.0f, 1.0f));
        dl->AddRectFilled(bp0, ImVec2(bp0.x + fill_w, bp1.y), ImGui::GetColorU32(cy), 4.0f);
        ImGui::Dummy(ImVec2(bar_w, 1.0f));
    }

    const float ctrl_x = win_w - (btn_w * 3.0f + gap * 2.0f + right_pad);
    ImGui::SetCursorPos(ImVec2(ctrl_x, btn_y));
    if (DrawWindowControlButton("##WinMin", WinCtrlIcon::Minimize, btn_w, btn_h, light)) window_.Minimize();
    ImGui::SameLine(0.0f, gap);
    if (DrawWindowControlButton("##WinMax", window_.IsMaximized() ? WinCtrlIcon::Restore : WinCtrlIcon::Maximize, btn_w, btn_h, light)) window_.ToggleMaximize();
    ImGui::SameLine(0.0f, gap);
    if (DrawWindowControlButton("##WinClose", WinCtrlIcon::Close, btn_w, btn_h, light)) window_.Close();

    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

void Application::DrawSidebar(const SystemSnapshot* snap) {
    const float sb_w = sidebar_collapsed_ ? 54.0f : 224.0f;
    const bool light = (theme_mode_ == ThemeMode::Light);
    const ImVec4 accent = AccentImVec4(theme_mode_);

    ImVec4 sb_bg;
    if (light) sb_bg = ImVec4(0.945f, 0.955f, 0.968f, 1.00f);
    else if (theme_mode_ == ThemeMode::OledDark) sb_bg = ImVec4(0.014f, 0.017f, 0.024f, 1.00f);
    else sb_bg = ImVec4(0.047f, 0.055f, 0.070f, 1.00f);

    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, sb_bg);
    ImGui::BeginChild("##Sidebar", ImVec2(sb_w, 0.0f), false, ImGuiWindowFlags_NoScrollbar);
    {
        const ImVec2 wp = ImGui::GetWindowPos();
        const ImVec2 ws = ImGui::GetWindowSize();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddLine(ImVec2(wp.x + ws.x - 1.0f, wp.y), ImVec2(wp.x + ws.x - 1.0f, wp.y + ws.y), ImGui::GetColorU32(ImGuiCol_Border), 1.0f);

        // Hamburger collapse toggle at top
        ImGui::SetCursorPos(ImVec2(8.0f, 8.0f));
        const ImVec2 hp0 = ImGui::GetCursorScreenPos();
        if (ImGui::InvisibleButton("##ToggleSidebar", ImVec2(36.0f, 32.0f))) {
            sidebar_collapsed_ = !sidebar_collapsed_;
        }
        if (ImGui::IsItemHovered()) {
            dl->AddRectFilled(hp0, ImVec2(hp0.x + 36.0f, hp0.y + 32.0f),
                ImGui::GetColorU32(light ? ImVec4(0.88f, 0.90f, 0.93f, 1.0f) : ImVec4(0.14f, 0.16f, 0.20f, 1.0f)), 6.0f);
        }
        DrawNavIcon(NavIcon::Hamburger, ImVec2(hp0.x + 18.0f, hp0.y + 16.0f), ImGui::GetColorU32(ImGuiCol_Text));

        ImGui::SetCursorPosY(46.0f);

        auto draw_nav_item = [&](const char* id, NavIcon icon, const char* label, bool selected, const char* badge, bool has_chevron, bool chev_expanded) -> bool {
            const float item_h = 34.0f;
            const float pad_x = 8.0f;
            const float item_w = sb_w - pad_x * 2.0f;
            ImGui::SetCursorPosX(pad_x);
            const ImVec2 p0 = ImGui::GetCursorScreenPos();
            const ImVec2 p1(p0.x + item_w, p0.y + item_h);
            const bool clicked = ImGui::InvisibleButton(id, ImVec2(item_w, item_h));
            const bool hovered = ImGui::IsItemHovered();

            if (selected) {
                const ImVec4 sel_bg = light ? ImVec4(0.885f, 0.912f, 0.945f, 0.95f) : ImVec4(accent.x, accent.y, accent.z, 0.16f);
                dl->AddRectFilled(p0, p1, ImGui::GetColorU32(sel_bg), 6.0f);
                // Vertical Fluent accent pill indicator on left edge
                dl->AddRectFilled(ImVec2(p0.x + 1.0f, p0.y + 8.0f), ImVec2(p0.x + 4.0f, p1.y - 8.0f), ImGui::GetColorU32(accent), 2.0f);
            } else if (hovered) {
                const ImVec4 hov_bg = light ? ImVec4(0.905f, 0.922f, 0.946f, 0.85f) : ImVec4(0.12f, 0.14f, 0.18f, 0.85f);
                dl->AddRectFilled(p0, p1, ImGui::GetColorU32(hov_bg), 6.0f);
            }

            const ImU32 fg = selected ? ImGui::GetColorU32(accent) : ImGui::GetColorU32(ImGuiCol_Text);
            DrawNavIcon(icon, ImVec2(p0.x + 19.0f, p0.y + item_h * 0.5f), fg);

            if (!sidebar_collapsed_) {
                if (selected && font_bold_ != nullptr) ImGui::PushFont(font_bold_);
                dl->AddText(ImVec2(p0.x + 38.0f, p0.y + (item_h - ImGui::GetTextLineHeight()) * 0.5f),
                            ImGui::GetColorU32(ImGuiCol_Text), label);
                if (selected && font_bold_ != nullptr) ImGui::PopFont();

                if (badge != nullptr && badge[0] != '\0') {
                    const ImVec2 bsz = ImGui::CalcTextSize(badge);
                    const float bx1 = p1.x - 8.0f;
                    const float bx0 = bx1 - bsz.x - 10.0f;
                    const float by0 = p0.y + (item_h - (bsz.y + 4.0f)) * 0.5f;
                    dl->AddRectFilled(ImVec2(bx0, by0), ImVec2(bx1, by0 + bsz.y + 4.0f),
                        ImGui::GetColorU32(light ? ImVec4(0.86f, 0.89f, 0.93f, 1.0f) : ImVec4(0.14f, 0.17f, 0.22f, 1.0f)), 5.0f);
                    dl->AddText(ImVec2(bx0 + 5.0f, by0 + 2.0f), ImGui::GetColorU32(ImGuiCol_TextDisabled), badge);
                } else if (has_chevron) {
                    DrawChevronIcon(ImVec2(p1.x - 14.0f, p0.y + item_h * 0.5f), chev_expanded, ImGui::GetColorU32(ImGuiCol_TextDisabled));
                }
            } else if (hovered) {
                ImGui::SetTooltip("%s", label);
            }

            ImGui::Dummy(ImVec2(0.0f, 3.0f));
            return clicked;
        };

        auto draw_perf_sub = [&](const char* id, NavIcon icon, const char* label, const char* val_text, PerfFocus focus) {
            if (sidebar_collapsed_) return;
            const float item_h = 27.0f;
            const float pad_x = 18.0f;
            const float item_w = sb_w - pad_x - 8.0f;
            ImGui::SetCursorPosX(pad_x);
            const ImVec2 p0 = ImGui::GetCursorScreenPos();
            const ImVec2 p1(p0.x + item_w, p0.y + item_h);
            const bool selected = (active_tab_ == ActiveTab::Performance && perf_focus_ == focus);
            const bool clicked = ImGui::InvisibleButton(id, ImVec2(item_w, item_h));
            const bool hovered = ImGui::IsItemHovered();

            if (selected) {
                dl->AddRectFilled(p0, p1, ImGui::GetColorU32(ImVec4(accent.x, accent.y, accent.z, light ? 0.12f : 0.18f)), 5.0f);
            } else if (hovered) {
                dl->AddRectFilled(p0, p1, ImGui::GetColorU32(light ? ImVec4(0.905f, 0.922f, 0.946f, 0.70f) : ImVec4(0.11f, 0.13f, 0.17f, 0.70f)), 5.0f);
            }

            const ImU32 ic_col = selected ? ImGui::GetColorU32(accent) : ImGui::GetColorU32(ImGuiCol_TextDisabled);
            DrawNavIcon(icon, ImVec2(p0.x + 14.0f, p0.y + item_h * 0.5f), ic_col);
            dl->AddText(ImVec2(p0.x + 30.0f, p0.y + (item_h - ImGui::GetTextLineHeight()) * 0.5f),
                        selected ? ImGui::GetColorU32(accent) : ImGui::GetColorU32(ImGuiCol_Text), label);

            if (val_text != nullptr && val_text[0] != '\0') {
                const float vw = ImGui::CalcTextSize(val_text).x;
                dl->AddText(ImVec2(p1.x - vw - 8.0f, p0.y + (item_h - ImGui::GetTextLineHeight()) * 0.5f),
                            ImGui::GetColorU32(ImGuiCol_TextDisabled), val_text);
            }

            if (clicked) {
                perf_focus_ = focus;
                SwitchTab(ActiveTab::Performance);
            }
            ImGui::Dummy(ImVec2(0.0f, 2.0f));
        };

        if (draw_nav_item("##NavDash", NavIcon::Dashboard, "Dashboard", active_tab_ == ActiveTab::Dashboard, nullptr, false, false)) {
            SwitchTab(ActiveTab::Dashboard);
        }

        char proc_badge[24]{};
        if (snap != nullptr) std::snprintf(proc_badge, sizeof(proc_badge), "%u", snap->total_processes);
        if (draw_nav_item("##NavProc", NavIcon::Processes, "Processes", active_tab_ == ActiveTab::Processes, proc_badge, false, false)) {
            SwitchTab(ActiveTab::Processes);
        }

        if (draw_nav_item("##NavPerf", NavIcon::Performance, "Performance", active_tab_ == ActiveTab::Performance && perf_focus_ == PerfFocus::All, nullptr, true, perf_nav_expanded_)) {
            if (active_tab_ == ActiveTab::Performance && perf_focus_ == PerfFocus::All) {
                perf_nav_expanded_ = !perf_nav_expanded_;
            } else {
                perf_focus_ = PerfFocus::All;
                perf_nav_expanded_ = true;
                SwitchTab(ActiveTab::Performance);
            }
        }

        if (perf_nav_expanded_ && !sidebar_collapsed_) {
            char b_cpu[16]{}, b_ram[16]{}, b_dsk[24]{}, b_net[24]{}, b_gpu[16]{};
            if (snap != nullptr) {
                std::snprintf(b_cpu, sizeof(b_cpu), "%.0f%%", snap->total_cpu_percent);
                std::snprintf(b_ram, sizeof(b_ram), "%.0f%%", snap->memory.memory_load_percent);
                std::snprintf(b_dsk, sizeof(b_dsk), "%s", FormatDiskMbPerSec(snap->total_disk_read_bps + snap->total_disk_write_bps).c_str());
                std::snprintf(b_net, sizeof(b_net), "%s", FormatNetworkMbps(snap->network.recv_bps + snap->network.sent_bps).c_str());
                std::snprintf(b_gpu, sizeof(b_gpu), "%.0f%%", snap->gpu.utilization_percent);
            }
            draw_perf_sub("##SubCpu", NavIcon::Cpu, "CPU", b_cpu, PerfFocus::Cpu);
            draw_perf_sub("##SubRam", NavIcon::Memory, "Memory", b_ram, PerfFocus::Memory);
            draw_perf_sub("##SubDsk", NavIcon::Disk, "Disk", b_dsk, PerfFocus::Disk);
            draw_perf_sub("##SubNet", NavIcon::Network, "Network", b_net, PerfFocus::Network);
            draw_perf_sub("##SubGpu", NavIcon::Gpu, "GPU", b_gpu, PerfFocus::Gpu);
            ImGui::Dummy(ImVec2(0.0f, 3.0f));
        }

        char conn_badge[24]{};
        if (connections_loaded_) std::snprintf(conn_badge, sizeof(conn_badge), "%zu", conn_items_.size());
        if (draw_nav_item("##NavConn", NavIcon::Network, "Connections", active_tab_ == ActiveTab::Connections, conn_badge, false, false)) {
            SwitchTab(ActiveTab::Connections);
        }

        if (draw_nav_item("##NavHw", NavIcon::Hardware, "Hardware", active_tab_ == ActiveTab::Hardware, nullptr, false, false)) {
            SwitchTab(ActiveTab::Hardware);
        }

        char svc_badge[24]{};
        if (services_loaded_) {
            uint32_t run_c = 0;
            for (const auto& s : service_items_) if (s.state == SERVICE_RUNNING) ++run_c;
            std::snprintf(svc_badge, sizeof(svc_badge), "%u", run_c);
        }
        if (draw_nav_item("##NavSvc", NavIcon::Services, "Services", active_tab_ == ActiveTab::Services, svc_badge, false, false)) {
            SwitchTab(ActiveTab::Services);
        }

        if (draw_nav_item("##NavStp", NavIcon::Startup, "Startup Apps", active_tab_ == ActiveTab::Startup, nullptr, false, false)) {
            SwitchTab(ActiveTab::Startup);
        }

        if (draw_nav_item("##NavSet", NavIcon::Settings, "Settings", active_tab_ == ActiveTab::Settings, nullptr, false, false)) {
            SwitchTab(ActiveTab::Settings);
        }

        // Bottom live status footer (matching preview bottom-left anchor)
        const float footer_h = 56.0f;
        const float footer_y = ws.y - footer_h;
        if (footer_y > ImGui::GetCursorPosY() + 8.0f) {
            dl->AddLine(ImVec2(wp.x + 12.0f, wp.y + footer_y), ImVec2(wp.x + ws.x - 12.0f, wp.y + footer_y), ImGui::GetColorU32(ImGuiCol_Border), 1.0f);
            const ImVec2 dot_c(wp.x + (sidebar_collapsed_ ? ws.x * 0.5f : 22.0f), wp.y + footer_y + footer_h * 0.5f);
            const ImVec4 dot_col = snapshot_engine_.IsPaused()
                ? ImVec4(0.88f, 0.58f, 0.14f, 1.0f)
                : (light ? ImVec4(0.06f, 0.54f, 0.28f, 1.0f) : ImVec4(0.28f, 0.86f, 0.54f, 1.0f));
            dl->AddCircleFilled(dot_c, 4.5f, ImGui::GetColorU32(dot_col));

            if (!sidebar_collapsed_) {
                char line1[48]{};
                std::snprintf(line1, sizeof(line1), "TaskBai v%s", kVersionString);
                if (font_bold_ != nullptr) ImGui::PushFont(font_bold_);
                dl->AddText(ImVec2(wp.x + 36.0f, wp.y + footer_y + 9.0f), ImGui::GetColorU32(ImGuiCol_Text), line1);
                if (font_bold_ != nullptr) ImGui::PopFont();

                const char* mode_txt = snapshot_engine_.IsPaused()
                    ? (priv_status_.is_elevated ? "Admin • Paused" : "User • Paused")
                    : (priv_status_.is_elevated ? "Admin • Live" : "User • Live");
                dl->AddText(ImVec2(wp.x + 36.0f, wp.y + footer_y + 27.0f), ImGui::GetColorU32(ImGuiCol_TextDisabled), mode_txt);
            }
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

void Application::DrawActionToolbar(const SystemSnapshot* snap) {
    constexpr float kToolH = 42.0f;
    constexpr float btn_h = 26.0f;
    const float btn_y = (kToolH - btn_h) * 0.5f;
    const bool light = (theme_mode_ == ThemeMode::Light);
    const ImVec4 accent = AccentImVec4(theme_mode_);

    ImVec4 bar_bg = light ? ImVec4(0.975f, 0.980f, 0.988f, 1.00f)
                          : (theme_mode_ == ThemeMode::OledDark ? ImVec4(0.020f, 0.024f, 0.032f, 1.00f)
                                                                : ImVec4(0.062f, 0.072f, 0.090f, 1.00f));

    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, bar_bg);
    ImGui::BeginChild("##ActionToolbar", ImVec2(0.0f, kToolH), false, ImGuiWindowFlags_NoScrollbar);
    {
        const ImVec2 wp = ImGui::GetWindowPos();
        const ImVec2 ws = ImGui::GetWindowSize();
        ImGui::GetWindowDrawList()->AddLine(
            ImVec2(wp.x, wp.y + ws.y - 1.0f),
            ImVec2(wp.x + ws.x, wp.y + ws.y - 1.0f),
            ImGui::GetColorU32(ImGuiCol_Border), 1.0f
        );

        // Left: current section title + live status toast
        const char* tab_title = "Dashboard";
        switch (active_tab_) {
            case ActiveTab::Dashboard:   tab_title = "Dashboard"; break;
            case ActiveTab::Processes:   tab_title = "Processes"; break;
            case ActiveTab::Performance: tab_title = "Performance"; break;
            case ActiveTab::Connections: tab_title = "Active Network Connections"; break;
            case ActiveTab::Hardware:    tab_title = "System Hardware"; break;
            case ActiveTab::Services:    tab_title = "Services"; break;
            case ActiveTab::Startup:     tab_title = "Startup Apps"; break;
            case ActiveTab::Settings:    tab_title = "Settings"; break;
        }
        const bool can_end = (has_selection_ && snap != nullptr &&
                              (active_tab_ == ActiveTab::Processes || active_tab_ == ActiveTab::Dashboard));
        constexpr float run_w = 104.0f;
        constexpr float end_w = 78.0f;
        constexpr float pause_w = 64.0f;
        constexpr float rate_w = 38.0f;
        constexpr float g = 5.0f;
        const float cluster_w = run_w + end_w + pause_w + rate_w * 3.0f + g * 6.0f + 22.0f;
        const float rx = std::max(140.0f, ImGui::GetWindowWidth() - cluster_w);

        if (font_bold_ != nullptr) ImGui::PushFont(font_bold_);
        ImGui::SetCursorPos(ImVec2(22.0f, (kToolH - ImGui::GetTextLineHeight()) * 0.5f));
        ImGui::TextUnformatted(tab_title);
        if (font_bold_ != nullptr) ImGui::PopFont();

        if (!status_message_.empty() && (active_tab_ == ActiveTab::Processes || active_tab_ == ActiveTab::Dashboard)) {
            const float msg_x = ImGui::GetCursorPosX() + 14.0f;
            if (rx - msg_x > 40.0f) {
                ImGui::SameLine(0.0f, 14.0f);
                ImGui::PushClipRect(ImVec2(wp.x + msg_x, wp.y), ImVec2(wp.x + rx - 12.0f, wp.y + kToolH), true);
                ImGui::TextColored(
                    status_ok_
                        ? (light ? ImVec4(0.04f, 0.44f, 0.22f, 1.0f) : ImVec4(0.38f, 0.84f, 0.58f, 1.0f))
                        : ImVec4(0.84f, 0.20f, 0.18f, 1.0f),
                    "%s", status_message_.c_str()
                );
                ImGui::PopClipRect();
            }
        }

        ImGui::SetCursorPos(ImVec2(rx, btn_y));
        if (ImGui::Button("Run New Task", ImVec2(run_w, btn_h))) {
            open_run_task_popup_ = true;
        }
        ImGui::SameLine(0.0f, g);

        ImGui::BeginDisabled(!can_end);
        if (can_end) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.80f, 0.22f, 0.24f, light ? 0.90f : 0.85f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.88f, 0.28f, 0.30f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
        }
        if (ImGui::Button("End Task", ImVec2(end_w, btn_h)) && can_end) {
            SetStatusBanner(TerminateTargetProcess(selected_pid_));
            snapshot_engine_.RequestImmediateRefresh();
        }
        if (can_end) ImGui::PopStyleColor(3);
        ImGui::EndDisabled();

        ImGui::SameLine(0.0f, g * 2.0f);
        const bool paused = snapshot_engine_.IsPaused();
        if (paused) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.88f, 0.58f, 0.14f, light ? 0.32f : 0.55f));
        if (ImGui::Button(paused ? "Resume" : "Pause", ImVec2(pause_w, btn_h))) snapshot_engine_.SetPaused(!paused);
        if (paused) ImGui::PopStyleColor();

        ImGui::SameLine(0.0f, g);
        const uint32_t cur_ms = snapshot_engine_.IntervalMs();
        const std::pair<const char*, uint32_t> rates[] = {{"0.5s", 500u}, {"1s", 1000u}, {"2s", 2000u}};
        for (size_t ri = 0; ri < 3; ++ri) {
            const auto [lbl, ms] = rates[ri];
            if (cur_ms == ms) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(accent.x, accent.y, accent.z, light ? 0.20f : 0.34f));
            if (ImGui::Button(lbl, ImVec2(rate_w, btn_h))) snapshot_engine_.SetIntervalMs(ms);
            if (cur_ms == ms) ImGui::PopStyleColor();
            if (ri < 2) ImGui::SameLine(0.0f, g);
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

void Application::DrawDashboardTab(const SystemSnapshot* snap) {
    if (snap == nullptr) {
        ImGui::TextDisabled("Collecting initial system snapshot...");
        return;
    }

    const bool light = (theme_mode_ == ThemeMode::Light);
    const ImVec4 accent = AccentImVec4(theme_mode_);
    const ImVec4 ram_col = light ? ImVec4(0.36f, 0.24f, 0.72f, 1.0f) : ImVec4(0.62f, 0.50f, 0.98f, 1.0f);
    const ImVec4 gpu_col = light ? ImVec4(0.05f, 0.54f, 0.36f, 1.0f) : ImVec4(0.24f, 0.84f, 0.62f, 1.0f);
    const ImVec4 net_col = light ? ImVec4(0.04f, 0.44f, 0.68f, 1.0f) : ImVec4(0.34f, 0.78f, 0.96f, 1.0f);
    const ImVec4 ok_bg = light ? ImVec4(0.06f, 0.52f, 0.26f, 0.13f) : ImVec4(0.14f, 0.52f, 0.30f, 0.28f);
    const ImVec4 ok_fg = light ? ImVec4(0.04f, 0.44f, 0.20f, 1.00f) : ImVec4(0.36f, 0.88f, 0.56f, 1.00f);

    const float avail_w = ImGui::GetContentRegionAvail().x;
    constexpr float gap = 12.0f;
    const float kpi_w = (avail_w - gap * 3.0f) * 0.25f;
    constexpr float kpi_h = 108.0f;
    constexpr ImGuiChildFlags kpi_flags = ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding;
    constexpr ImGuiWindowFlags no_scroll = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;

    // --- TOP ROW: 4 KPI SUMMARY CARDS ---
    const float kpi_icon_cy = ImGui::GetTextLineHeight() * 0.5f;

    // 1. CPU Card
    ImGui::BeginChild("##DashCpu", ImVec2(kpi_w, kpi_h), kpi_flags, no_scroll);
    {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        DrawNavIcon(NavIcon::Cpu, ImVec2(p.x + 7.0f, p.y + kpi_icon_cy), ImGui::GetColorU32(accent));
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 19.0f);
        if (font_bold_ != nullptr) ImGui::PushFont(font_bold_);
        ImGui::TextUnformatted("CPU");
        if (font_bold_ != nullptr) ImGui::PopFont();

        char hero[24]{};
        std::snprintf(hero, sizeof(hero), "%.0f%%", smooth_cpu_);
        if (font_hero_ != nullptr) ImGui::PushFont(font_hero_);
        const float hero_w = ImGui::CalcTextSize(hero).x;
        ImGui::TextUnformatted(hero);
        if (font_hero_ != nullptr) ImGui::PopFont();

        if (snap->cpu_current_mhz > 0) {
            ImGui::TextDisabled("%.2f GHz, %zu threads", static_cast<double>(snap->cpu_current_mhz) / 1000.0, snap->core_cpu_percent.size());
        } else {
            ImGui::TextDisabled("%zu logical threads", snap->core_cpu_percent.size());
        }

        const ImVec2 wp = ImGui::GetWindowPos();
        const ImVec2 ws = ImGui::GetWindowSize();
        const float sx0 = std::max(wp.x + 16.0f + hero_w + 10.0f, wp.x + ws.x - 88.0f);
        const float sx1 = wp.x + ws.x - 14.0f;
        if (sx1 - sx0 >= 44.0f) {
            DrawMiniSparkline(snap->cpu_history, 100.0f, ImVec2(sx0, wp.y + 30.0f), ImVec2(sx1, wp.y + 68.0f), accent, light);
        }
    }
    ImGui::EndChild();
    ImGui::SameLine(0.0f, gap);

    // 2. Memory Card
    ImGui::BeginChild("##DashRam", ImVec2(kpi_w, kpi_h), kpi_flags, no_scroll);
    {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        DrawNavIcon(NavIcon::Memory, ImVec2(p.x + 7.0f, p.y + kpi_icon_cy), ImGui::GetColorU32(ram_col));
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 19.0f);
        if (font_bold_ != nullptr) ImGui::PushFont(font_bold_);
        ImGui::TextUnformatted("Memory");
        if (font_bold_ != nullptr) ImGui::PopFont();

        const std::string mem_hero = FormatBytes(snap->memory.used_phys_bytes);
        if (font_hero_ != nullptr) ImGui::PushFont(font_hero_);
        const float hero_w = ImGui::CalcTextSize(mem_hero.c_str()).x;
        ImGui::TextUnformatted(mem_hero.c_str());
        if (font_hero_ != nullptr) ImGui::PopFont();

        ImGui::TextDisabled("/ %s (%.0f%%)", FormatBytes(snap->memory.total_phys_bytes).c_str(), smooth_ram_);

        const ImVec2 wp = ImGui::GetWindowPos();
        const ImVec2 ws = ImGui::GetWindowSize();
        const float sx0 = std::max(wp.x + 16.0f + hero_w + 10.0f, wp.x + ws.x - 84.0f);
        const float sx1 = wp.x + ws.x - 14.0f;
        if (sx1 - sx0 >= 44.0f) {
            DrawMiniSparkline(snap->ram_history, 100.0f, ImVec2(sx0, wp.y + 30.0f), ImVec2(sx1, wp.y + 68.0f), ram_col, light);
        }
    }
    ImGui::EndChild();
    ImGui::SameLine(0.0f, gap);

    // 3. GPU & VRAM Card
    ImGui::BeginChild("##DashGpu", ImVec2(kpi_w, kpi_h), kpi_flags, no_scroll);
    {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        DrawNavIcon(NavIcon::Gpu, ImVec2(p.x + 7.0f, p.y + kpi_icon_cy), ImGui::GetColorU32(gpu_col));
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 19.0f);
        if (font_bold_ != nullptr) ImGui::PushFont(font_bold_);
        ImGui::TextUnformatted("Graphics");
        if (font_bold_ != nullptr) ImGui::PopFont();

        if (snap->gpu.available) {
            char hero[24]{};
            std::snprintf(hero, sizeof(hero), "%.0f%%", smooth_gpu_);
            if (font_hero_ != nullptr) ImGui::PushFont(font_hero_);
            ImGui::TextUnformatted(hero);
            if (font_hero_ != nullptr) ImGui::PopFont();
            ImGui::TextDisabled("VRAM %s / %s", FormatBytes(snap->gpu.vram_used_bytes).c_str(), FormatBytes(snap->gpu.vram_dedicated_bytes).c_str());

            const ImVec2 wp = ImGui::GetWindowPos();
            const ImVec2 ws = ImGui::GetWindowSize();
            if (ws.x >= 180.0f) {
                DrawDonutRing(ImVec2(wp.x + ws.x - 34.0f, wp.y + 42.0f), 17.0f, 5.0f, smooth_vram_ / 100.0f, gpu_col, light);
            }
        } else {
            ImGui::TextDisabled("No DXGI GPU");
        }
    }
    ImGui::EndChild();
    ImGui::SameLine(0.0f, gap);

    // 4. Network & Disk Card
    ImGui::BeginChild("##DashNet", ImVec2(0.0f, kpi_h), kpi_flags, no_scroll);
    {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        DrawNavIcon(NavIcon::Network, ImVec2(p.x + 7.0f, p.y + kpi_icon_cy), ImGui::GetColorU32(net_col));
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 19.0f);
        if (font_bold_ != nullptr) ImGui::PushFont(font_bold_);
        ImGui::TextUnformatted("Network & Disk");
        if (font_bold_ != nullptr) ImGui::PopFont();

        if (font_hero_ != nullptr) ImGui::PushFont(font_hero_);
        ImGui::TextUnformatted(FormatNetworkMbps(snap->network.recv_bps + snap->network.sent_bps).c_str());
        if (font_hero_ != nullptr) ImGui::PopFont();

        ImGui::TextDisabled("Disk %s  •  %u procs",
                            FormatDiskMbPerSec(snap->total_disk_read_bps + snap->total_disk_write_bps).c_str(),
                            snap->total_processes);
    }
    ImGui::EndChild();

    ImGui::Spacing();
    ImGui::Spacing();

    // --- MAIN SPLIT AREA: Left (~68%) Active Processes | Right (~32%) Quick Metrics & Controls ---
    const float left_w = (avail_w - gap) * 0.70f;
    const float body_h = std::max(280.0f, ImGui::GetContentRegionAvail().y - 4.0f);

    // Left Card: Top Active Apps & Processes
    ImGui::BeginChild("##DashProcsCard", ImVec2(left_w, body_h), ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding, no_scroll);
    {
        if (font_bold_ != nullptr) ImGui::PushFont(font_bold_);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Active Apps & Top Processes");
        if (font_bold_ != nullptr) ImGui::PopFont();

        ImGui::SameLine();
        const float link_w = 118.0f;
        ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - link_w);
        if (ImGui::Button("View All ->", ImVec2(link_w, 24.0f))) {
            SwitchTab(ActiveTab::Processes);
        }
        ImGui::Separator();
        ImGui::Spacing();

        // Cache top 14 active processes per snapshot sequence using partial_sort
        if (dash_cached_sequence_ != snap->sequence) {
            dash_top_indices_.clear();
            dash_top_indices_.reserve(snap->processes.size());
            for (size_t i = 0; i < snap->processes.size(); ++i) {
                if (snap->processes[i].pid == 0) continue;
                dash_top_indices_.push_back(i);
            }
            const size_t kLimit = std::min<size_t>(14u, dash_top_indices_.size());
            std::partial_sort(dash_top_indices_.begin(), dash_top_indices_.begin() + kLimit, dash_top_indices_.end(), [&](size_t a, size_t b) {
                const auto& pa = snap->processes[a];
                const auto& pb = snap->processes[b];
                if (pa.is_app != pb.is_app) return pa.is_app > pb.is_app;
                if (std::fabs(pa.cpu_percent - pb.cpu_percent) > 0.25) return pa.cpu_percent > pb.cpu_percent;
                return pa.working_set_bytes > pb.working_set_bytes;
            });
            dash_top_indices_.resize(kLimit);
            dash_cached_sequence_ = snap->sequence;
        }

        const ImVec4 bg_pill_bg = light ? ImVec4(0.45f, 0.48f, 0.54f, 0.13f) : ImVec4(0.28f, 0.32f, 0.38f, 0.28f);
        const ImVec4 bg_pill_fg = light ? ImVec4(0.32f, 0.36f, 0.42f, 1.00f) : ImVec4(0.68f, 0.72f, 0.78f, 1.00f);

        ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(7.0f, 4.0f));
        constexpr ImGuiTableFlags dash_tbl_flags =
            ImGuiTableFlags_Resizable |
            ImGuiTableFlags_RowBg |
            ImGuiTableFlags_BordersInnerH |
            ImGuiTableFlags_BordersInnerV |
            ImGuiTableFlags_ScrollY |
            ImGuiTableFlags_SizingFixedFit;
        if (ImGui::BeginTable("##DashProcTable", 7, dash_tbl_flags, ImVec2(0.0f, 0.0f))) {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, 88.0f);
            ImGui::TableSetupColumn("CPU", ImGuiTableColumnFlags_WidthFixed, 52.0f);
            ImGui::TableSetupColumn("Memory", ImGuiTableColumnFlags_WidthFixed, 74.0f);
            ImGui::TableSetupColumn("Disk", ImGuiTableColumnFlags_WidthFixed, 64.0f);
            ImGui::TableSetupColumn("GPU", ImGuiTableColumnFlags_WidthFixed, 46.0f);
            ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthFixed, 56.0f);

            ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
            ImGui::TableNextColumn(); DrawAlignedTableHeader("##dh_name", "Name", 0);
            ImGui::TableNextColumn(); DrawAlignedTableHeader("##dh_type", "Type", 1);
            ImGui::TableNextColumn(); DrawAlignedTableHeader("##dh_cpu", "CPU", 2);
            ImGui::TableNextColumn(); DrawAlignedTableHeader("##dh_mem", "Memory", 2);
            ImGui::TableNextColumn(); DrawAlignedTableHeader("##dh_dsk", "Disk", 2);
            ImGui::TableNextColumn(); DrawAlignedTableHeader("##dh_gpu", "GPU", 2);
            ImGui::TableNextColumn(); DrawAlignedTableHeader("##dh_act", "Action", 1);

            constexpr float kDashRowH = 30.0f;
            constexpr float kSelH = 22.0f;
            const float line_h = ImGui::GetTextLineHeight();
            const float text_off_y = (kSelH - line_h) * 0.5f;

            for (size_t idx : dash_top_indices_) {
                const ProcessEntry& p = snap->processes[idx];
                ImGui::TableNextRow(ImGuiTableRowFlags_None, kDashRowH);
                ImGui::TableNextColumn();
                ImGui::PushID(static_cast<int>(p.pid));
                const bool sel = (has_selection_ && selected_pid_ == p.pid);
                const ImVec2 cs = ImGui::GetCursorPos();
                if (ImGui::Selectable("##drow", sel, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap | ImGuiSelectableFlags_AllowDoubleClick, ImVec2(0.0f, kSelH))) {
                    selected_pid_ = p.pid;
                    has_selection_ = true;
                    if (ImGui::IsMouseDoubleClicked(0)) {
                        OpenProcessInspector(p.pid, p.display_name, p.name);
                    }
                }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
                    ImGui::SetTooltip("%s (%s, PID %u)\nDouble-click for Properties & Signature", p.display_name.c_str(), p.name.c_str(), p.pid);
                }
                if (ImGui::BeginPopupContextItem("DashRowCtx")) {
                    selected_pid_ = p.pid;
                    has_selection_ = true;
                    if (ImGui::MenuItem("Properties & Signature...")) OpenProcessInspector(p.pid, p.display_name, p.name);
                    ImGui::Separator();
                    if (ImGui::MenuItem("Open File Location")) SetStatusBanner(OpenTargetFileLocation(p.pid));
                    ImGui::Separator();
                    if (ImGui::MenuItem("End Task")) { SetStatusBanner(TerminateTargetProcess(p.pid)); snapshot_engine_.RequestImmediateRefresh(); }
                    ImGui::EndPopup();
                }

                ImGui::SetCursorPos(ImVec2(cs.x + 2.0f, cs.y + (kSelH - 16.0f) * 0.5f));
                if (ID3D11ShaderResourceView* srv = icon_cache_.GetProcessIcon(p.pid, p.create_time); srv != nullptr) {
                    ImGui::Image(ToImGuiTex(srv), ImVec2(16.0f, 16.0f));
                    ImGui::SameLine(0.0f, 7.0f);
                }
                ImGui::SetCursorPosY(cs.y + text_off_y);
                ImGui::TextUnformatted(p.display_name.c_str());

                // Centered uniform Type badge matching centered Type header
                ImGui::TableNextColumn();
                {
                    const float cell_avail_w = ImGui::GetContentRegionAvail().x;
                    const float bw = std::min(78.0f, std::max(28.0f, cell_avail_w));
                    const float off_x = std::max(0.0f, (cell_avail_w - bw) * 0.5f);
                    ImGui::SetCursorPos(ImVec2(ImGui::GetCursorPosX() + off_x, ImGui::GetCursorPosY() + (kSelH - 20.0f) * 0.5f));
                    if (p.is_app) DrawFixedBadge("App", bw, 20.0f, ok_bg, ok_fg);
                    else DrawFixedBadge("Background", bw, 20.0f, bg_pill_bg, bg_pill_fg);
                }

                char buf[24]{};
                ImGui::TableNextColumn();
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() + text_off_y);
                std::snprintf(buf, sizeof(buf), "%.1f%%", p.cpu_percent);
                RightAlignedText(buf);

                ImGui::TableNextColumn();
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() + text_off_y);
                RightAlignedText(FormatBytes(p.working_set_bytes).c_str());

                ImGui::TableNextColumn();
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() + text_off_y);
                RightAlignedText(FormatDiskMbPerSec(p.io_read_bps + p.io_write_bps).c_str());

                ImGui::TableNextColumn();
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() + text_off_y);
                std::snprintf(buf, sizeof(buf), "%.0f%%", p.gpu_percent);
                RightAlignedText(buf);

                // Centered End button matching centered Action header
                ImGui::TableNextColumn();
                {
                    const float cell_avail_w = ImGui::GetContentRegionAvail().x;
                    const float end_w = std::min(44.0f, std::max(28.0f, cell_avail_w));
                    const float off_x = std::max(0.0f, (cell_avail_w - end_w) * 0.5f);
                    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4.0f, 1.0f));
                    ImGui::SetCursorPos(ImVec2(ImGui::GetCursorPosX() + off_x, ImGui::GetCursorPosY() + (kSelH - 20.0f) * 0.5f));
                    if (ImGui::Button("End", ImVec2(end_w, 20.0f))) {
                        SetStatusBanner(TerminateTargetProcess(p.pid));
                        snapshot_engine_.RequestImmediateRefresh();
                    }
                    ImGui::PopStyleVar();
                }
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
        ImGui::PopStyleVar();
    }
    ImGui::EndChild();

    ImGui::SameLine(0.0f, gap);

    // Right Card: Quick Metrics & Controls (matching preview's right column)
    ImGui::BeginChild("##DashHealthCard", ImVec2(0.0f, body_h), ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding);
    {
        if (font_bold_ != nullptr) ImGui::PushFont(font_bold_);
        ImGui::TextUnformatted("Quick Metrics & Controls");
        if (font_bold_ != nullptr) ImGui::PopFont();
        ImGui::Separator();
        ImGui::Spacing();

        ImGui::TextDisabled("Real-time CPU & Memory load");
        DrawDualSparklineCard("##DashDual", snap->cpu_history, snap->ram_history, accent, ram_col, light, 82.0f, snapshot_engine_.IntervalMs());

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        // Memory Health Donut Block
        const ImVec2 hp = ImGui::GetCursorScreenPos();
        const float ring_r = 21.0f;
        const float ring_x = ImGui::GetWindowPos().x + ImGui::GetWindowSize().x - 40.0f;
        const float ring_y = hp.y + 28.0f;
        ImGui::TextDisabled("Memory Utilization");
        if (font_hero_ != nullptr) ImGui::PushFont(font_hero_);
        ImGui::Text("%.0f%%", smooth_ram_);
        if (font_hero_ != nullptr) ImGui::PopFont();
        ImGui::TextDisabled("%s free of %s", FormatBytes(snap->memory.avail_phys_bytes).c_str(), FormatBytes(snap->memory.total_phys_bytes).c_str());
        if (ImGui::GetWindowSize().x >= 210.0f) {
            DrawDonutRing(ImVec2(ring_x, ring_y), ring_r, 5.5f, smooth_ram_ / 100.0f, accent, light);
        }

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        // Interactive Fluent Pill Toggle Switches (vertically centered with label)
        auto draw_toggle_row = [&](const char* id, const char* label, bool val) -> bool {
            const float row_y = ImGui::GetCursorPosY();
            const float line_h = ImGui::GetTextLineHeight();
            const float row_h = std::max(22.0f, line_h + 4.0f);
            ImGui::SetCursorPosY(row_y + (row_h - line_h) * 0.5f);
            ImGui::TextUnformatted(label);
            ImGui::SameLine();
            ImGui::SetCursorPos(ImVec2(ImGui::GetWindowContentRegionMax().x - 38.0f, row_y + (row_h - 20.0f) * 0.5f));
            const bool toggled = DrawToggleSwitch(id, val, accent, light);
            ImGui::SetCursorPosY(row_y + row_h);
            ImGui::Dummy(ImVec2(0.0f, 4.0f));
            return toggled;
        };

        const bool live = !snapshot_engine_.IsPaused();
        if (draw_toggle_row("##TgLive", "Live Telemetry", live)) {
            snapshot_engine_.SetPaused(live);
        }
        const bool pinned = window_.IsAlwaysOnTop();
        if (draw_toggle_row("##TgPin", "Always on Top", pinned)) {
            window_.SetAlwaysOnTop(!pinned);
        }
        if (draw_toggle_row("##TgDet", "Detailed Columns", prefs_.detailed_process_columns)) {
            prefs_.detailed_process_columns = !prefs_.detailed_process_columns;
            SaveUserPrefs(prefs_);
        }
        const bool dark = IsDarkTheme(theme_mode_);
        if (draw_toggle_row("##TgDark", "Dark Theme", dark)) {
            SetTheme(dark ? ThemeMode::Light : ThemeMode::OledDark, true);
        }
    }
    ImGui::EndChild();
}

void Application::RebuildDisplayRows(const SystemSnapshot& snap) {
    display_rows_.clear();
    app_count_ = 0;
    bg_count_ = 0;
    for (const auto& p : snap.processes) {
        if (p.is_app) ++app_count_;
        else ++bg_count_;
    }

    const std::string_view filter(filter_buf_);
    if (tree_view_ && filter.empty() && process_filter_ == ProcessFilterMode::All) {
        const auto tree = BuildProcessTreeRows(BuildNodeRefs(snap));
        display_rows_.reserve(tree.size());
        for (const auto& tr : tree) {
            DisplayRow r{};
            r.kind = DisplayRow::Kind::Process;
            r.proc_index = tr.original_index;
            r.depth = tr.depth;
            display_rows_.push_back(std::move(r));
        }
        cached_sequence_ = snap.sequence;
        rows_dirty_ = false;
        return;
    }

    auto matches_filter = [&](const ProcessEntry& p) -> bool {
        if (filter.empty()) return true;
        char pid_s[16]{};
        std::snprintf(pid_s, sizeof(pid_s), "%u", p.pid);
        return ContainsIgnoreCaseAscii(p.display_name, filter) ||
               ContainsIgnoreCaseAscii(p.name, filter) ||
               ContainsIgnoreCaseAscii(pid_s, filter);
    };

    const auto& procs = snap.processes;

    struct ClusterBucket {
        std::string key;
        std::string label;
        std::vector<size_t> indices;
        double sum_cpu = 0.0;
        uint64_t sum_mem = 0;
        double sum_disk = 0.0;
        double sum_net = 0.0;
        double sum_gpu = 0.0;
        uint64_t sum_vram = 0;
        uint64_t sum_priv = 0;
        uint32_t sum_threads = 0;
        uint32_t sum_handles = 0;
        uint32_t first_pid = 0;
    };

    auto build_group_clusters = [&](bool for_apps) -> std::vector<ClusterBucket> {
        std::unordered_map<std::string, size_t> key_to_bucket;
        std::vector<ClusterBucket> buckets;
        for (size_t i = 0; i < procs.size(); ++i) {
            const ProcessEntry& p = procs[i];
            if (p.is_app != for_apps) continue;
            if (!matches_filter(p)) continue;

            const std::string key = std::string(for_apps ? "A:" : "B:") + NormalizeAppGroupKey(p.display_name, p.name);
            auto it = key_to_bucket.find(key);
            if (it == key_to_bucket.end()) {
                key_to_bucket.emplace(key, buckets.size());
                ClusterBucket b{};
                b.key = key;
                b.label = p.display_name;
                b.first_pid = p.pid;
                buckets.push_back(std::move(b));
                it = key_to_bucket.find(key);
            }
            ClusterBucket& b = buckets[it->second];
            b.indices.push_back(i);
            b.sum_cpu = std::min(100.0, b.sum_cpu + p.cpu_percent);
            b.sum_mem += p.working_set_bytes;
            b.sum_disk += (p.io_read_bps + p.io_write_bps);
            b.sum_net += p.net_bps;
            b.sum_gpu = std::min(100.0, b.sum_gpu + p.gpu_percent);
            b.sum_vram += p.gpu_vram_bytes;
            b.sum_priv += p.private_bytes;
            b.sum_threads += p.thread_count;
            b.sum_handles += p.handle_count;
        }

        std::stable_sort(buckets.begin(), buckets.end(), [&](const ClusterBucket& a, const ClusterBucket& b) {
            int cmp = 0;
            switch (sort_column_) {
                case ProcessSortColumn::Name:         cmp = _stricmp(a.label.c_str(), b.label.c_str()); break;
                case ProcessSortColumn::Cpu:          cmp = (a.sum_cpu < b.sum_cpu) ? -1 : (a.sum_cpu > b.sum_cpu ? 1 : 0); break;
                case ProcessSortColumn::WorkingSet:   cmp = (a.sum_mem < b.sum_mem) ? -1 : (a.sum_mem > b.sum_mem ? 1 : 0); break;
                case ProcessSortColumn::Disk:         cmp = (a.sum_disk < b.sum_disk) ? -1 : (a.sum_disk > b.sum_disk ? 1 : 0); break;
                case ProcessSortColumn::Network:      cmp = (a.sum_net < b.sum_net) ? -1 : (a.sum_net > b.sum_net ? 1 : 0); break;
                case ProcessSortColumn::Gpu:          cmp = (a.sum_gpu < b.sum_gpu) ? -1 : (a.sum_gpu > b.sum_gpu ? 1 : 0); break;
                case ProcessSortColumn::Pid:          cmp = (a.first_pid < b.first_pid) ? -1 : (a.first_pid > b.first_pid ? 1 : 0); break;
                case ProcessSortColumn::GpuVram:      cmp = (a.sum_vram < b.sum_vram) ? -1 : (a.sum_vram > b.sum_vram ? 1 : 0); break;
                case ProcessSortColumn::PrivateBytes: cmp = (a.sum_priv < b.sum_priv) ? -1 : (a.sum_priv > b.sum_priv ? 1 : 0); break;
                case ProcessSortColumn::Threads:      cmp = (a.sum_threads < b.sum_threads) ? -1 : (a.sum_threads > b.sum_threads ? 1 : 0); break;
                case ProcessSortColumn::Handles:      cmp = (a.sum_handles < b.sum_handles) ? -1 : (a.sum_handles > b.sum_handles ? 1 : 0); break;
            }
            return cmp == 0 ? (a.first_pid < b.first_pid) : (sort_ascending_ ? (cmp < 0) : (cmp > 0));
        });
        return buckets;
    };

    auto emit_group = [&](bool for_apps, bool section_expanded, const std::vector<ClusterBucket>& buckets) {
        if (buckets.empty()) return;
        uint32_t total_in_group = 0;
        for (const auto& b : buckets) total_in_group += static_cast<uint32_t>(b.indices.size());

        DisplayRow hdr{};
        hdr.kind = DisplayRow::Kind::GroupHeader;
        hdr.is_apps_group = for_apps;
        hdr.group_count = total_in_group;
        display_rows_.push_back(std::move(hdr));
        if (!section_expanded) return;

        for (const auto& b : buckets) {
            if (b.indices.size() == 1) {
                DisplayRow row{};
                row.kind = DisplayRow::Kind::Process;
                row.is_apps_group = for_apps;
                row.proc_index = b.indices[0];
                display_rows_.push_back(std::move(row));
            } else {
                DisplayRow parent{};
                parent.kind = DisplayRow::Kind::AppCluster;
                parent.is_apps_group = for_apps;
                parent.group_count = static_cast<uint32_t>(b.indices.size());
                parent.proc_index = b.indices[0];
                parent.cluster_key = b.key;
                parent.cluster_label = b.label;
                parent.sum_cpu = b.sum_cpu;
                parent.sum_mem = b.sum_mem;
                parent.sum_disk_bps = b.sum_disk;
                parent.sum_net_bps = b.sum_net;
                parent.sum_gpu = b.sum_gpu;
                parent.sum_vram = b.sum_vram;
                parent.sum_private = b.sum_priv;
                parent.sum_threads = b.sum_threads;
                parent.sum_handles = b.sum_handles;
                parent.member_pids.reserve(b.indices.size());
                for (size_t idx : b.indices) parent.member_pids.push_back(procs[idx].pid);
                display_rows_.push_back(std::move(parent));

                if (expanded_clusters_.count(b.key) > 0) {
                    for (size_t idx : b.indices) {
                        DisplayRow child{};
                        child.kind = DisplayRow::Kind::Process;
                        child.is_apps_group = for_apps;
                        child.proc_index = idx;
                        child.depth = 1;
                        display_rows_.push_back(std::move(child));
                    }
                }
            }
        }
    };

    const bool show_apps = (process_filter_ == ProcessFilterMode::All || process_filter_ == ProcessFilterMode::Apps);
    const bool show_bg = (process_filter_ == ProcessFilterMode::All || process_filter_ == ProcessFilterMode::Background);
    if (show_apps) emit_group(true, apps_expanded_, build_group_clusters(true));
    if (show_bg) emit_group(false, bg_expanded_, build_group_clusters(false));

    cached_sequence_ = snap.sequence;
    rows_dirty_ = false;
}

void Application::DrawProcessesTab(const SystemSnapshot* snap) {
    if (snap == nullptr) {
        ImGui::TextDisabled("Collecting initial system snapshot...");
        return;
    }

    if (rows_dirty_ || cached_sequence_ != snap->sequence) RebuildDisplayRows(*snap);

    const bool light = (theme_mode_ == ThemeMode::Light);
    const ImVec4 accent = AccentImVec4(theme_mode_);

    auto draw_filter_pill = [&](const char* label, ProcessFilterMode mode, bool same_line_after) {
        const bool active = (process_filter_ == mode);
        if (active) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(accent.x, accent.y, accent.z, light ? 0.22f : 0.34f));
        if (ImGui::Button(label)) {
            process_filter_ = mode;
            rows_dirty_ = true;
        }
        if (active) ImGui::PopStyleColor();
        if (same_line_after) ImGui::SameLine(0.0f, 4.0f);
    };

    char lbl_all[32]{}, lbl_apps[32]{}, lbl_bg[40]{};
    std::snprintf(lbl_all, sizeof(lbl_all), "All (%u)", snap->total_processes);
    std::snprintf(lbl_apps, sizeof(lbl_apps), "Apps (%u)", app_count_);
    std::snprintf(lbl_bg, sizeof(lbl_bg), "Background (%u)", bg_count_);

    draw_filter_pill(lbl_all, ProcessFilterMode::All, true);
    draw_filter_pill(lbl_apps, ProcessFilterMode::Apps, true);
    draw_filter_pill(lbl_bg, ProcessFilterMode::Background, false);

    ImGui::Spacing();

    const int col_count = prefs_.detailed_process_columns ? 11 : 7;
    ImGuiTableFlags tf =
        ImGuiTableFlags_Resizable |
        ImGuiTableFlags_BordersOuter |
        ImGuiTableFlags_BordersInnerV |
        ImGuiTableFlags_ScrollY |
        ImGuiTableFlags_SizingFixedFit;
    if (!tree_view_ || filter_buf_[0] != '\0' || process_filter_ != ProcessFilterMode::All) tf |= ImGuiTableFlags_Sortable;

    const ProcessEntry* active_sel = nullptr;
    if (has_selection_) {
        for (const auto& p : snap->processes) {
            if (p.pid == selected_pid_) { active_sel = &p; break; }
        }
        if (active_sel == nullptr) has_selection_ = false;
    }
    const float footer_reserve = (active_sel != nullptr) ? 44.0f : 4.0f;
    const float line_h_proc = ImGui::GetTextLineHeight();
    const float kSelH = std::max(20.0f, std::ceil(line_h_proc + 2.0f));
    const float kUniformRowH = kSelH + 8.0f;

    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(9.0f, 4.0f));
    if (ImGui::BeginTable("##ProcessTable", col_count, tf, ImVec2(0.0f, ImGui::GetContentRegionAvail().y - footer_reserve))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_DefaultSort, 0.0f, static_cast<ImGuiID>(ProcessSortColumn::Name));
        ImGui::TableSetupColumn("CPU", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_PreferSortDescending, 76.0f, static_cast<ImGuiID>(ProcessSortColumn::Cpu));
        ImGui::TableSetupColumn("Memory", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_PreferSortDescending, 94.0f, static_cast<ImGuiID>(ProcessSortColumn::WorkingSet));
        ImGui::TableSetupColumn("Disk", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_PreferSortDescending, 82.0f, static_cast<ImGuiID>(ProcessSortColumn::Disk));
        ImGui::TableSetupColumn("Network", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_PreferSortDescending, 82.0f, static_cast<ImGuiID>(ProcessSortColumn::Network));
        ImGui::TableSetupColumn("GPU", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_PreferSortDescending, 64.0f, static_cast<ImGuiID>(ProcessSortColumn::Gpu));
        ImGui::TableSetupColumn("PID", ImGuiTableColumnFlags_WidthFixed, 64.0f, static_cast<ImGuiID>(ProcessSortColumn::Pid));
        if (prefs_.detailed_process_columns) {
            ImGui::TableSetupColumn("VRAM", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_PreferSortDescending, 82.0f, static_cast<ImGuiID>(ProcessSortColumn::GpuVram));
            ImGui::TableSetupColumn("Private", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_PreferSortDescending, 86.0f, static_cast<ImGuiID>(ProcessSortColumn::PrivateBytes));
            ImGui::TableSetupColumn("Threads", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_PreferSortDescending, 66.0f, static_cast<ImGuiID>(ProcessSortColumn::Threads));
            ImGui::TableSetupColumn("Handles", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_PreferSortDescending, 70.0f, static_cast<ImGuiID>(ProcessSortColumn::Handles));
        }
        ImGui::TableHeadersRow();

        if (ImGuiTableSortSpecs* ss = ImGui::TableGetSortSpecs(); ss && ss->SpecsDirty && ss->SpecsCount > 0) {
            sort_column_ = static_cast<ProcessSortColumn>(ss->Specs[0].ColumnUserID);
            sort_ascending_ = (ss->Specs[0].SortDirection == ImGuiSortDirection_Ascending);
            ss->SpecsDirty = false;
            RebuildDisplayRows(*snap);
        }

        const double total_phys = snap->memory.total_phys_bytes > 0 ? static_cast<double>(snap->memory.total_phys_bytes) : 1.0;

        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(display_rows_.size()));
        while (clipper.Step()) {
            for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
                const DisplayRow& dr = display_rows_[static_cast<size_t>(row)];

                if (dr.kind == DisplayRow::Kind::GroupHeader) {
                    ImGui::TableNextRow(ImGuiTableRowFlags_None, kUniformRowH);
                    ImGui::TableNextColumn();
                    char hdr[64]{};
                    std::snprintf(hdr, sizeof(hdr), "%s (%u)",
                                  dr.is_apps_group ? "Apps" : "Background processes",
                                  dr.group_count);
                    if (font_bold_ != nullptr) ImGui::PushFont(font_bold_);
                    ImGui::PushStyleColor(ImGuiCol_Text, accent);
                    if (ImGui::Selectable(hdr, false, ImGuiSelectableFlags_SpanAllColumns, ImVec2(0.0f, kSelH))) {
                        if (dr.is_apps_group) apps_expanded_ = !apps_expanded_;
                        else bg_expanded_ = !bg_expanded_;
                        rows_dirty_ = true;
                    }
                    ImGui::PopStyleColor();
                    if (font_bold_ != nullptr) ImGui::PopFont();

                    for (int c = 1; c < 6; ++c) {
                        ImGui::TableNextColumn();
                        if (prefs_.show_heat_tint) ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, Win10MetricCellBg(theme_mode_, 0.0, true));
                    }
                    for (int c = 6; c < col_count; ++c) ImGui::TableNextColumn();
                    continue;
                }

                if (dr.kind == DisplayRow::Kind::AppCluster) {
                    ImGui::TableNextRow(ImGuiTableRowFlags_None, kUniformRowH);
                    ImGui::TableNextColumn();

                    ImGui::PushID(dr.cluster_key.c_str());
                    const ImVec2 cell_start = ImGui::GetCursorPos();
                    const ImVec2 cell_scr = ImGui::GetCursorScreenPos();
                    const bool expanded = (expanded_clusters_.count(dr.cluster_key) > 0);
                    if (ImGui::Selectable("##cluster", false, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap, ImVec2(0.0f, kSelH))) {
                        if (expanded) expanded_clusters_.erase(dr.cluster_key);
                        else expanded_clusters_.insert(dr.cluster_key);
                        rows_dirty_ = true;
                    }
                    if (ImGui::BeginPopupContextItem("ClusterCtx")) {
                        if (ImGui::MenuItem(expanded ? "Collapse Group" : "Expand Group")) {
                            if (expanded) expanded_clusters_.erase(dr.cluster_key);
                            else expanded_clusters_.insert(dr.cluster_key);
                            rows_dirty_ = true;
                        }
                        ImGui::Separator();
                        if (ImGui::MenuItem("End All Processes in Group")) {
                            uint32_t killed = 0;
                            for (uint32_t mpid : dr.member_pids) {
                                if (TerminateTargetProcess(mpid).ok) ++killed;
                            }
                            SetStatusBanner({killed > 0, "Terminated " + std::to_string(killed) + " process(es) in group."});
                            snapshot_engine_.RequestImmediateRefresh();
                        }
                        ImGui::EndPopup();
                    }

                    const float sel_h = kSelH;
                    const float line_h = ImGui::GetTextLineHeight();
                    DrawChevronIcon(ImVec2(cell_scr.x + 6.0f, cell_scr.y + sel_h * 0.5f), expanded, ImGui::GetColorU32(ImGuiCol_TextDisabled));
                    ImGui::SetCursorPos(ImVec2(cell_start.x + 16.0f, cell_start.y + (sel_h - 16.0f) * 0.5f));
                    const ProcessEntry& rep = snap->processes[dr.proc_index];
                    if (ID3D11ShaderResourceView* icon_srv = icon_cache_.GetProcessIcon(rep.pid, rep.create_time); icon_srv != nullptr) {
                        ImGui::Image(ToImGuiTex(icon_srv), ImVec2(16.0f, 16.0f));
                        ImGui::SameLine(0.0f, 8.0f);
                    }
                    ImGui::SetCursorPosY(cell_start.y + (sel_h - line_h) * 0.5f);
                    ImGui::Text("%s (%u)", dr.cluster_label.c_str(), dr.group_count);
                    ImGui::PopID();

                    char num[32]{};
                    ImGui::TableNextColumn();
                    if (prefs_.show_heat_tint) ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, Win10MetricCellBg(theme_mode_, dr.sum_cpu / 30.0, false));
                    std::snprintf(num, sizeof(num), (dr.sum_cpu > 0.05 && dr.sum_cpu < 1.0) ? "%.1f%%" : "%.0f%%", dr.sum_cpu);
                    RightAlignedText(num);

                    ImGui::TableNextColumn();
                    if (prefs_.show_heat_tint) ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, Win10MetricCellBg(theme_mode_, (static_cast<double>(dr.sum_mem) / total_phys) * 5.0, false));
                    RightAlignedText(FormatBytes(dr.sum_mem).c_str());

                    ImGui::TableNextColumn();
                    if (prefs_.show_heat_tint) ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, Win10MetricCellBg(theme_mode_, dr.sum_disk_bps / (15.0 * 1024.0 * 1024.0), false));
                    RightAlignedText(FormatDiskMbPerSec(dr.sum_disk_bps).c_str());

                    ImGui::TableNextColumn();
                    if (prefs_.show_heat_tint) ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, Win10MetricCellBg(theme_mode_, dr.sum_net_bps / (2.0 * 1024.0 * 1024.0), false));
                    RightAlignedText(FormatNetworkMbps(dr.sum_net_bps).c_str());

                    ImGui::TableNextColumn();
                    if (prefs_.show_heat_tint) ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, Win10MetricCellBg(theme_mode_, dr.sum_gpu / 35.0, false));
                    std::snprintf(num, sizeof(num), (dr.sum_gpu > 0.05 && dr.sum_gpu < 1.0) ? "%.1f%%" : "%.0f%%", dr.sum_gpu);
                    RightAlignedText(num);

                    ImGui::TableNextColumn();
                    RightAlignedText("-");

                    if (prefs_.detailed_process_columns) {
                        ImGui::TableNextColumn(); RightAlignedText(dr.sum_vram > 0 ? FormatBytes(dr.sum_vram).c_str() : "0 B");
                        ImGui::TableNextColumn(); RightAlignedText(FormatBytes(dr.sum_private).c_str());
                        ImGui::TableNextColumn(); std::snprintf(num, sizeof(num), "%u", dr.sum_threads); RightAlignedText(num);
                        ImGui::TableNextColumn(); std::snprintf(num, sizeof(num), "%u", dr.sum_handles); RightAlignedText(num);
                    }
                    continue;
                }

                const ProcessEntry& p = snap->processes[dr.proc_index];
                ImGui::TableNextRow(ImGuiTableRowFlags_None, kUniformRowH);
                ImGui::TableNextColumn();

                ImGui::PushID(static_cast<int>(p.pid));
                const bool selected = (has_selection_ && selected_pid_ == p.pid);
                const ImVec2 cell_start = ImGui::GetCursorPos();

                if (ImGui::Selectable("##row", selected, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap | ImGuiSelectableFlags_AllowDoubleClick, ImVec2(0.0f, kSelH))) {
                    selected_pid_ = p.pid;
                    has_selection_ = true;
                    if (ImGui::IsMouseDoubleClicked(0)) {
                        OpenProcessInspector(p.pid, p.display_name, p.name);
                    }
                }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
                    ImGui::SetTooltip("%s\nExecutable: %s\nPID: %u", p.display_name.c_str(), p.name.c_str(), p.pid);
                }

                if (ImGui::BeginPopupContextItem("ProcCtx")) {
                    selected_pid_ = p.pid;
                    has_selection_ = true;
                    if (ImGui::MenuItem("Properties & Signature...")) OpenProcessInspector(p.pid, p.display_name, p.name);
                    ImGui::Separator();
                    if (ImGui::MenuItem("Open File Location")) SetStatusBanner(OpenTargetFileLocation(p.pid));
                    if (ImGui::MenuItem("Copy Full Path")) {
                        std::string path;
                        if (QueryTargetImagePath(p.pid, path)) { ImGui::SetClipboardText(path.c_str()); SetStatusBanner({true, "Copied image path."}); }
                        else SetStatusBanner({false, "Unable to query path."});
                    }
                    if (ImGui::MenuItem("Copy Command Line")) {
                        std::string cmd;
                        if (QueryTargetCommandLine(p.pid, cmd)) { ImGui::SetClipboardText(cmd.c_str()); SetStatusBanner({true, "Copied command line."}); }
                        else SetStatusBanner({false, "Unable to read command line."});
                    }
                    if (ImGui::MenuItem("Restart Process")) { SetStatusBanner(RestartTargetProcess(p.pid)); snapshot_engine_.RequestImmediateRefresh(); }
                    ImGui::Separator();
                    if (ImGui::MenuItem("Enable Efficiency Mode (EcoQoS)")) SetStatusBanner(SetTargetEfficiencyMode(p.pid, true));
                    if (ImGui::MenuItem("Disable Efficiency Mode")) SetStatusBanner(SetTargetEfficiencyMode(p.pid, false));
                    if (ImGui::MenuItem("Suspend")) SetStatusBanner(SuspendTargetProcess(p.pid));
                    if (ImGui::MenuItem("Resume")) SetStatusBanner(ResumeTargetProcess(p.pid));
                    if (ImGui::BeginMenu("Set Priority")) {
                        uint32_t cur = 0;
                        const bool hp = QueryTargetPriority(p.pid, cur);
                        for (const auto& opt : kPriorityOptions) {
                            if (ImGui::MenuItem(opt.label, nullptr, hp && cur == opt.value)) SetStatusBanner(SetTargetPriority(p.pid, opt.value));
                        }
                        ImGui::EndMenu();
                    }
                    if (ImGui::MenuItem("Set CPU Affinity...")) OpenAffinityDialog(p.pid, p.name);
                    ImGui::Separator();
                    if (ImGui::MenuItem("End Task", "Del")) { SetStatusBanner(TerminateTargetProcess(p.pid)); snapshot_engine_.RequestImmediateRefresh(); }
                    if (ImGui::MenuItem("End Process Tree", "Shift+Del")) { SetStatusBanner(TerminateTargetProcessTree(BuildNodeRefs(*snap), p.pid)); snapshot_engine_.RequestImmediateRefresh(); }
                    ImGui::EndPopup();
                }

                const float sel_h = kSelH;
                const float line_h = line_h_proc;
                const float indent = static_cast<float>(dr.depth) * 14.0f + 10.0f;
                ImGui::SetCursorPos(ImVec2(cell_start.x + indent, cell_start.y + (sel_h - 16.0f) * 0.5f));
                if (ID3D11ShaderResourceView* icon_srv = icon_cache_.GetProcessIcon(p.pid, p.create_time); icon_srv != nullptr) {
                    ImGui::Image(ToImGuiTex(icon_srv), ImVec2(16.0f, 16.0f));
                    ImGui::SameLine(0.0f, 8.0f);
                }
                ImGui::SetCursorPosY(cell_start.y + (sel_h - line_h) * 0.5f);
                ImGui::TextUnformatted(p.display_name.c_str());
                ImGui::PopID();

                char num[32]{};
                ImGui::TableNextColumn();
                if (prefs_.show_heat_tint) ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, Win10MetricCellBg(theme_mode_, p.cpu_percent / 30.0, false));
                std::snprintf(num, sizeof(num), (p.cpu_percent > 0.05 && p.cpu_percent < 1.0) ? "%.1f%%" : "%.0f%%", p.cpu_percent);
                RightAlignedText(num);

                ImGui::TableNextColumn();
                if (prefs_.show_heat_tint) ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, Win10MetricCellBg(theme_mode_, (static_cast<double>(p.working_set_bytes) / total_phys) * 5.0, false));
                RightAlignedText(FormatBytes(p.working_set_bytes).c_str());

                ImGui::TableNextColumn();
                const double disk_bps = p.io_read_bps + p.io_write_bps;
                if (prefs_.show_heat_tint) ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, Win10MetricCellBg(theme_mode_, disk_bps / (15.0 * 1024.0 * 1024.0), false));
                RightAlignedText(FormatDiskMbPerSec(disk_bps).c_str());

                ImGui::TableNextColumn();
                if (prefs_.show_heat_tint) ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, Win10MetricCellBg(theme_mode_, p.net_bps / (2.0 * 1024.0 * 1024.0), false));
                RightAlignedText(FormatNetworkMbps(p.net_bps).c_str());

                ImGui::TableNextColumn();
                if (prefs_.show_heat_tint) ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, Win10MetricCellBg(theme_mode_, p.gpu_percent / 35.0, false));
                std::snprintf(num, sizeof(num), (p.gpu_percent > 0.05 && p.gpu_percent < 1.0) ? "%.1f%%" : "%.0f%%", p.gpu_percent);
                RightAlignedText(num);

                ImGui::TableNextColumn();
                std::snprintf(num, sizeof(num), "%u", p.pid);
                RightAlignedText(num);

                if (prefs_.detailed_process_columns) {
                    ImGui::TableNextColumn(); RightAlignedText(p.gpu_vram_bytes > 0 ? FormatBytes(p.gpu_vram_bytes).c_str() : "0 B");
                    ImGui::TableNextColumn(); RightAlignedText(FormatBytes(p.private_bytes).c_str());
                    ImGui::TableNextColumn(); std::snprintf(num, sizeof(num), "%u", p.thread_count); RightAlignedText(num);
                    ImGui::TableNextColumn(); std::snprintf(num, sizeof(num), "%u", p.handle_count); RightAlignedText(num);
                }
            }
        }
        ImGui::EndTable();
    }
    ImGui::PopStyleVar();

    if (active_sel != nullptr) {
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 6.0f);
        constexpr float gap = 6.0f;
        const float btns_w = 74.0f + 74.0f + 74.0f + 74.0f + 86.0f + 80.0f + gap * 5.0f;
        const float btns_x = std::max(120.0f, ImGui::GetWindowContentRegionMax().x - btns_w);
        const ImVec2 fscr = ImGui::GetCursorScreenPos();
        const float f_row_y = ImGui::GetCursorPosY();

        ImGui::PushClipRect(ImVec2(fscr.x, fscr.y), ImVec2(ImGui::GetWindowPos().x + btns_x - 10.0f, fscr.y + 30.0f), true);
        ImGui::AlignTextToFramePadding();
        ImGui::Text("%s", active_sel->display_name.c_str());
        ImGui::SameLine(0.0f, 6.0f);
        ImGui::TextDisabled("(%s, PID %u)", active_sel->name.c_str(), active_sel->pid);
        ImGui::PopClipRect();

        ImGui::SetCursorPos(ImVec2(btns_x, f_row_y));

        if (ImGui::Button("EcoQoS", ImVec2(74.0f, 26.0f))) SetStatusBanner(SetTargetEfficiencyMode(active_sel->pid, true));
        ImGui::SameLine(0.0f, gap);
        if (ImGui::Button("Suspend", ImVec2(74.0f, 26.0f))) SetStatusBanner(SuspendTargetProcess(active_sel->pid));
        ImGui::SameLine(0.0f, gap);
        if (ImGui::Button("Resume", ImVec2(74.0f, 26.0f))) SetStatusBanner(ResumeTargetProcess(active_sel->pid));
        ImGui::SameLine(0.0f, gap);
        if (ImGui::Button("Affinity", ImVec2(74.0f, 26.0f))) OpenAffinityDialog(active_sel->pid, active_sel->name);
        ImGui::SameLine(0.0f, gap);

        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.76f, 0.20f, 0.22f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.86f, 0.26f, 0.28f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
        if (ImGui::Button("End Task", ImVec2(86.0f, 26.0f))) {
            SetStatusBanner(TerminateTargetProcess(active_sel->pid));
            snapshot_engine_.RequestImmediateRefresh();
        }
        ImGui::SameLine(0.0f, gap);
        if (ImGui::Button("End Tree", ImVec2(80.0f, 26.0f))) {
            SetStatusBanner(TerminateTargetProcessTree(BuildNodeRefs(*snap), active_sel->pid));
            snapshot_engine_.RequestImmediateRefresh();
        }
        ImGui::PopStyleColor(3);
    }
}

void Application::DrawPerformanceTab(const SystemSnapshot* snap) {
    if (snap == nullptr) {
        ImGui::TextDisabled("Waiting for first performance snapshot...");
        return;
    }

    const bool light = (theme_mode_ == ThemeMode::Light);
    const ImVec4 cpu_col = AccentImVec4(theme_mode_);
    const ImVec4 ram_col = light ? ImVec4(0.36f, 0.24f, 0.72f, 1.0f) : ImVec4(0.62f, 0.50f, 0.98f, 1.0f);
    const ImVec4 gpu_col = light ? ImVec4(0.05f, 0.52f, 0.36f, 1.0f) : ImVec4(0.24f, 0.84f, 0.62f, 1.0f);
    const ImVec4 net_col = light ? ImVec4(0.78f, 0.44f, 0.04f, 1.0f) : ImVec4(0.96f, 0.68f, 0.24f, 1.0f);
    const ImVec4 dsk_col = light ? ImVec4(0.04f, 0.46f, 0.68f, 1.0f) : ImVec4(0.34f, 0.78f, 0.96f, 1.0f);

    if (perf_focus_ != PerfFocus::All) {
        if (ImGui::Button("<- Show All Resources", ImVec2(168.0f, 26.0f))) {
            perf_focus_ = PerfFocus::All;
        }
        ImGui::Spacing();
    }

    constexpr ImGuiChildFlags card_flags =
        ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding;

    const bool show_all = (perf_focus_ == PerfFocus::All);
    const float tall_h = show_all ? 82.0f : 180.0f;

    if (show_all || perf_focus_ == PerfFocus::Cpu) {
        ImGui::BeginChild("##PerfCpuCard", ImVec2(0.0f, 0.0f), card_flags);
        {
            if (font_bold_ != nullptr) ImGui::PushFont(font_bold_);
            ImGui::TextColored(cpu_col, "CPU");
            if (font_bold_ != nullptr) ImGui::PopFont();
            ImGui::SameLine(0.0f, 10.0f);
            std::string meta = std::to_string(snap->core_cpu_percent.size()) + " Logical Processors";
            if (snap->cpu_current_mhz > 0) meta += "   |   " + std::to_string(snap->cpu_current_mhz) + " MHz";
            ImGui::TextDisabled("%s", meta.c_str());

            if (snap->cpu_temp_c >= 0) {
                char tbuf[32]{};
                std::snprintf(tbuf, sizeof(tbuf), "%d C", snap->cpu_temp_c);
                ImGui::SameLine(0.0f, 10.0f);
                DrawStatusPill(tbuf,
                    snap->cpu_temp_c >= 80 ? ImVec4(0.86f, 0.22f, 0.20f, light ? 0.18f : 0.30f) : ImVec4(cpu_col.x, cpu_col.y, cpu_col.z, light ? 0.14f : 0.22f),
                    snap->cpu_temp_c >= 80 ? ImVec4(0.84f, 0.20f, 0.18f, 1.0f) : cpu_col);
            }

            char hero[32]{};
            std::snprintf(hero, sizeof(hero), "%.1f%%", smooth_cpu_);
            ImGui::SameLine();
            ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - ImGui::CalcTextSize(hero).x);
            ImGui::TextColored(cpu_col, "%s", hero);

            DrawSmoothAreaChart("##CpuArea", snap->cpu_history, 100.0f, cpu_col, light, tall_h, "%", snapshot_engine_.IntervalMs());

            if (!smooth_cores_.empty()) {
                ImGui::Spacing();
                const int cols = std::min<int>(4, static_cast<int>(smooth_cores_.size()));
                ImGui::PushStyleColor(ImGuiCol_PlotHistogram, ImVec4(cpu_col.x, cpu_col.y, cpu_col.z, 0.78f));
                if (ImGui::BeginTable("##CoreGrid", cols, ImGuiTableFlags_SizingStretchSame)) {
                    for (size_t i = 0; i < smooth_cores_.size(); ++i) {
                        ImGui::TableNextColumn();
                        char lbl[32]{};
                        std::snprintf(lbl, sizeof(lbl), "Core %zu  %.0f%%", i, smooth_cores_[i]);
                        ImGui::ProgressBar(std::clamp(smooth_cores_[i] / 100.0f, 0.0f, 1.0f), ImVec2(-1.0f, 15.0f), lbl);
                    }
                    ImGui::EndTable();
                }
                ImGui::PopStyleColor();
            }
        }
        ImGui::EndChild();
        if (show_all) ImGui::Spacing();
    }

    const float half_w = show_all ? ((ImGui::GetContentRegionAvail().x - 10.0f) * 0.5f) : 0.0f;

    if (show_all || perf_focus_ == PerfFocus::Memory) {
        ImGui::BeginChild("##PerfRamCard", ImVec2(half_w, 0.0f), card_flags);
        {
            if (font_bold_ != nullptr) ImGui::PushFont(font_bold_);
            ImGui::TextColored(ram_col, "Memory");
            if (font_bold_ != nullptr) ImGui::PopFont();
            ImGui::SameLine(0.0f, 10.0f);
            ImGui::TextDisabled("%s / %s", FormatBytes(snap->memory.used_phys_bytes).c_str(), FormatBytes(snap->memory.total_phys_bytes).c_str());

            char hero[32]{};
            std::snprintf(hero, sizeof(hero), "%.1f%%", smooth_ram_);
            ImGui::SameLine();
            ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - ImGui::CalcTextSize(hero).x);
            ImGui::TextColored(ram_col, "%s", hero);

            DrawSmoothAreaChart("##RamArea", snap->ram_history, 100.0f, ram_col, light, show_all ? 68.0f : 180.0f, "%", snapshot_engine_.IntervalMs());
            ImGui::TextDisabled("Committed: %s / %s   |   Available: %s",
                                FormatBytes(snap->memory.used_commit_bytes).c_str(),
                                FormatBytes(snap->memory.total_commit_bytes).c_str(),
                                FormatBytes(snap->memory.avail_phys_bytes).c_str());
        }
        ImGui::EndChild();
        if (show_all) ImGui::SameLine(0.0f, 10.0f);
    }

    if (show_all || perf_focus_ == PerfFocus::Gpu) {
        ImGui::BeginChild("##PerfGpuCard", ImVec2(0.0f, 0.0f), card_flags);
        {
            if (font_bold_ != nullptr) ImGui::PushFont(font_bold_);
            ImGui::TextColored(gpu_col, "Graphics");
            if (font_bold_ != nullptr) ImGui::PopFont();
            if (snap->gpu.available) {
                ImGui::SameLine(0.0f, 10.0f);
                ImGui::TextDisabled("%s", snap->gpu.adapter_name.c_str());

                char hero[32]{};
                std::snprintf(hero, sizeof(hero), "%.1f%%", smooth_gpu_);
                ImGui::SameLine();
                ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - ImGui::CalcTextSize(hero).x);
                ImGui::TextColored(gpu_col, "%s", hero);

                DrawSmoothAreaChart("##GpuArea", snap->gpu_history, 100.0f, gpu_col, light, show_all ? 68.0f : 180.0f, "%", snapshot_engine_.IntervalMs());

                std::string sub = "VRAM: " + FormatBytes(snap->gpu.vram_used_bytes) + " / " + FormatBytes(snap->gpu.vram_dedicated_bytes);
                if (snap->gpu.has_sensors) {
                    const std::string sl = FormatGpuSensorLine(snap->gpu);
                    if (!sl.empty()) sub += "   |   " + sl;
                }
                ImGui::TextDisabled("%s", sub.c_str());
            } else {
                ImGui::TextDisabled("No hardware DXGI GPU adapter detected.");
            }
        }
        ImGui::EndChild();
        if (show_all) ImGui::Spacing();
    }

    if (show_all || perf_focus_ == PerfFocus::Network) {
        ImGui::BeginChild("##PerfNetCard", ImVec2(half_w, 0.0f), card_flags);
        {
            if (font_bold_ != nullptr) ImGui::PushFont(font_bold_);
            ImGui::TextColored(net_col, "Network");
            if (font_bold_ != nullptr) ImGui::PopFont();
            ImGui::SameLine(0.0f, 10.0f);
            ImGui::TextDisabled("%u active adapter%s", snap->network.active_adapters, snap->network.active_adapters == 1 ? "" : "s");

            const std::string hero = "Down " + FormatNetworkMbps(snap->network.recv_bps) + "  /  Up " + FormatNetworkMbps(snap->network.sent_bps);
            ImGui::SameLine();
            ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - ImGui::CalcTextSize(hero.c_str()).x);
            ImGui::TextColored(net_col, "%s", hero.c_str());

            float peak = 10.0f;
            for (float v : snap->net_history_mbps) if (v > peak) peak = v;
            DrawSmoothAreaChart("##NetArea", snap->net_history_mbps, peak * 1.15f, net_col, light, show_all ? 62.0f : 180.0f, " Mbps", snapshot_engine_.IntervalMs());
        }
        ImGui::EndChild();
        if (show_all) ImGui::SameLine(0.0f, 10.0f);
    }

    if (show_all || perf_focus_ == PerfFocus::Disk) {
        ImGui::BeginChild("##PerfDiskCard", ImVec2(0.0f, 0.0f), card_flags);
        {
            if (font_bold_ != nullptr) ImGui::PushFont(font_bold_);
            ImGui::TextColored(dsk_col, "Disk I/O");
            if (font_bold_ != nullptr) ImGui::PopFont();
            ImGui::SameLine(0.0f, 10.0f);
            ImGui::TextDisabled("Total %s", FormatDiskMbPerSec(snap->total_disk_read_bps + snap->total_disk_write_bps).c_str());

            const std::string hero = "R " + FormatDiskMbPerSec(snap->total_disk_read_bps) + "  /  W " + FormatDiskMbPerSec(snap->total_disk_write_bps);
            ImGui::SameLine();
            ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - ImGui::CalcTextSize(hero.c_str()).x);
            ImGui::TextColored(dsk_col, "%s", hero.c_str());

            float peak = 10.0f;
            for (float v : snap->disk_history_mbps) if (v > peak) peak = v;
            DrawSmoothAreaChart("##DiskArea", snap->disk_history_mbps, peak * 1.15f, dsk_col, light, show_all ? 62.0f : 180.0f, " MB/s", snapshot_engine_.IntervalMs());
        }
        ImGui::EndChild();
    }
}

void Application::DrawConnectionsTab(const SystemSnapshot* snap) {
    const uint64_t now_ms = GetTickCount64();
    if (!connections_loaded_ || (connections_auto_refresh_ && (now_ms - last_conn_refresh_ms_) >= 2000u)) {
        conn_items_ = EnumerateNetworkConnections();
        connections_loaded_ = true;
        last_conn_refresh_ms_ = now_ms;
    }

    const bool light = (theme_mode_ == ThemeMode::Light);
    const ImVec4 accent = AccentImVec4(theme_mode_);
    const ImVec4 ok_bg = light ? ImVec4(0.06f, 0.52f, 0.26f, 0.14f) : ImVec4(0.14f, 0.52f, 0.30f, 0.30f);
    const ImVec4 ok_fg = light ? ImVec4(0.04f, 0.44f, 0.20f, 1.00f) : ImVec4(0.36f, 0.88f, 0.56f, 1.00f);
    const ImVec4 cy_bg(accent.x, accent.y, accent.z, light ? 0.13f : 0.22f);
    const ImVec4 muted_bg = light ? ImVec4(0.45f, 0.48f, 0.54f, 0.14f) : ImVec4(0.30f, 0.34f, 0.40f, 0.28f);
    const ImVec4 muted_fg = light ? ImVec4(0.32f, 0.35f, 0.40f, 1.00f) : ImVec4(0.66f, 0.70f, 0.76f, 1.00f);

    uint32_t tcp_cnt = 0, udp_cnt = 0, estab_cnt = 0, listen_cnt = 0;
    for (const auto& c : conn_items_) {
        if (c.proto == NetProto::Tcp4 || c.proto == NetProto::Tcp6) ++tcp_cnt;
        else ++udp_cnt;
        if (c.is_established) ++estab_cnt;
        if (c.is_listening) ++listen_cnt;
    }

    auto draw_pill = [&](const char* label, ConnFilterMode mode) {
        const bool active = (conn_filter_mode_ == mode);
        if (active) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(accent.x, accent.y, accent.z, light ? 0.22f : 0.34f));
        if (ImGui::Button(label)) conn_filter_mode_ = mode;
        if (active) ImGui::PopStyleColor();
        ImGui::SameLine(0.0f, 4.0f);
    };

    char l_all[32]{}, l_tcp[32]{}, l_udp[32]{}, l_est[36]{}, l_lis[36]{};
    std::snprintf(l_all, sizeof(l_all), "All (%zu)", conn_items_.size());
    std::snprintf(l_tcp, sizeof(l_tcp), "TCP (%u)", tcp_cnt);
    std::snprintf(l_udp, sizeof(l_udp), "UDP (%u)", udp_cnt);
    std::snprintf(l_est, sizeof(l_est), "Established (%u)", estab_cnt);
    std::snprintf(l_lis, sizeof(l_lis), "Listening (%u)", listen_cnt);

    draw_pill(l_all, ConnFilterMode::All);
    draw_pill(l_tcp, ConnFilterMode::Tcp);
    draw_pill(l_udp, ConnFilterMode::Udp);
    draw_pill(l_est, ConnFilterMode::Established);
    draw_pill(l_lis, ConnFilterMode::Listening);

    const float right_w = 182.0f;
    ImGui::SameLine();
    ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX() + 8.0f, ImGui::GetWindowContentRegionMax().x - right_w));
    if (connections_auto_refresh_) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(accent.x, accent.y, accent.z, light ? 0.20f : 0.32f));
    if (ImGui::Button(connections_auto_refresh_ ? "Auto: On" : "Auto: Off", ImVec2(80.0f, 26.0f))) {
        connections_auto_refresh_ = !connections_auto_refresh_;
    }
    if (connections_auto_refresh_) ImGui::PopStyleColor();
    ImGui::SameLine(0.0f, 6.0f);
    if (ImGui::Button("Refresh", ImVec2(96.0f, 26.0f))) {
        conn_items_ = EnumerateNetworkConnections();
        last_conn_refresh_ms_ = GetTickCount64();
    }

    ImGui::Spacing();

    // Rebuild reusable PID -> process index map only when snapshot changes
    if (snap != nullptr && conn_pid_map_seq_ != snap->sequence) {
        conn_pid_map_.clear();
        conn_pid_map_.reserve(snap->processes.size());
        for (size_t i = 0; i < snap->processes.size(); ++i) {
            conn_pid_map_.emplace(snap->processes[i].pid, i);
        }
        conn_pid_map_seq_ = snap->sequence;
    }

    auto find_proc = [&](uint32_t pid) -> const ProcessEntry* {
        if (snap == nullptr) return nullptr;
        auto it = conn_pid_map_.find(pid);
        if (it == conn_pid_map_.end() || it->second >= snap->processes.size()) return nullptr;
        return &snap->processes[it->second];
    };

    const std::string_view filter(filter_buf_);
    filtered_conn_indices_.clear();
    filtered_conn_indices_.reserve(conn_items_.size());
    for (size_t i = 0; i < conn_items_.size(); ++i) {
        const auto& c = conn_items_[i];
        const bool is_tcp = (c.proto == NetProto::Tcp4 || c.proto == NetProto::Tcp6);
        if (conn_filter_mode_ == ConnFilterMode::Tcp && !is_tcp) continue;
        if (conn_filter_mode_ == ConnFilterMode::Udp && is_tcp) continue;
        if (conn_filter_mode_ == ConnFilterMode::Established && !c.is_established) continue;
        if (conn_filter_mode_ == ConnFilterMode::Listening && !c.is_listening) continue;

        if (!filter.empty()) {
            const ProcessEntry* pe = find_proc(c.pid);
            char num_s[32]{};
            std::snprintf(num_s, sizeof(num_s), "%u %u %u", c.pid, c.local_port, c.remote_port);
            const bool match =
                ContainsIgnoreCaseAscii(c.local_addr, filter) ||
                ContainsIgnoreCaseAscii(c.remote_addr, filter) ||
                ContainsIgnoreCaseAscii(c.state, filter) ||
                ContainsIgnoreCaseAscii(num_s, filter) ||
                (pe != nullptr && (ContainsIgnoreCaseAscii(pe->display_name, filter) || ContainsIgnoreCaseAscii(pe->name, filter)));
            if (!match) continue;
        }
        filtered_conn_indices_.push_back(i);
    }

    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(8.0f, 4.0f));
    constexpr ImGuiTableFlags tbl_flags =
        ImGuiTableFlags_Resizable |
        ImGuiTableFlags_RowBg |
        ImGuiTableFlags_BordersOuter |
        ImGuiTableFlags_BordersInnerV |
        ImGuiTableFlags_ScrollY |
        ImGuiTableFlags_SizingFixedFit;

    if (ImGui::BeginTable("##ConnTable", 6, tbl_flags, ImVec2(0.0f, std::max(120.0f, ImGui::GetContentRegionAvail().y - 4.0f)))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Process", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("PID", ImGuiTableColumnFlags_WidthFixed, 62.0f);
        ImGui::TableSetupColumn("Proto", ImGuiTableColumnFlags_WidthFixed, 64.0f);
        ImGui::TableSetupColumn("Local Endpoint", ImGuiTableColumnFlags_WidthFixed, 196.0f);
        ImGui::TableSetupColumn("Remote Endpoint", ImGuiTableColumnFlags_WidthFixed, 196.0f);
        ImGui::TableSetupColumn("State", ImGuiTableColumnFlags_WidthFixed, 108.0f);

        ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
        ImGui::TableNextColumn(); DrawAlignedTableHeader("##ch_proc", "Process", 0);
        ImGui::TableNextColumn(); DrawAlignedTableHeader("##ch_pid", "PID", 2);
        ImGui::TableNextColumn(); DrawAlignedTableHeader("##ch_proto", "Proto", 1);
        ImGui::TableNextColumn(); DrawAlignedTableHeader("##ch_loc", "Local Endpoint", 0);
        ImGui::TableNextColumn(); DrawAlignedTableHeader("##ch_rem", "Remote Endpoint", 0);
        ImGui::TableNextColumn(); DrawAlignedTableHeader("##ch_st", "State", 1);

        const float line_h = ImGui::GetTextLineHeight();
        const float kSelH = std::max(20.0f, std::ceil(line_h + 2.0f));
        const float kRowH = kSelH + 8.0f;
        const float text_off_y = (kSelH - line_h) * 0.5f;

        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(filtered_conn_indices_.size()));
        while (clipper.Step()) {
            for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
                const auto& c = conn_items_[filtered_conn_indices_[static_cast<size_t>(row)]];
                const ProcessEntry* pe = find_proc(c.pid);
                const std::string proc_label = pe != nullptr ? pe->display_name : (c.pid == 4 ? "System" : ("PID " + std::to_string(c.pid)));

                char loc_buf[96]{}, rem_buf[96]{}, pid_buf[24]{};
                if (c.proto == NetProto::Tcp6 || c.proto == NetProto::Udp6) {
                    std::snprintf(loc_buf, sizeof(loc_buf), "[%s]:%u", c.local_addr.c_str(), c.local_port);
                    if (c.remote_port > 0) std::snprintf(rem_buf, sizeof(rem_buf), "[%s]:%u", c.remote_addr.c_str(), c.remote_port);
                    else std::snprintf(rem_buf, sizeof(rem_buf), "*");
                } else {
                    std::snprintf(loc_buf, sizeof(loc_buf), "%s:%u", c.local_addr.c_str(), c.local_port);
                    if (c.remote_port > 0) std::snprintf(rem_buf, sizeof(rem_buf), "%s:%u", c.remote_addr.c_str(), c.remote_port);
                    else std::snprintf(rem_buf, sizeof(rem_buf), "*");
                }
                std::snprintf(pid_buf, sizeof(pid_buf), "%u", c.pid);

                ImGui::TableNextRow(ImGuiTableRowFlags_None, kRowH);
                ImGui::TableNextColumn();
                ImGui::PushID(row);
                const ImVec2 cs = ImGui::GetCursorPos();
                if (ImGui::Selectable("##crow", false, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap | ImGuiSelectableFlags_AllowDoubleClick, ImVec2(0.0f, kSelH))) {
                    if (ImGui::IsMouseDoubleClicked(0) && c.pid != 0) {
                        OpenProcessInspector(c.pid, proc_label, pe != nullptr ? pe->name : proc_label);
                    }
                }
                if (ImGui::BeginPopupContextItem("ConnCtx")) {
                    if (c.pid != 0 && ImGui::MenuItem("Properties & Signature...")) {
                        OpenProcessInspector(c.pid, proc_label, pe != nullptr ? pe->name : proc_label);
                    }
                    if (ImGui::MenuItem("Copy Local Endpoint")) ImGui::SetClipboardText(loc_buf);
                    if (ImGui::MenuItem("Copy Remote Endpoint")) ImGui::SetClipboardText(rem_buf);
                    if (c.pid > 4) {
                        ImGui::Separator();
                        if (ImGui::MenuItem("End Owning Process")) {
                            SetStatusBanner(TerminateTargetProcess(c.pid));
                            snapshot_engine_.RequestImmediateRefresh();
                            conn_items_ = EnumerateNetworkConnections();
                        }
                    }
                    ImGui::EndPopup();
                }

                ImGui::SetCursorPos(ImVec2(cs.x + 2.0f, cs.y + (kSelH - 16.0f) * 0.5f));
                if (pe != nullptr) {
                    if (ID3D11ShaderResourceView* srv = icon_cache_.GetProcessIcon(pe->pid, pe->create_time); srv != nullptr) {
                        ImGui::Image(ToImGuiTex(srv), ImVec2(16.0f, 16.0f));
                        ImGui::SameLine(0.0f, 7.0f);
                    }
                }
                ImGui::SetCursorPosY(cs.y + text_off_y);
                ImGui::TextUnformatted(proc_label.c_str());

                ImGui::TableNextColumn();
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() + text_off_y);
                RightAlignedText(pid_buf);

                ImGui::TableNextColumn();
                {
                    const float avail_w = ImGui::GetContentRegionAvail().x;
                    const float bw = std::min(50.0f, std::max(28.0f, avail_w));
                    const float off_x = std::max(0.0f, (avail_w - bw) * 0.5f);
                    ImGui::SetCursorPos(ImVec2(ImGui::GetCursorPosX() + off_x, ImGui::GetCursorPosY() + (kSelH - 19.0f) * 0.5f));
                    DrawFixedBadge(NetProtoLabel(c.proto), bw, 19.0f, cy_bg, accent);
                }

                ImGui::TableNextColumn();
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() + text_off_y);
                ImGui::TextUnformatted(loc_buf);

                ImGui::TableNextColumn();
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() + text_off_y);
                if (c.remote_port == 0) ImGui::TextDisabled("*");
                else ImGui::TextUnformatted(rem_buf);

                ImGui::TableNextColumn();
                {
                    const float avail_w = ImGui::GetContentRegionAvail().x;
                    const float bw = std::min(90.0f, std::max(36.0f, avail_w));
                    const float off_x = std::max(0.0f, (avail_w - bw) * 0.5f);
                    ImGui::SetCursorPos(ImVec2(ImGui::GetCursorPosX() + off_x, ImGui::GetCursorPosY() + (kSelH - 19.0f) * 0.5f));
                    if (c.is_established) DrawFixedBadge(c.state.c_str(), bw, 19.0f, ok_bg, ok_fg);
                    else if (c.is_listening) DrawFixedBadge(c.state.c_str(), bw, 19.0f, cy_bg, accent);
                    else DrawFixedBadge(c.state.c_str(), bw, 19.0f, muted_bg, muted_fg);
                }
                ImGui::PopID();
            }
        }
        ImGui::EndTable();
    }
    ImGui::PopStyleVar();
}

void Application::DrawHardwareTab(const SystemSnapshot* snap) {
    if (!hardware_loaded_) {
        hardware_profile_ = CollectHardwareProfile();
        hardware_loaded_ = true;
    }

    const bool light = (theme_mode_ == ThemeMode::Light);
    const ImVec4 accent = AccentImVec4(theme_mode_);
    const ImVec4 pill_bg(accent.x, accent.y, accent.z, light ? 0.13f : 0.20f);

    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Live user-mode hardware specification");
    const float btn_w = 96.0f;
    ImGui::SameLine();
    ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - btn_w);
    if (ImGui::Button("Refresh", ImVec2(btn_w, 26.0f))) hardware_profile_ = CollectHardwareProfile();
    ImGui::Spacing();

    constexpr ImGuiChildFlags card_flags =
        ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding;
    constexpr ImGuiWindowFlags no_scroll =
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;

    auto draw_card_header = [&](const char* title, const char* badge_text) {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddRectFilled(
            ImVec2(p.x, p.y + 2.0f),
            ImVec2(p.x + 3.0f, p.y + ImGui::GetTextLineHeight() - 1.0f),
            ImGui::GetColorU32(accent), 2.0f
        );
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 10.0f);
        if (font_bold_ != nullptr) ImGui::PushFont(font_bold_);
        ImGui::TextUnformatted(title);
        if (font_bold_ != nullptr) ImGui::PopFont();
        if (badge_text != nullptr && badge_text[0] != '\0') {
            ImGui::SameLine();
            const float bw = ImGui::CalcTextSize(badge_text).x + 14.0f;
            ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - bw);
            DrawStatusPill(badge_text, pill_bg, accent);
        }
        ImGui::Separator();
    };

    const float half_w = (ImGui::GetContentRegionAvail().x - 10.0f) * 0.5f;
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(6.0f, 3.0f));

    ImGui::BeginChild("##HwCpuCard", ImVec2(half_w, 0.0f), card_flags, no_scroll);
    {
        const auto& cpu = hardware_profile_.cpu;
        char cpu_badge[40]{};
        std::snprintf(cpu_badge, sizeof(cpu_badge), "%uC / %uT", cpu.physical_cores, cpu.logical_threads);
        draw_card_header("Processor", cpu_badge);

        if (ImGui::BeginTable("##CpuKv", 2, ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("Key", ImGuiTableColumnFlags_WidthFixed, 108.0f);
            ImGui::TableSetupColumn("Val", ImGuiTableColumnFlags_WidthStretch);
            const uint32_t cur_mhz = (snap != nullptr && snap->cpu_current_mhz > 0) ? snap->cpu_current_mhz : cpu.current_clock_mhz;
            DrawKeyValueRow("Model", cpu.brand.empty() ? "Unknown" : cpu.brand);
            DrawKeyValueRow("Clock Speed", "Base " + std::to_string(cpu.max_clock_mhz) + " MHz   |   Current " + std::to_string(cur_mhz) + " MHz");

            const int32_t cpu_temp = (snap != nullptr) ? snap->cpu_temp_c : -1;
            if (cpu_temp >= 0) {
                std::string temp_str = std::to_string(cpu_temp) + " C";
                if (snap != nullptr && snap->cpu_tjmax_c > 0) temp_str += "  (TjMax " + std::to_string(snap->cpu_tjmax_c) + " C)";
                if (snap != nullptr && !snap->cpu_temp_source.empty()) temp_str += "  [" + snap->cpu_temp_source + "]";
                DrawKeyValueRow("Temperature", temp_str);
            }
            DrawKeyValueRow("Cache", "L1 " + std::to_string(cpu.l1_cache_kb) + " KB   |   L2 " + std::to_string(cpu.l2_cache_kb) + " KB   |   L3 " + std::to_string(cpu.l3_cache_kb) + " KB");
            DrawKeyValueRow("Features", cpu.instruction_sets.empty() ? "Standard x64" : cpu.instruction_sets);
            ImGui::EndTable();
        }

        if (snap != nullptr && !snap->cpu_core_temps_c.empty()) {
            ImGui::Spacing();
            const size_t shown = std::min<size_t>(snap->cpu_core_temps_c.size(), 8);
            for (size_t i = 0; i < shown; ++i) {
                char ct[24]{};
                std::snprintf(ct, sizeof(ct), "C%zu: %dC", i, snap->cpu_core_temps_c[i]);
                DrawStatusPill(ct, pill_bg, accent);
                if (i + 1 < shown) ImGui::SameLine(0.0f, 4.0f);
            }
        }
    }
    ImGui::EndChild();

    ImGui::SameLine(0.0f, 10.0f);

    ImGui::BeginChild("##HwGpuCard", ImVec2(0.0f, 0.0f), card_flags, no_scroll);
    {
        const char* vendor_badge = "GPU";
        if (!hardware_profile_.gpus.empty()) {
            const uint32_t vid = hardware_profile_.gpus[0].vendor_id;
            if (vid == 0x1002) vendor_badge = "AMD Radeon";
            else if (vid == 0x10DE) vendor_badge = "NVIDIA";
            else if (vid == 0x8086) vendor_badge = "Intel";
        }
        draw_card_header("Graphics", vendor_badge);

        if (hardware_profile_.gpus.empty()) {
            ImGui::TextDisabled("No hardware GPU adapter enumerated.");
        } else if (ImGui::BeginTable("##GpuKv", 2, ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("Key", ImGuiTableColumnFlags_WidthFixed, 108.0f);
            ImGui::TableSetupColumn("Val", ImGuiTableColumnFlags_WidthStretch);
            const auto& g = hardware_profile_.gpus[0];
            char pci[64]{};
            std::snprintf(pci, sizeof(pci), "VEN_%04X & DEV_%04X (Rev %02X)", g.vendor_id, g.device_id, g.revision);
            DrawKeyValueRow("Adapter", g.name);
            DrawKeyValueRow("Driver", g.driver_version);
            DrawKeyValueRow("VRAM", "Dedicated " + FormatBytes(g.dedicated_vram_bytes) + "   |   Shared " + FormatBytes(g.shared_vram_bytes));
            DrawKeyValueRow("PCI ID", pci);
            if (snap != nullptr && snap->gpu.available && snap->gpu.has_sensors) {
                const std::string sens = FormatGpuSensorLine(snap->gpu);
                if (!sens.empty()) DrawKeyValueRow("Live Sensors", sens);
            }
            ImGui::EndTable();
        }
    }
    ImGui::EndChild();

    ImGui::Spacing();

    const auto& sb = hardware_profile_.smbios;
    ImGui::BeginChild("##HwBoardCard", ImVec2(0.0f, 0.0f), card_flags, no_scroll);
    {
        draw_card_header("Motherboard & BIOS", sb.bios_version.empty() ? nullptr : sb.bios_version.c_str());
        if (ImGui::BeginTable("##BoardKv", 2, ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("Key", ImGuiTableColumnFlags_WidthFixed, 108.0f);
            ImGui::TableSetupColumn("Val", ImGuiTableColumnFlags_WidthStretch);
            std::string board = sb.board_manufacturer;
            if (!sb.board_product.empty()) board += (board.empty() ? "" : " ") + sb.board_product;
            if (!sb.board_version.empty()) board += " (" + sb.board_version + ")";
            DrawKeyValueRow("Motherboard", board);
            DrawKeyValueRow("BIOS", (sb.bios_vendor.empty() ? "Unknown" : sb.bios_vendor) +
                            "   |   Version " + (sb.bios_version.empty() ? "Unknown" : sb.bios_version) +
                            "   |   Date " + (sb.bios_release_date.empty() ? "Unknown" : sb.bios_release_date));
            ImGui::EndTable();
        }
    }
    ImGui::EndChild();

    ImGui::Spacing();

    ImGui::BeginChild("##HwRamCard", ImVec2(half_w, 0.0f), card_flags, no_scroll);
    {
        char slot_badge[32]{};
        std::snprintf(slot_badge, sizeof(slot_badge), "%u / %u Slots", sb.populated_memory_slots, sb.total_memory_slots);
        draw_card_header("Memory Modules", slot_badge);

        if (sb.memory_sticks.empty()) {
            ImGui::TextDisabled("No SMBIOS memory device records exposed.");
        } else if (ImGui::BeginTable("##RamSticks", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("Slot", ImGuiTableColumnFlags_WidthFixed, 72.0f);
            ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, 52.0f);
            ImGui::TableSetupColumn("Size", ImGuiTableColumnFlags_WidthFixed, 70.0f);
            ImGui::TableSetupColumn("Speed / Module", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableHeadersRow();
            for (const auto& st : sb.memory_sticks) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn(); ImGui::TextUnformatted(st.locator.empty() ? "DIMM" : st.locator.c_str());
                ImGui::TableNextColumn(); ImGui::TextColored(accent, "%s", st.memory_type.c_str());
                ImGui::TableNextColumn();
                char sz_buf[32]{};
                std::snprintf(sz_buf, sizeof(sz_buf), "%llu MB", static_cast<unsigned long long>(st.size_mb));
                RightAlignedText(sz_buf);
                ImGui::TableNextColumn();
                ImGui::Text("%u MT/s  %s %s", st.speed_mts, st.manufacturer.c_str(), st.part_number.c_str());
            }
            ImGui::EndTable();
        }
    }
    ImGui::EndChild();

    ImGui::SameLine(0.0f, 10.0f);

    ImGui::BeginChild("##HwDiskCard", ImVec2(0.0f, 0.0f), card_flags, no_scroll);
    {
        char drv_badge[32]{};
        std::snprintf(drv_badge, sizeof(drv_badge), "%zu Drive%s", hardware_profile_.drives.size(), hardware_profile_.drives.size() == 1 ? "" : "s");
        draw_card_header("Storage Drives", drv_badge);

        if (hardware_profile_.drives.empty()) {
            ImGui::TextDisabled("No physical drives enumerated.");
        } else if (ImGui::BeginTable("##DrivesTable", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("Model", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("Bus", ImGuiTableColumnFlags_WidthFixed, 50.0f);
            ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, 44.0f);
            ImGui::TableSetupColumn("Capacity", ImGuiTableColumnFlags_WidthFixed, 82.0f);
            ImGui::TableHeadersRow();
            for (const auto& d : hardware_profile_.drives) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn(); ImGui::Text("#%u  %s", d.index, d.model.c_str());
                ImGui::TableNextColumn(); ImGui::TextColored(accent, "%s", d.bus_type.c_str());
                ImGui::TableNextColumn(); ImGui::TextUnformatted(d.media_type.c_str());
                ImGui::TableNextColumn(); RightAlignedText(FormatBytes(d.capacity_bytes).c_str());
            }
            ImGui::EndTable();
        }
    }
    ImGui::EndChild();

    ImGui::PopStyleVar();
}

void Application::StartServiceActionAsync(int op, std::wstring service_name) {
    if (service_busy_.exchange(true)) return;
    if (service_worker_.joinable()) service_worker_.join();

    service_ok_ = true;
    service_message_ = (op == 0) ? "Starting service..." : (op == 1 ? "Stopping service..." : "Restarting service...");

    service_worker_ = std::thread([this, op, name = std::move(service_name)]() {
        ActionResult res{};
        if (op == 0) res = StartTargetService(name);
        else if (op == 1) res = StopTargetService(name);
        else res = RestartTargetService(name);
        auto refreshed = EnumerateServices();
        {
            std::lock_guard<std::mutex> lock(service_async_mutex_);
            service_async_result_ = std::move(res);
            service_async_items_ = std::move(refreshed);
            service_async_ready_ = true;
        }
        service_busy_.store(false);
        if (wake_event_ != nullptr) SetEvent(static_cast<HANDLE>(wake_event_));
    });
}

void Application::PollCompletedServiceAction() {
    std::lock_guard<std::mutex> lock(service_async_mutex_);
    if (!service_async_ready_) return;
    service_ok_ = service_async_result_.ok;
    service_message_ = std::move(service_async_result_.message);
    service_items_ = std::move(service_async_items_);
    service_async_ready_ = false;
}

void Application::DrawServicesTab() {
    PollCompletedServiceAction();
    if (!services_loaded_) {
        service_items_ = EnumerateServices();
        services_loaded_ = true;
    }

    const bool light = (theme_mode_ == ThemeMode::Light);
    const ImVec4 accent = AccentImVec4(theme_mode_);

    uint32_t running_cnt = 0, stopped_cnt = 0;
    for (const auto& s : service_items_) {
        if (s.state == SERVICE_RUNNING) ++running_cnt;
        else ++stopped_cnt;
    }

    auto draw_svc_pill = [&](const char* label, ServiceFilterMode mode) {
        const bool active = (service_filter_mode_ == mode);
        if (active) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(accent.x, accent.y, accent.z, light ? 0.22f : 0.34f));
        if (ImGui::Button(label)) service_filter_mode_ = mode;
        if (active) ImGui::PopStyleColor();
        ImGui::SameLine(0.0f, 4.0f);
    };

    char l_all[32]{}, l_run[32]{}, l_stp[32]{};
    std::snprintf(l_all, sizeof(l_all), "All (%zu)", service_items_.size());
    std::snprintf(l_run, sizeof(l_run), "Running (%u)", running_cnt);
    std::snprintf(l_stp, sizeof(l_stp), "Stopped (%u)", stopped_cnt);
    draw_svc_pill(l_all, ServiceFilterMode::All);
    draw_svc_pill(l_run, ServiceFilterMode::Running);
    draw_svc_pill(l_stp, ServiceFilterMode::Stopped);

    if (!service_message_.empty()) {
        ImGui::SameLine(0.0f, 10.0f);
        ImGui::TextColored(
            service_ok_
                ? (light ? ImVec4(0.04f, 0.44f, 0.22f, 1.0f) : ImVec4(0.38f, 0.84f, 0.58f, 1.0f))
                : ImVec4(0.84f, 0.20f, 0.18f, 1.0f),
            "%s", service_message_.c_str()
        );
    }

    const float btn_w = 96.0f;
    ImGui::SameLine();
    ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - btn_w);
    if (ImGui::Button("Refresh", ImVec2(btn_w, 26.0f))) service_items_ = EnumerateServices();

    ImGui::Spacing();
    const std::string_view filter(filter_buf_);

    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(9.0f, 4.0f));
    if (ImGui::BeginTable("##ServicesTable", 5, ImGuiTableFlags_Resizable | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY, ImVec2(0.0f, std::max(120.0f, ImGui::GetContentRegionAvail().y - 4.0f)))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Service Name", ImGuiTableColumnFlags_WidthFixed, 196.0f);
        ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthFixed, 94.0f);
        ImGui::TableSetupColumn("PID", ImGuiTableColumnFlags_WidthFixed, 64.0f);
        ImGui::TableSetupColumn("Controls", ImGuiTableColumnFlags_WidthFixed, 158.0f);
        ImGui::TableSetupColumn("Description", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
        ImGui::TableNextColumn(); DrawAlignedTableHeader("##sh_name", "Service Name", 0);
        ImGui::TableNextColumn(); DrawAlignedTableHeader("##sh_stat", "Status", 0);
        ImGui::TableNextColumn(); DrawAlignedTableHeader("##sh_pid", "PID", 2);
        ImGui::TableNextColumn(); DrawAlignedTableHeader("##sh_ctrl", "Controls", 0);
        ImGui::TableNextColumn(); DrawAlignedTableHeader("##sh_desc", "Description", 0);

        filtered_service_indices_.clear();
        filtered_service_indices_.reserve(service_items_.size());
        for (size_t i = 0; i < service_items_.size(); ++i) {
            const ServiceEntry& s = service_items_[i];
            const bool running = (s.state == SERVICE_RUNNING);
            if (service_filter_mode_ == ServiceFilterMode::Running && !running) continue;
            if (service_filter_mode_ == ServiceFilterMode::Stopped && running) continue;
            if (!filter.empty() &&
                !ContainsIgnoreCaseAscii(s.name, filter) &&
                !ContainsIgnoreCaseAscii(s.display_name, filter)) {
                continue;
            }
            filtered_service_indices_.push_back(i);
        }

        ImGuiListClipper svc_clipper;
        svc_clipper.Begin(static_cast<int>(filtered_service_indices_.size()));
        while (svc_clipper.Step()) {
        for (int row = svc_clipper.DisplayStart; row < svc_clipper.DisplayEnd; ++row) {
            const size_t i = filtered_service_indices_[static_cast<size_t>(row)];
            const ServiceEntry& s = service_items_[i];
            const bool running = (s.state == SERVICE_RUNNING);

            ImGui::TableNextRow(ImGuiTableRowFlags_None, 30.0f);

            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            if (font_bold_ != nullptr) ImGui::PushFont(font_bold_);
            ImGui::TextUnformatted(s.name.c_str());
            if (font_bold_ != nullptr) ImGui::PopFont();

            ImGui::TableNextColumn();
            ImGui::Dummy(ImVec2(0.0f, 2.0f));
            if (running) {
                DrawStatusPill("Running",
                    light ? ImVec4(0.06f, 0.52f, 0.26f, 0.14f) : ImVec4(0.14f, 0.52f, 0.30f, 0.30f),
                    light ? ImVec4(0.04f, 0.44f, 0.20f, 1.00f) : ImVec4(0.36f, 0.88f, 0.56f, 1.00f));
            } else if (s.state == SERVICE_PAUSED) {
                DrawStatusPill("Paused",
                    light ? ImVec4(0.78f, 0.50f, 0.04f, 0.16f) : ImVec4(0.62f, 0.42f, 0.10f, 0.30f),
                    light ? ImVec4(0.60f, 0.36f, 0.02f, 1.00f) : ImVec4(0.96f, 0.78f, 0.32f, 1.00f));
            } else {
                DrawStatusPill(ServiceStateLabel(s.state),
                    light ? ImVec4(0.45f, 0.48f, 0.54f, 0.14f) : ImVec4(0.30f, 0.34f, 0.40f, 0.28f),
                    light ? ImVec4(0.32f, 0.35f, 0.40f, 1.00f) : ImVec4(0.66f, 0.70f, 0.76f, 1.00f));
            }

            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            if (s.pid > 0) {
                char pid_buf[24]{};
                std::snprintf(pid_buf, sizeof(pid_buf), "%u", s.pid);
                RightAlignedText(pid_buf);
            } else {
                RightAlignedText("-");
            }

            ImGui::TableNextColumn();
            ImGui::PushID(static_cast<int>(i));
            ImGui::BeginDisabled(service_busy_.load());
            if (running) {
                if (ImGui::Button("Stop", ImVec2(62.0f, 23.0f))) StartServiceActionAsync(1, s.raw_name);
                ImGui::SameLine(0.0f, 5.0f);
                if (ImGui::Button("Restart", ImVec2(72.0f, 23.0f))) StartServiceActionAsync(2, s.raw_name);
            } else {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(accent.x, accent.y, accent.z, light ? 0.18f : 0.28f));
                if (ImGui::Button("Start", ImVec2(62.0f, 23.0f))) StartServiceActionAsync(0, s.raw_name);
                ImGui::PopStyleColor();
            }
            ImGui::EndDisabled();
            ImGui::PopID();

            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("%s", s.display_name.c_str());
        }
        }
        ImGui::EndTable();
    }
    ImGui::PopStyleVar();
}

void Application::DrawStartupTab() {
    if (!startup_loaded_) {
        startup_items_ = EnumerateStartupItems();
        startup_loaded_ = true;
    }

    const bool light = (theme_mode_ == ThemeMode::Light);
    const ImVec4 accent = AccentImVec4(theme_mode_);

    uint32_t enabled_cnt = 0, disabled_cnt = 0;
    for (const auto& item : startup_items_) {
        if (item.enabled) ++enabled_cnt;
        else ++disabled_cnt;
    }

    auto draw_st_pill = [&](const char* label, StartupFilterMode mode) {
        const bool active = (startup_filter_mode_ == mode);
        if (active) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(accent.x, accent.y, accent.z, light ? 0.22f : 0.34f));
        if (ImGui::Button(label)) startup_filter_mode_ = mode;
        if (active) ImGui::PopStyleColor();
        ImGui::SameLine(0.0f, 4.0f);
    };

    char l_all[32]{}, l_en[32]{}, l_dis[32]{};
    std::snprintf(l_all, sizeof(l_all), "All (%zu)", startup_items_.size());
    std::snprintf(l_en, sizeof(l_en), "Enabled (%u)", enabled_cnt);
    std::snprintf(l_dis, sizeof(l_dis), "Disabled (%u)", disabled_cnt);
    draw_st_pill(l_all, StartupFilterMode::All);
    draw_st_pill(l_en, StartupFilterMode::Enabled);
    draw_st_pill(l_dis, StartupFilterMode::Disabled);

    if (!startup_message_.empty()) {
        ImGui::SameLine(0.0f, 10.0f);
        ImGui::TextColored(
            startup_ok_
                ? (light ? ImVec4(0.04f, 0.44f, 0.22f, 1.0f) : ImVec4(0.38f, 0.84f, 0.58f, 1.0f))
                : ImVec4(0.84f, 0.20f, 0.18f, 1.0f),
            "%s", startup_message_.c_str()
        );
    }

    const float btn_w = 96.0f;
    ImGui::SameLine();
    ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - btn_w);
    if (ImGui::Button("Refresh", ImVec2(btn_w, 26.0f))) startup_items_ = EnumerateStartupItems();

    ImGui::Spacing();
    const std::string_view filter(filter_buf_);

    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(9.0f, 4.0f));
    if (ImGui::BeginTable("##StartupTable", 5, ImGuiTableFlags_Resizable | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY, ImVec2(0.0f, std::max(120.0f, ImGui::GetContentRegionAvail().y - 4.0f)))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Application", ImGuiTableColumnFlags_WidthFixed, 215.0f);
        ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthFixed, 96.0f);
        ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthFixed, 92.0f);
        ImGui::TableSetupColumn("Location", ImGuiTableColumnFlags_WidthFixed, 118.0f);
        ImGui::TableSetupColumn("Command / Path", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableHeadersRow();

        filtered_startup_indices_.clear();
        filtered_startup_indices_.reserve(startup_items_.size());
        for (size_t i = 0; i < startup_items_.size(); ++i) {
            const StartupItem& item = startup_items_[i];
            if (startup_filter_mode_ == StartupFilterMode::Enabled && !item.enabled) continue;
            if (startup_filter_mode_ == StartupFilterMode::Disabled && item.enabled) continue;
            if (!filter.empty() &&
                !ContainsIgnoreCaseAscii(item.name, filter) &&
                !ContainsIgnoreCaseAscii(item.command, filter)) {
                continue;
            }
            filtered_startup_indices_.push_back(i);
        }

        ImGuiListClipper stp_clipper;
        stp_clipper.Begin(static_cast<int>(filtered_startup_indices_.size()));
        while (stp_clipper.Step()) {
        for (int row = stp_clipper.DisplayStart; row < stp_clipper.DisplayEnd; ++row) {
            const size_t i = filtered_startup_indices_[static_cast<size_t>(row)];
            StartupItem& item = startup_items_[i];

            ImGui::TableNextRow(ImGuiTableRowFlags_None, 30.0f);

            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            if (font_bold_ != nullptr) ImGui::PushFont(font_bold_);
            ImGui::TextUnformatted(item.name.c_str());
            if (font_bold_ != nullptr) ImGui::PopFont();

            ImGui::TableNextColumn();
            ImGui::Dummy(ImVec2(0.0f, 2.0f));
            if (item.enabled) {
                DrawStatusPill("Enabled",
                    light ? ImVec4(0.06f, 0.52f, 0.26f, 0.14f) : ImVec4(0.14f, 0.52f, 0.30f, 0.30f),
                    light ? ImVec4(0.04f, 0.44f, 0.20f, 1.00f) : ImVec4(0.36f, 0.88f, 0.56f, 1.00f));
            } else {
                DrawStatusPill("Disabled",
                    light ? ImVec4(0.76f, 0.20f, 0.18f, 0.13f) : ImVec4(0.62f, 0.20f, 0.18f, 0.28f),
                    light ? ImVec4(0.66f, 0.14f, 0.12f, 1.00f) : ImVec4(0.92f, 0.48f, 0.46f, 1.00f));
            }

            ImGui::TableNextColumn();
            ImGui::PushID(static_cast<int>(i));
            if (!item.enabled) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(accent.x, accent.y, accent.z, light ? 0.18f : 0.28f));
            if (ImGui::Button(item.enabled ? "Disable" : "Enable", ImVec2(76.0f, 23.0f))) {
                const bool target = !item.enabled;
                const ActionResult res = SetStartupItemEnabled(item, target);
                startup_ok_ = res.ok; startup_message_ = res.message;
                if (res.ok) item.enabled = target;
            }
            if (!item.enabled) ImGui::PopStyleColor();
            ImGui::PopID();

            ImGui::TableNextColumn();
            ImGui::Dummy(ImVec2(0.0f, 2.0f));
            DrawStatusPill(StartupSourceLabel(item.source),
                ImVec4(accent.x, accent.y, accent.z, light ? 0.11f : 0.18f),
                light ? ImVec4(0.22f, 0.28f, 0.36f, 1.00f) : ImVec4(0.72f, 0.80f, 0.88f, 1.00f));

            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("%s", item.command.c_str());
        }
        }
        ImGui::EndTable();
    }
    ImGui::PopStyleVar();
}

void Application::DrawAffinityModal() {
    if (open_affinity_popup_) {
        ImGui::OpenPopup("Set CPU Affinity");
        open_affinity_popup_ = false;
    }
    if (ImGui::BeginPopupModal("Set CPU Affinity", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Process: %s (PID %u)", affinity_proc_name_.c_str(), affinity_pid_);
        ImGui::TextDisabled("System Mask: %s", FormatAffinityMaskHex(affinity_sys_mask_).c_str());
        ImGui::Separator();

        int shown = 0;
        for (int core = 0; core < 64; ++core) {
            const uint64_t bit = (1ULL << core);
            if ((affinity_sys_mask_ & bit) == 0) continue;
            bool enabled = (affinity_proc_mask_ & bit) != 0;
            char lbl[32]{};
            std::snprintf(lbl, sizeof(lbl), "CPU %d", core);
            if (ImGui::Checkbox(lbl, &enabled)) {
                if (enabled) affinity_proc_mask_ |= bit;
                else affinity_proc_mask_ &= ~bit;
            }
            if ((++shown % 4) != 0) ImGui::SameLine(0.0f, 16.0f);
        }
        ImGui::NewLine();
        ImGui::Separator();

        if (ImGui::Button("All CPUs", ImVec2(90.0f, 26.0f))) affinity_proc_mask_ = affinity_sys_mask_;
        ImGui::SameLine();
        if (ImGui::Button("Apply", ImVec2(90.0f, 26.0f))) {
            SetStatusBanner(SetTargetAffinity(affinity_pid_, affinity_proc_mask_));
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(90.0f, 26.0f))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

void Application::DrawRunTaskModal() {
    if (open_run_task_popup_) {
        ImGui::OpenPopup("Run New Task");
        open_run_task_popup_ = false;
    }
    if (ImGui::BeginPopupModal("Run New Task", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Type the name of a program, folder, or command to open.");
        ImGui::SetNextItemWidth(380.0f);
        const bool submitted = ImGui::InputTextWithHint("##RunCmd", "e.g. cmd, powershell, notepad.exe", run_cmd_buf_, sizeof(run_cmd_buf_), ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::Checkbox("Create this task with administrative privileges", &run_as_admin_);
        ImGui::Separator();
        if (ImGui::Button("Run", ImVec2(96.0f, 26.0f)) || submitted) {
            SetStatusBanner(RunNewTask(run_cmd_buf_, run_as_admin_));
            run_cmd_buf_[0] = '\0';
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(96.0f, 26.0f))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

void Application::OpenProcessInspector(uint32_t pid, const std::string& display_name, const std::string& image_name) {
    inspector_pid_ = pid;
    inspector_display_name_ = display_name;
    inspector_image_name_ = image_name;
    inspector_result_ = ProcessInspection{};
    inspector_result_.pid = pid;
    open_inspector_popup_ = true;

    if (inspector_worker_.joinable()) inspector_worker_.join();
    inspector_loading_.store(true);
    inspector_worker_ = std::thread([this, pid]() {
        ProcessInspection res = InspectProcessDetails(pid);
        {
            std::lock_guard<std::mutex> lock(inspector_mutex_);
            inspector_pending_ = std::move(res);
            inspector_ready_ = true;
        }
        inspector_loading_.store(false);
        if (wake_event_ != nullptr) SetEvent(static_cast<HANDLE>(wake_event_));
    });
}

void Application::PollCompletedInspection() {
    std::lock_guard<std::mutex> lock(inspector_mutex_);
    if (!inspector_ready_) return;
    inspector_result_ = std::move(inspector_pending_);
    inspector_ready_ = false;
}

void Application::DrawProcessInspectorModal() {
    PollCompletedInspection();
    if (open_inspector_popup_) {
        ImGui::OpenPopup("Process Properties");
        open_inspector_popup_ = false;
    }

    ImGui::SetNextWindowSize(ImVec2(640.0f, 520.0f), ImGuiCond_FirstUseEver);
    if (ImGui::BeginPopupModal("Process Properties", nullptr, ImGuiWindowFlags_NoCollapse)) {
        const bool light = (theme_mode_ == ThemeMode::Light);
        const ImVec4 accent = AccentImVec4(theme_mode_);
        const ImVec4 ok_bg = light ? ImVec4(0.06f, 0.52f, 0.26f, 0.14f) : ImVec4(0.14f, 0.52f, 0.30f, 0.30f);
        const ImVec4 ok_fg = light ? ImVec4(0.04f, 0.44f, 0.20f, 1.00f) : ImVec4(0.36f, 0.88f, 0.56f, 1.00f);
        const ImVec4 warn_bg = light ? ImVec4(0.78f, 0.50f, 0.04f, 0.16f) : ImVec4(0.62f, 0.42f, 0.10f, 0.30f);
        const ImVec4 warn_fg = light ? ImVec4(0.60f, 0.36f, 0.02f, 1.00f) : ImVec4(0.96f, 0.78f, 0.32f, 1.00f);
        const ImVec4 err_bg = light ? ImVec4(0.76f, 0.20f, 0.18f, 0.14f) : ImVec4(0.62f, 0.20f, 0.18f, 0.28f);
        const ImVec4 err_fg = light ? ImVec4(0.66f, 0.14f, 0.12f, 1.00f) : ImVec4(0.94f, 0.46f, 0.44f, 1.00f);

        if (font_bold_ != nullptr) ImGui::PushFont(font_bold_);
        ImGui::TextUnformatted(inspector_display_name_.c_str());
        if (font_bold_ != nullptr) ImGui::PopFont();
        ImGui::SameLine(0.0f, 8.0f);
        ImGui::TextDisabled("(%s  •  PID %u)", inspector_image_name_.c_str(), inspector_pid_);
        ImGui::Separator();
        ImGui::Spacing();

        if (inspector_loading_.load()) {
            ImGui::TextDisabled("Verifying Authenticode digital signature, computing SHA-256, and enumerating modules...");
        } else {
            const auto& r = inspector_result_;
            if (ImGui::BeginTable("##InspKv", 2, ImGuiTableFlags_SizingStretchProp)) {
                ImGui::TableSetupColumn("Key", ImGuiTableColumnFlags_WidthFixed, 128.0f);
                ImGui::TableSetupColumn("Val", ImGuiTableColumnFlags_WidthStretch);

                ImGui::TableNextRow();
                ImGui::TableNextColumn(); ImGui::TextDisabled("Digital Signature");
                ImGui::TableNextColumn();
                if (r.sig_trust == SignatureTrust::VerifiedEmbedded || r.sig_trust == SignatureTrust::VerifiedCatalog) {
                    DrawStatusPill(r.sig_status_text.c_str(), ok_bg, ok_fg);
                } else if (r.sig_trust == SignatureTrust::Untrusted) {
                    DrawStatusPill(r.sig_status_text.c_str(), err_bg, err_fg);
                } else {
                    DrawStatusPill(r.sig_status_text.empty() ? "Unknown" : r.sig_status_text.c_str(), warn_bg, warn_fg);
                }

                if (!r.signer_name.empty()) DrawKeyValueRow("Signer", r.signer_name);
                DrawKeyValueRow("Image Path", r.image_path.empty() ? "Access denied / Protected" : r.image_path);
                if (r.file_size_bytes > 0) DrawKeyValueRow("File Size", FormatBytes(r.file_size_bytes));
                if (!r.sha256_hex.empty()) DrawKeyValueRow("SHA-256", r.sha256_hex);
                if (!r.command_line.empty()) DrawKeyValueRow("Command Line", r.command_line);
                ImGui::EndTable();
            }

            ImGui::Spacing();
            if (!r.image_path.empty()) {
                if (ImGui::Button("Open File Location", ImVec2(142.0f, 26.0f))) SetStatusBanner(OpenTargetFileLocation(r.pid));
                ImGui::SameLine(0.0f, 6.0f);
                if (ImGui::Button("Copy Path", ImVec2(88.0f, 26.0f))) ImGui::SetClipboardText(r.image_path.c_str());
                ImGui::SameLine(0.0f, 6.0f);
            }
            if (!r.sha256_hex.empty()) {
                if (ImGui::Button("Copy SHA-256", ImVec2(108.0f, 26.0f))) ImGui::SetClipboardText(r.sha256_hex.c_str());
                ImGui::SameLine(0.0f, 6.0f);
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(accent.x, accent.y, accent.z, light ? 0.18f : 0.28f));
                if (ImGui::Button("Check VirusTotal", ImVec2(126.0f, 26.0f))) {
                    const std::string url = "https://www.virustotal.com/gui/file/" + r.sha256_hex;
                    ShellExecuteA(nullptr, "open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                }
                ImGui::PopStyleColor();
            }

            ImGui::Spacing();
            ImGui::Separator();
            if (font_bold_ != nullptr) ImGui::PushFont(font_bold_);
            ImGui::Text("Loaded Modules (%zu)", r.loaded_modules.size());
            if (font_bold_ != nullptr) ImGui::PopFont();

            const float list_h = std::max(80.0f, ImGui::GetContentRegionAvail().y - 38.0f);
            ImGui::BeginChild("##ModList", ImVec2(0.0f, list_h), ImGuiChildFlags_Borders);
            if (r.loaded_modules.empty()) {
                ImGui::TextDisabled("No modules accessible (protected or elevated process).");
            } else {
                ImGuiListClipper mclip;
                mclip.Begin(static_cast<int>(r.loaded_modules.size()));
                while (mclip.Step()) {
                    for (int i = mclip.DisplayStart; i < mclip.DisplayEnd; ++i) {
                        ImGui::TextUnformatted(r.loaded_modules[static_cast<size_t>(i)].c_str());
                    }
                }
            }
            ImGui::EndChild();
        }

        ImGui::Spacing();
        const float close_w = 96.0f;
        ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - close_w);
        if (ImGui::Button("Close", ImVec2(close_w, 26.0f))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void Application::DrawSettingsTab() {
    const bool light = (theme_mode_ == ThemeMode::Light);
    const ImVec4 accent = AccentImVec4(theme_mode_);
    const ImVec4 pill_bg(accent.x, accent.y, accent.z, light ? 0.13f : 0.20f);

    constexpr ImGuiChildFlags card_flags =
        ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding;

    auto draw_section_hdr = [&](const char* title, const char* badge, const ImVec4* badge_bg = nullptr, const ImVec4* badge_fg = nullptr) {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddRectFilled(
            ImVec2(p.x, p.y + 2.0f),
            ImVec2(p.x + 3.0f, p.y + ImGui::GetTextLineHeight() - 1.0f),
            ImGui::GetColorU32(accent), 2.0f
        );
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 10.0f);
        if (font_bold_ != nullptr) ImGui::PushFont(font_bold_);
        ImGui::TextUnformatted(title);
        if (font_bold_ != nullptr) ImGui::PopFont();
        if (badge != nullptr && badge[0] != '\0') {
            ImGui::SameLine();
            const float bw = ImGui::CalcTextSize(badge).x + 14.0f;
            ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - bw);
            DrawStatusPill(badge, badge_bg ? *badge_bg : pill_bg, badge_fg ? *badge_fg : accent);
        }
        ImGui::Separator();
    };

    // 1. Visual Theme Picker Card
    ImGui::BeginChild("##SetAppearance", ImVec2(0.0f, 0.0f), card_flags);
    {
        draw_section_hdr("Appearance", ThemeModeName(theme_mode_));
        ImGui::Spacing();

        const float total_w = ImGui::GetContentRegionAvail().x;
        const float card_gap = 12.0f;
        const float card_w = (total_w - card_gap * 2.0f) / 3.0f;
        const float card_h = 84.0f;

        auto draw_theme_card = [&](const char* id, const char* title, const char* subtitle, ThemeMode mode,
                                   const ImVec4& prev_bg, const ImVec4& prev_bar, const ImVec4& prev_row) {
            const bool selected = (theme_mode_ == mode);
            const ImVec2 p0 = ImGui::GetCursorScreenPos();
            const ImVec2 p1(p0.x + card_w, p0.y + card_h);
            const bool clicked = ImGui::InvisibleButton(id, ImVec2(card_w, card_h));
            const bool hovered = ImGui::IsItemHovered();

            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec4 bg = selected
                ? ImVec4(accent.x, accent.y, accent.z, light ? 0.10f : 0.15f)
                : (hovered ? ImGui::GetStyleColorVec4(ImGuiCol_FrameBgHovered) : ImGui::GetStyleColorVec4(ImGuiCol_FrameBg));
            const ImU32 bdr = selected ? ImGui::GetColorU32(accent) : ImGui::GetColorU32(ImGuiCol_Border);

            dl->AddRectFilled(p0, p1, ImGui::GetColorU32(bg), 8.0f);
            dl->AddRect(p0, p1, bdr, 8.0f, 0, selected ? 1.8f : 1.0f);

            const ImVec2 s0(p0.x + 12.0f, p0.y + 14.0f);
            const ImVec2 s1(s0.x + 68.0f, s0.y + 56.0f);
            dl->AddRectFilled(s0, s1, ImGui::GetColorU32(prev_bg), 5.0f);
            dl->AddRectFilled(s0, ImVec2(s1.x, s0.y + 14.0f), ImGui::GetColorU32(prev_bar), 5.0f, ImDrawFlags_RoundCornersTop);
            dl->AddRectFilled(ImVec2(s0.x + 6.0f, s0.y + 20.0f), ImVec2(s1.x - 6.0f, s0.y + 30.0f), ImGui::GetColorU32(prev_row), 2.0f);
            dl->AddRectFilled(ImVec2(s0.x + 6.0f, s0.y + 35.0f), ImVec2(s1.x - 16.0f, s0.y + 45.0f), ImGui::GetColorU32(prev_row), 2.0f);
            dl->AddRect(s0, s1, ImGui::GetColorU32(ImGuiCol_Border), 5.0f, 0, 1.0f);

            const float tx = s1.x + 14.0f;
            dl->PushClipRect(ImVec2(tx, p0.y + 6.0f), ImVec2(p1.x - 10.0f, p1.y - 6.0f), true);
            if (font_bold_ != nullptr) ImGui::PushFont(font_bold_);
            dl->AddText(ImVec2(tx, p0.y + 22.0f), ImGui::GetColorU32(ImGuiCol_Text), title);
            if (font_bold_ != nullptr) ImGui::PopFont();
            dl->AddText(ImVec2(tx, p0.y + 44.0f), ImGui::GetColorU32(ImGuiCol_TextDisabled), subtitle);
            dl->PopClipRect();

            if (selected) dl->AddCircleFilled(ImVec2(p1.x - 14.0f, p0.y + 14.0f), 4.5f, ImGui::GetColorU32(accent));
            if (clicked) SetTheme(mode, true);
        };

        draw_theme_card("##ThLight", "Windows 10 Light", "Clean Fluent white", ThemeMode::Light,
                        ImVec4(1.00f, 1.00f, 1.00f, 1.0f), ImVec4(0.92f, 0.94f, 0.96f, 1.0f), ImVec4(1.00f, 0.96f, 0.82f, 1.0f));
        ImGui::SameLine(0.0f, card_gap);
        draw_theme_card("##ThSlate", "Slate Dark", "Soft blue-gray dark", ThemeMode::Slate,
                        ImVec4(0.08f, 0.09f, 0.12f, 1.0f), ImVec4(0.05f, 0.06f, 0.08f, 1.0f), ImVec4(0.16f, 0.22f, 0.28f, 1.0f));
        ImGui::SameLine(0.0f, card_gap);
        draw_theme_card("##ThOled", "OLED Dark", "True pitch black", ThemeMode::OledDark,
                        ImVec4(0.00f, 0.00f, 0.00f, 1.0f), ImVec4(0.03f, 0.04f, 0.05f, 1.0f), ImVec4(0.10f, 0.22f, 0.26f, 1.0f));
    }
    ImGui::EndChild();

    ImGui::Spacing();
    const float half_w = (ImGui::GetContentRegionAvail().x - 12.0f) * 0.5f;

    // 2. Updates + Default Task Manager side by side
    const UpdateSnapshot upd = updater_.Snapshot();
    ImGui::BeginChild("##SetUpdates", ImVec2(half_w, 0.0f), card_flags);
    {
        char ver_badge[32]{};
        std::snprintf(ver_badge, sizeof(ver_badge), "v%s", kVersionString);
        draw_section_hdr("Updates", ver_badge);
        ImGui::Spacing();

        ImVec4 st_col = ImGui::GetStyleColorVec4(ImGuiCol_Text);
        if (upd.phase == UpdatePhase::UpdateAvailable || upd.phase == UpdatePhase::UpToDate) {
            st_col = light ? ImVec4(0.04f, 0.44f, 0.22f, 1.0f) : ImVec4(0.36f, 0.88f, 0.56f, 1.0f);
        } else if (upd.phase == UpdatePhase::Error) {
            st_col = ImVec4(0.84f, 0.20f, 0.18f, 1.0f);
        }
        ImGui::TextColored(st_col, "%s", upd.status_text.c_str());

        if (upd.phase == UpdatePhase::Downloading || upd.phase == UpdatePhase::Verifying || upd.phase == UpdatePhase::ReadyToRestart) {
            ImGui::Spacing();
            ImGui::PushStyleColor(ImGuiCol_PlotHistogram, accent);
            ImGui::ProgressBar(std::clamp(upd.progress, 0.0f, 1.0f), ImVec2(-1.0f, 12.0f), "");
            ImGui::PopStyleColor();
        }
        if (upd.phase == UpdatePhase::UpdateAvailable && !upd.release.notes_summary.empty()) {
            ImGui::Spacing();
            ImGui::TextDisabled("%s", upd.release.notes_summary.c_str());
        }

        ImGui::Spacing();
        const bool busy = (upd.phase == UpdatePhase::Checking || upd.phase == UpdatePhase::Downloading || upd.phase == UpdatePhase::Verifying);
        ImGui::BeginDisabled(busy);
        if (ImGui::Button("Check for Updates", ImVec2(150.0f, 28.0f))) updater_.CheckForUpdatesAsync();
        if (upd.phase == UpdatePhase::UpdateAvailable) {
            ImGui::SameLine(0.0f, 8.0f);
            ImGui::PushStyleColor(ImGuiCol_Button, accent);
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
            if (ImGui::Button("Install Update", ImVec2(130.0f, 28.0f))) updater_.DownloadAndInstallAsync(window_.Handle());
            ImGui::PopStyleColor(2);
        }
        ImGui::EndDisabled();
    }
    ImGui::EndChild();

    ImGui::SameLine(0.0f, 12.0f);

    ImGui::BeginChild("##SetIfeo", ImVec2(0.0f, 0.0f), card_flags);
    {
        const char* badge_txt = "Stock TaskMgr";
        ImVec4 b_bg = light ? ImVec4(0.45f, 0.48f, 0.54f, 0.14f) : ImVec4(0.30f, 0.34f, 0.40f, 0.28f);
        ImVec4 b_fg = light ? ImVec4(0.32f, 0.35f, 0.40f, 1.00f) : ImVec4(0.68f, 0.72f, 0.78f, 1.00f);
        if (ifeo_status_.state == IfeoRegistrationState::RegisteredToSelf) {
            badge_txt = "TaskBai Active";
            b_bg = light ? ImVec4(0.06f, 0.52f, 0.26f, 0.14f) : ImVec4(0.14f, 0.52f, 0.30f, 0.30f);
            b_fg = light ? ImVec4(0.04f, 0.44f, 0.20f, 1.00f) : ImVec4(0.36f, 0.88f, 0.56f, 1.00f);
        } else if (ifeo_status_.state == IfeoRegistrationState::RegisteredToOther) {
            badge_txt = "Other Tool";
            b_bg = light ? ImVec4(0.78f, 0.50f, 0.04f, 0.16f) : ImVec4(0.62f, 0.42f, 0.10f, 0.30f);
            b_fg = light ? ImVec4(0.60f, 0.36f, 0.02f, 1.00f) : ImVec4(0.96f, 0.78f, 0.32f, 1.00f);
        }

        draw_section_hdr("Default Task Manager", badge_txt, &b_bg, &b_fg);
        ImGui::Spacing();
        ImGui::TextDisabled("Executable:");
        ImGui::TextWrapped("%s", ifeo_status_.current_exe_path.c_str());

        if (ifeo_status_.volatile_location_warning) {
            ImGui::Spacing();
            ImGui::TextColored(ImVec4(0.78f, 0.44f, 0.04f, 1.0f),
                "Tip: Move TaskBai.exe out of Downloads/Desktop before setting as default.");
        }
        if (!priv_status_.is_elevated) {
            ImGui::Spacing();
            ImGui::TextColored(ImVec4(0.84f, 0.22f, 0.18f, 1.0f),
                "Run as Administrator to change the default Task Manager.");
        }

        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(accent.x, accent.y, accent.z, light ? 0.18f : 0.28f));
        if (ImGui::Button("Set as Default", ImVec2(126.0f, 28.0f))) {
            const auto r = RegisterTaskBaiAsDefault();
            settings_ok_ = r.ok; settings_message_ = r.message; ifeo_status_ = QueryIfeoStatus();
        }
        ImGui::PopStyleColor();
        ImGui::SameLine(0.0f, 6.0f);
        if (ImGui::Button("Restore Stock", ImVec2(118.0f, 28.0f))) {
            const auto r = RestoreWindowsTaskManager();
            settings_ok_ = r.ok; settings_message_ = r.message; ifeo_status_ = QueryIfeoStatus();
        }
        ImGui::SameLine(0.0f, 6.0f);
        if (ImGui::Button("Refresh", ImVec2(76.0f, 28.0f))) ifeo_status_ = QueryIfeoStatus();

        if (!settings_message_.empty()) {
            ImGui::Spacing();
            ImGui::TextColored(
                settings_ok_
                    ? (light ? ImVec4(0.04f, 0.44f, 0.22f, 1.0f) : ImVec4(0.36f, 0.88f, 0.56f, 1.0f))
                    : ImVec4(0.84f, 0.20f, 0.18f, 1.0f),
                "%s", settings_message_.c_str()
            );
        }
    }
    ImGui::EndChild();

    ImGui::Spacing();

    ImGui::BeginChild("##SetRuntime", ImVec2(0.0f, 0.0f), card_flags);
    {
        draw_section_hdr("Engine & Diagnostics", "Zero-Driver");
        ImGui::Spacing();

        const ImVec4 ok_bg = light ? ImVec4(0.06f, 0.52f, 0.26f, 0.13f) : ImVec4(0.14f, 0.52f, 0.30f, 0.26f);
        const ImVec4 ok_fg = light ? ImVec4(0.04f, 0.44f, 0.20f, 1.00f) : ImVec4(0.36f, 0.88f, 0.56f, 1.00f);
        const ImVec4 muted_bg = light ? ImVec4(0.45f, 0.48f, 0.54f, 0.13f) : ImVec4(0.28f, 0.32f, 0.38f, 0.26f);
        const ImVec4 muted_fg = light ? ImVec4(0.30f, 0.34f, 0.40f, 1.00f) : ImVec4(0.66f, 0.70f, 0.76f, 1.00f);

        char vpill[32]{};
        std::snprintf(vpill, sizeof(vpill), "TaskBai v%s", kVersionString);
        DrawStatusPill(vpill, pill_bg, accent);
        ImGui::SameLine(0.0f, 8.0f);
        DrawStatusPill(priv_status_.is_elevated ? "Elevated (Admin)" : "Standard User",
                       priv_status_.is_elevated ? ok_bg : muted_bg,
                       priv_status_.is_elevated ? ok_fg : muted_fg);
        ImGui::SameLine(0.0f, 8.0f);
        DrawStatusPill(priv_status_.has_debug_privilege ? "SeDebugPrivilege: On" : "SeDebugPrivilege: Off",
                       priv_status_.has_debug_privilege ? ok_bg : muted_bg,
                       priv_status_.has_debug_privilege ? ok_fg : muted_fg);
        ImGui::SameLine(0.0f, 8.0f);
        DrawStatusPill(dx11_.IsFlipModel() ? "DXGI Flip-Model" : "DXGI Legacy",
                       dx11_.IsFlipModel() ? ok_bg : muted_bg,
                       dx11_.IsFlipModel() ? ok_fg : muted_fg);
        ImGui::SameLine(0.0f, 8.0f);
        DrawStatusPill(launch_opts_.launched_via_ifeo ? "IFEO Launch" : "Direct Launch",
                       pill_bg, accent);
    }
    ImGui::EndChild();
}

}  // namespace taskbai
