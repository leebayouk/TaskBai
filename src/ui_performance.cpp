#include "app.hpp"
#include "metrics.hpp"
#include "ui_widgets.hpp"
#include "imgui.h"

#include <algorithm>
#include <cstdio>

namespace taskbai {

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
    const uint32_t interval_ms = snapshot_engine_.IntervalMs();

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

            DrawSmoothAreaChart("##CpuArea", snap->cpu_history, 100.0f, cpu_col, light, tall_h, "%", interval_ms);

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

            DrawSmoothAreaChart("##RamArea", snap->ram_history, 100.0f, ram_col, light, show_all ? 68.0f : 180.0f, "%", interval_ms);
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

                DrawSmoothAreaChart("##GpuArea", snap->gpu_history, 100.0f, gpu_col, light, show_all ? 68.0f : 180.0f, "%", interval_ms);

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
            DrawSmoothAreaChart("##NetArea", snap->net_history_mbps, peak * 1.15f, net_col, light, show_all ? 62.0f : 180.0f, " Mbps", interval_ms);

            if (!snap->network_adapters.empty()) {
                ImGui::Spacing();
                if (ImGui::BeginTable("##NetAdaptersTbl", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp)) {
                    ImGui::TableSetupColumn("Adapter", ImGuiTableColumnFlags_WidthStretch);
                    ImGui::TableSetupColumn("Link", ImGuiTableColumnFlags_WidthFixed, 68.0f);
                    ImGui::TableSetupColumn("Down", ImGuiTableColumnFlags_WidthFixed, 78.0f);
                    ImGui::TableSetupColumn("Up", ImGuiTableColumnFlags_WidthFixed, 78.0f);
                    ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
                    ImGui::TableNextColumn(); DrawAlignedTableHeader("##na_name", "Adapter", 0);
                    ImGui::TableNextColumn(); DrawAlignedTableHeader("##na_lnk", "Link", 2);
                    ImGui::TableNextColumn(); DrawAlignedTableHeader("##na_dn", "Down", 2);
                    ImGui::TableNextColumn(); DrawAlignedTableHeader("##na_up", "Up", 2);
                    for (const auto& a : snap->network_adapters) {
                        ImGui::TableNextRow();
                        ImGui::TableNextColumn(); ImGui::TextUnformatted(a.name.c_str());
                        ImGui::TableNextColumn();
                        if (a.link_speed_bps >= 1000000000ULL) {
                            char lb[24]{};
                            std::snprintf(lb, sizeof(lb), "%.1f Gbps", static_cast<double>(a.link_speed_bps) / 1e9);
                            RightAlignedText(lb);
                        } else if (a.link_speed_bps >= 1000000ULL) {
                            char lb[24]{};
                            std::snprintf(lb, sizeof(lb), "%llu Mbps", static_cast<unsigned long long>(a.link_speed_bps / 1000000ULL));
                            RightAlignedText(lb);
                        } else {
                            RightAlignedText("-");
                        }
                        ImGui::TableNextColumn(); RightAlignedText(FormatNetworkMbps(a.recv_bps).c_str());
                        ImGui::TableNextColumn(); RightAlignedText(FormatNetworkMbps(a.sent_bps).c_str());
                    }
                    ImGui::EndTable();
                }
            }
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
            DrawSmoothAreaChart("##DiskArea", snap->disk_history_mbps, peak * 1.15f, dsk_col, light, show_all ? 62.0f : 180.0f, " MB/s", interval_ms);

            if (!snap->disks.empty()) {
                ImGui::Spacing();
                if (ImGui::BeginTable("##PerfDisksTbl", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp)) {
                    ImGui::TableSetupColumn("Drive", ImGuiTableColumnFlags_WidthStretch);
                    ImGui::TableSetupColumn("Read", ImGuiTableColumnFlags_WidthFixed, 86.0f);
                    ImGui::TableSetupColumn("Write", ImGuiTableColumnFlags_WidthFixed, 86.0f);
                    ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
                    ImGui::TableNextColumn(); DrawAlignedTableHeader("##dk_name", "Physical Drive", 0);
                    ImGui::TableNextColumn(); DrawAlignedTableHeader("##dk_rd", "Read", 2);
                    ImGui::TableNextColumn(); DrawAlignedTableHeader("##dk_wr", "Write", 2);
                    for (const auto& d : snap->disks) {
                        ImGui::TableNextRow();
                        ImGui::TableNextColumn(); ImGui::Text("Disk %s", d.name.c_str());
                        ImGui::TableNextColumn(); RightAlignedText(FormatDiskMbPerSec(d.read_bps).c_str());
                        ImGui::TableNextColumn(); RightAlignedText(FormatDiskMbPerSec(d.write_bps).c_str());
                    }
                    ImGui::EndTable();
                }
            }
        }
        ImGui::EndChild();
    }
}

}  // namespace taskbai
