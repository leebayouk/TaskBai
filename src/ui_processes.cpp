#include "app.hpp"
#include "metrics.hpp"
#include "ui_widgets.hpp"
#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace taskbai {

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

                    DrawChevronIcon(ImVec2(cell_scr.x + 6.0f, cell_scr.y + kSelH * 0.5f), expanded, ImGui::GetColorU32(ImGuiCol_TextDisabled));
                    ImGui::SetCursorPos(ImVec2(cell_start.x + 16.0f, cell_start.y + (kSelH - 16.0f) * 0.5f));
                    const ProcessEntry& rep = snap->processes[dr.proc_index];
                    if (const IconRef ic = icon_cache_.GetProcessIcon(rep.pid, rep.create_time); ic.srv != nullptr) {
                        DrawIconRef(ic, 16.0f);
                        ImGui::SameLine(0.0f, 8.0f);
                    }
                    ImGui::SetCursorPosY(cell_start.y + (kSelH - line_h_proc) * 0.5f);
                    ImGui::Text("%s (%u)", dr.cluster_label.c_str(), dr.group_count);
                    ImGui::PopID();

                    char num[32]{};
                    ImGui::TableNextColumn();
                    if (prefs_.show_heat_tint) ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, Win10MetricCellBg(theme_mode_, dr.sum_cpu / 30.0, false));
                    std::snprintf(num, sizeof(num), (dr.sum_cpu > 0.05 && dr.sum_cpu < 1.0) ? "%.1f%%" : "%.0f%%", dr.sum_cpu);
                    RightAlignedText(num);

                    ImGui::TableNextColumn();
                    if (prefs_.show_heat_tint) ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, Win10MetricCellBg(theme_mode_, (static_cast<double>(dr.sum_mem) / total_phys) * 5.0, false));
                    RightAlignedText(FormatBytesBuf(dr.sum_mem, num, sizeof(num)));

                    ImGui::TableNextColumn();
                    if (prefs_.show_heat_tint) ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, Win10MetricCellBg(theme_mode_, dr.sum_disk_bps / (15.0 * 1024.0 * 1024.0), false));
                    RightAlignedText(FormatDiskMbPerSecBuf(dr.sum_disk_bps, num, sizeof(num)));

                    ImGui::TableNextColumn();
                    if (prefs_.show_heat_tint) ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, Win10MetricCellBg(theme_mode_, dr.sum_net_bps / (2.0 * 1024.0 * 1024.0), false));
                    RightAlignedText(FormatNetworkMbpsBuf(dr.sum_net_bps, num, sizeof(num)));

                    ImGui::TableNextColumn();
                    if (prefs_.show_heat_tint) ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, Win10MetricCellBg(theme_mode_, dr.sum_gpu / 35.0, false));
                    std::snprintf(num, sizeof(num), (dr.sum_gpu > 0.05 && dr.sum_gpu < 1.0) ? "%.1f%%" : "%.0f%%", dr.sum_gpu);
                    RightAlignedText(num);

                    ImGui::TableNextColumn();
                    RightAlignedText("-");

                    if (prefs_.detailed_process_columns) {
                        ImGui::TableNextColumn(); RightAlignedText(dr.sum_vram > 0 ? FormatBytesBuf(dr.sum_vram, num, sizeof(num)) : "0 B");
                        ImGui::TableNextColumn(); RightAlignedText(FormatBytesBuf(dr.sum_private, num, sizeof(num)));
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
                    if (ImGui::MenuItem("Create Watchdog Rule...")) OpenWatchdogRulePrefill(p.name);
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

                const float indent = static_cast<float>(dr.depth) * 14.0f + 10.0f;
                ImGui::SetCursorPos(ImVec2(cell_start.x + indent, cell_start.y + (kSelH - 16.0f) * 0.5f));
                if (const IconRef ic = icon_cache_.GetProcessIcon(p.pid, p.create_time); ic.srv != nullptr) {
                    DrawIconRef(ic, 16.0f);
                    ImGui::SameLine(0.0f, 8.0f);
                }
                ImGui::SetCursorPosY(cell_start.y + (kSelH - line_h_proc) * 0.5f);
                ImGui::TextUnformatted(p.display_name.c_str());
                ImGui::PopID();

                char num[32]{};
                ImGui::TableNextColumn();
                if (prefs_.show_heat_tint) ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, Win10MetricCellBg(theme_mode_, p.cpu_percent / 30.0, false));
                std::snprintf(num, sizeof(num), (p.cpu_percent > 0.05 && p.cpu_percent < 1.0) ? "%.1f%%" : "%.0f%%", p.cpu_percent);
                RightAlignedText(num);

                ImGui::TableNextColumn();
                if (prefs_.show_heat_tint) ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, Win10MetricCellBg(theme_mode_, (static_cast<double>(p.working_set_bytes) / total_phys) * 5.0, false));
                RightAlignedText(FormatBytesBuf(p.working_set_bytes, num, sizeof(num)));

                ImGui::TableNextColumn();
                const double disk_bps = p.io_read_bps + p.io_write_bps;
                if (prefs_.show_heat_tint) ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, Win10MetricCellBg(theme_mode_, disk_bps / (15.0 * 1024.0 * 1024.0), false));
                RightAlignedText(FormatDiskMbPerSecBuf(disk_bps, num, sizeof(num)));

                ImGui::TableNextColumn();
                if (prefs_.show_heat_tint) ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, Win10MetricCellBg(theme_mode_, p.net_bps / (2.0 * 1024.0 * 1024.0), false));
                RightAlignedText(FormatNetworkMbpsBuf(p.net_bps, num, sizeof(num)));

                ImGui::TableNextColumn();
                if (prefs_.show_heat_tint) ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, Win10MetricCellBg(theme_mode_, p.gpu_percent / 35.0, false));
                std::snprintf(num, sizeof(num), (p.gpu_percent > 0.05 && p.gpu_percent < 1.0) ? "%.1f%%" : "%.0f%%", p.gpu_percent);
                RightAlignedText(num);

                ImGui::TableNextColumn();
                std::snprintf(num, sizeof(num), "%u", p.pid);
                RightAlignedText(num);

                if (prefs_.detailed_process_columns) {
                    ImGui::TableNextColumn(); RightAlignedText(p.gpu_vram_bytes > 0 ? FormatBytesBuf(p.gpu_vram_bytes, num, sizeof(num)) : "0 B");
                    ImGui::TableNextColumn(); RightAlignedText(FormatBytesBuf(p.private_bytes, num, sizeof(num)));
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

}  // namespace taskbai
