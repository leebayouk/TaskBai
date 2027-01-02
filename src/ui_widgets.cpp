#include "ui_widgets.hpp"

#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace taskbai {

ImTextureID ToImGuiTex(ID3D11ShaderResourceView* srv) {
    return static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(srv));
}

void DrawIconRef(const IconRef& icon, float size_px) {
    if (icon.srv == nullptr) return;
    ImGui::Image(ToImGuiTex(icon.srv), ImVec2(size_px, size_px), ImVec2(icon.u0, icon.v0), ImVec2(icon.u1, icon.v1));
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
        case NavIcon::Tools:
            dl->AddRect(ImVec2(c.x - 5.0f, c.y - 2.0f), ImVec2(c.x + 5.0f, c.y + 5.5f), col, 1.5f, 0, 1.3f);
            dl->AddCircle(ImVec2(c.x, c.y - 3.5f), 2.6f, col, 12, 1.3f);
            dl->AddCircleFilled(ImVec2(c.x, c.y + 1.8f), 1.2f, col);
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
    } else if (icon == WinCtrlIcon::MiniMode) {
        dl->AddRect(ImVec2(c.x - 5.5f, c.y - 3.5f), ImVec2(c.x + 5.5f, c.y + 3.5f), col, 1.5f, 0, 1.3f);
        dl->AddLine(ImVec2(c.x - 2.5f, c.y), ImVec2(c.x + 2.5f, c.y), col, 1.3f);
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
    const char* unit_suffix,
    uint32_t interval_ms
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
    uint32_t interval_ms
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
        0x0020, 0x007E,
        0x2022, 0x2022,
        0,
    };
    static constexpr ImWchar kHeroRanges[] = {
        0x0020, 0x007E,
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

std::string ResolveAppDataFilePath(const wchar_t* filename) {
    PWSTR appdata = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &appdata)) || appdata == nullptr) {
        return {};
    }
    std::wstring dir = std::wstring(appdata) + L"\\TaskBai";
    CoTaskMemFree(appdata);
    CreateDirectoryW(dir.c_str(), nullptr);

    const std::wstring full_w = dir + L"\\" + filename;
    const int needed = WideCharToMultiByte(CP_UTF8, 0, full_w.data(), static_cast<int>(full_w.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, full_w.data(), static_cast<int>(full_w.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

}  // namespace taskbai
