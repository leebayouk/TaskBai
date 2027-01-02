#include "app.hpp"
#include "metrics.hpp"
#include "ui_widgets.hpp"
#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace taskbai {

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

    // 3. Graphics Card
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

    const float left_w = (avail_w - gap) * 0.70f;
    const float body_h = std::max(280.0f, ImGui::GetContentRegionAvail().y - 4.0f);

    // Left Card: Active Apps & Top Processes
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

            const float line_h = ImGui::GetTextLineHeight();
            const float kSelH = std::max(22.0f, std::ceil(line_h + 4.0f));
            const float kDashRowH = kSelH + 8.0f;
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
                    if (ImGui::MenuItem("Create Watchdog Rule...")) OpenWatchdogRulePrefill(p.name);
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

    // Right Card: Quick Metrics & Controls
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

}  // namespace taskbai
