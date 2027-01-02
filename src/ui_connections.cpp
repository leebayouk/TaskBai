#include "app.hpp"
#include "metrics.hpp"
#include "ui_widgets.hpp"
#include "imgui.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace taskbai {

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

}  // namespace taskbai
