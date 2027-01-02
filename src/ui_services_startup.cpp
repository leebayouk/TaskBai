#include "app.hpp"
#include "metrics.hpp"
#include "ui_widgets.hpp"
#include "imgui.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>

namespace taskbai {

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
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 2.0f);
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
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 2.0f);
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
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 2.0f);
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

}  // namespace taskbai
