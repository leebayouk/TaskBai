#include "app.hpp"
#include "ui_widgets.hpp"
#include "imgui.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace taskbai {

void Application::DrawToolsTab(const SystemSnapshot* snap) {
    (void)snap;
    PollCompletedLockQuery();
    const bool light = (theme_mode_ == ThemeMode::Light);
    const ImVec4 accent = AccentImVec4(theme_mode_);
    const ImVec4 pill_bg(accent.x, accent.y, accent.z, light ? 0.13f : 0.20f);
    const ImVec4 ok_bg = light ? ImVec4(0.06f, 0.52f, 0.26f, 0.14f) : ImVec4(0.14f, 0.52f, 0.30f, 0.30f);
    const ImVec4 ok_fg = light ? ImVec4(0.04f, 0.44f, 0.20f, 1.00f) : ImVec4(0.36f, 0.88f, 0.56f, 1.00f);
    const ImVec4 muted_bg = light ? ImVec4(0.45f, 0.48f, 0.54f, 0.14f) : ImVec4(0.30f, 0.34f, 0.40f, 0.28f);
    const ImVec4 muted_fg = light ? ImVec4(0.32f, 0.35f, 0.40f, 1.00f) : ImVec4(0.66f, 0.70f, 0.76f, 1.00f);

    constexpr ImGuiChildFlags card_flags =
        ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding;

    auto draw_section_hdr = [&](const char* title, const char* badge) {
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
            DrawStatusPill(badge, pill_bg, accent);
        }
        ImGui::Separator();
    };

    // 1. Locked File Finder (Windows Restart Manager API)
    ImGui::BeginChild("##ToolsLockCard", ImVec2(0.0f, 0.0f), card_flags);
    {
        draw_section_hdr("Locked File Finder", "Restart Manager");
        ImGui::Spacing();
        ImGui::TextDisabled("Select or paste a file path to see which processes currently hold a lock on it.");
        ImGui::Spacing();

        const float btn_total = 94.0f + 110.0f + 12.0f;
        ImGui::SetNextItemWidth(std::max(180.0f, ImGui::GetContentRegionAvail().x - btn_total));
        const bool enter_scan = ImGui::InputTextWithHint("##LockPath", "C:\\path\\to\\locked-file.ext", lock_path_buf_, sizeof(lock_path_buf_), ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine(0.0f, 6.0f);
        if (ImGui::Button("Browse...", ImVec2(94.0f, 26.0f))) {
            const std::string picked = BrowseForLockedFileUtf8(window_.Handle());
            if (!picked.empty()) {
                std::snprintf(lock_path_buf_, sizeof(lock_path_buf_), "%s", picked.c_str());
                StartLockQueryAsync(lock_path_buf_);
            }
        }
        ImGui::SameLine(0.0f, 6.0f);
        ImGui::BeginDisabled(lock_busy_.load());
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(accent.x, accent.y, accent.z, light ? 0.18f : 0.28f));
        if (ImGui::Button(lock_busy_.load() ? "Scanning..." : "Check Locks", ImVec2(110.0f, 26.0f)) || (enter_scan && !lock_busy_.load())) {
            StartLockQueryAsync(lock_path_buf_);
        }
        ImGui::PopStyleColor();
        ImGui::EndDisabled();

        if (lock_has_queried_) {
            ImGui::Spacing();
            ImGui::TextColored(
                lock_result_.ok
                    ? (lock_result_.processes.empty() ? ok_fg : accent)
                    : ImVec4(0.84f, 0.20f, 0.18f, 1.0f),
                "%s", lock_result_.message.c_str()
            );

            if (!lock_result_.processes.empty()) {
                ImGui::Spacing();
                if (ImGui::BeginTable("##LockTable", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp)) {
                    ImGui::TableSetupColumn("Process / App", ImGuiTableColumnFlags_WidthStretch);
                    ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, 108.0f);
                    ImGui::TableSetupColumn("PID", ImGuiTableColumnFlags_WidthFixed, 68.0f);
                    ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthFixed, 86.0f);
                    ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
                    ImGui::TableNextColumn(); DrawAlignedTableHeader("##lk_app", "Process / App", 0);
                    ImGui::TableNextColumn(); DrawAlignedTableHeader("##lk_typ", "Type", 1);
                    ImGui::TableNextColumn(); DrawAlignedTableHeader("##lk_pid", "PID", 2);
                    ImGui::TableNextColumn(); DrawAlignedTableHeader("##lk_act", "Action", 1);

                    for (size_t i = 0; i < lock_result_.processes.size(); ++i) {
                        const auto& lp = lock_result_.processes[i];
                        ImGui::TableNextRow(ImGuiTableRowFlags_None, 28.0f);
                        ImGui::TableNextColumn();
                        ImGui::AlignTextToFramePadding();
                        if (font_bold_ != nullptr) ImGui::PushFont(font_bold_);
                        ImGui::TextUnformatted(lp.app_name.c_str());
                        if (font_bold_ != nullptr) ImGui::PopFont();
                        if (!lp.service_short_name.empty()) {
                            ImGui::SameLine(0.0f, 6.0f);
                            ImGui::TextDisabled("[%s]", lp.service_short_name.c_str());
                        }

                        ImGui::TableNextColumn();
                        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 2.0f);
                        DrawFixedBadge(lp.app_type.c_str(), 94.0f, 20.0f, pill_bg, accent);

                        ImGui::TableNextColumn();
                        ImGui::AlignTextToFramePadding();
                        char pbuf[24]{};
                        std::snprintf(pbuf, sizeof(pbuf), "%u", lp.pid);
                        RightAlignedText(pbuf);

                        ImGui::TableNextColumn();
                        ImGui::PushID(static_cast<int>(i));
                        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.76f, 0.20f, 0.22f, 1.0f));
                        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
                        if (ImGui::Button("End Task", ImVec2(74.0f, 22.0f))) {
                            const ActionResult res = TerminateTargetProcess(lp.pid);
                            SetStatusBanner(res);
                            snapshot_engine_.RequestImmediateRefresh();
                            StartLockQueryAsync(lock_path_buf_);
                        }
                        ImGui::PopStyleColor(2);
                        ImGui::PopID();
                    }
                    ImGui::EndTable();
                }
            }
        }
    }
    ImGui::EndChild();

    ImGui::Spacing();

    // 2. Persistent Process Rules (Watchdog)
    ImGui::BeginChild("##ToolsWatchdogCard", ImVec2(0.0f, 0.0f), card_flags);
    {
        char wbadge[48]{};
        std::snprintf(wbadge, sizeof(wbadge), "%zu Rule%s  •  %u Applied",
                      watchdog_rules_.size(), watchdog_rules_.size() == 1 ? "" : "s", watchdog_applied_total_);
        draw_section_hdr("Process Watchdog Rules", wbadge);
        ImGui::Spacing();
        ImGui::TextDisabled("Automatically apply Priority, CPU Affinity, or EcoQoS whenever a matching executable launches.");
        ImGui::Spacing();

        // Add / Edit Rule Form
        ImGui::SetNextItemWidth(220.0f);
        ImGui::InputTextWithHint("##RuleExe", "Executable (e.g. valorant.exe)", rule_exe_buf_, sizeof(rule_exe_buf_));
        ImGui::SameLine(0.0f, 10.0f);
        ImGui::Checkbox("Priority", &rule_set_pri_);
        if (rule_set_pri_) {
            ImGui::SameLine(0.0f, 6.0f);
            ImGui::SetNextItemWidth(124.0f);
            const char* pri_names[] = {"Idle", "Below Normal", "Normal", "Above Normal", "High", "Realtime"};
            ImGui::Combo("##RulePri", &rule_pri_idx_, pri_names, 6);
        }
        ImGui::SameLine(0.0f, 10.0f);
        ImGui::Checkbox("EcoQoS", &rule_set_eco_);
        if (rule_set_eco_) {
            ImGui::SameLine(0.0f, 6.0f);
            if (ImGui::Button(rule_eco_enable_ ? "On##EcoVal" : "Off##EcoVal", ImVec2(42.0f, 0.0f))) {
                rule_eco_enable_ = !rule_eco_enable_;
            }
        }
        ImGui::SameLine(0.0f, 10.0f);
        ImGui::Checkbox("Affinity", &rule_set_aff_);
        if (rule_set_aff_) {
            ImGui::SameLine(0.0f, 6.0f);
            if (rule_aff_mask_ == 0) {
                DWORD_PTR pm = 0, sm = 0;
                if (GetProcessAffinityMask(GetCurrentProcess(), &pm, &sm)) rule_aff_mask_ = static_cast<uint64_t>(sm);
                else rule_aff_mask_ = 0xFFULL;
            }
            char mask_buf[24]{};
            std::snprintf(mask_buf, sizeof(mask_buf), "%llX", static_cast<unsigned long long>(rule_aff_mask_));
            ImGui::SetNextItemWidth(82.0f);
            if (ImGui::InputText("##RuleAffHex", mask_buf, sizeof(mask_buf), ImGuiInputTextFlags_CharsHexadecimal)) {
                rule_aff_mask_ = static_cast<uint64_t>(std::strtoull(mask_buf, nullptr, 16));
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Hex CPU bitmask (e.g. FF for CPUs 0-7)");
        }

        ImGui::SameLine(0.0f, 12.0f);
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(accent.x, accent.y, accent.z, light ? 0.18f : 0.28f));
        if (ImGui::Button("Save Rule", ImVec2(92.0f, 26.0f))) {
            const std::string norm = NormalizeRuleExeName(rule_exe_buf_);
            if (norm.empty()) {
                tools_ok_ = false;
                tools_message_ = "Enter an executable name (for example: game.exe).";
            } else if (!rule_set_pri_ && !rule_set_eco_ && !rule_set_aff_) {
                tools_ok_ = false;
                tools_message_ = "Enable at least one action (Priority, EcoQoS, or Affinity).";
            } else {
                ProcessRule nr{};
                nr.exe_name = norm;
                nr.enabled = true;
                nr.set_priority = rule_set_pri_;
                nr.priority_class = kPriorityOptions[std::clamp(rule_pri_idx_, 0, 5)].value;
                nr.set_eco_qos = rule_set_eco_;
                nr.eco_qos_enable = rule_eco_enable_;
                nr.set_affinity = rule_set_aff_;
                nr.affinity_mask = rule_aff_mask_;

                bool replaced = false;
                for (auto& existing : watchdog_rules_) {
                    if (existing.exe_name == norm) {
                        existing = nr;
                        replaced = true;
                        break;
                    }
                }
                if (!replaced) watchdog_rules_.push_back(std::move(nr));
                SaveWatchdogRulesToDisk();
                watchdog_applied_pids_.clear();
                last_watchdog_seq_ = 0;
                rule_exe_buf_[0] = '\0';
                tools_ok_ = true;
                tools_message_ = (replaced ? "Updated rule for " : "Added rule for ") + norm + ".";
            }
        }
        ImGui::PopStyleColor();

        if (!tools_message_.empty()) {
            ImGui::Spacing();
            ImGui::TextColored(tools_ok_ ? ok_fg : ImVec4(0.84f, 0.20f, 0.18f, 1.0f), "%s", tools_message_.c_str());
        }

        ImGui::Spacing();
        if (watchdog_rules_.empty()) {
            ImGui::TextDisabled("No watchdog rules saved yet. Add one above or right-click any process -> Create Watchdog Rule.");
        } else if (ImGui::BeginTable("##RulesTable", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("Executable", ImGuiTableColumnFlags_WidthFixed, 200.0f);
            ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthFixed, 84.0f);
            ImGui::TableSetupColumn("Actions", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("Controls", ImGuiTableColumnFlags_WidthFixed, 136.0f);
            ImGui::TableSetupColumn("Delete", ImGuiTableColumnFlags_WidthFixed, 74.0f);
            ImGui::TableHeadersRow();

            int delete_idx = -1;
            for (size_t i = 0; i < watchdog_rules_.size(); ++i) {
                auto& r = watchdog_rules_[i];
                ImGui::TableNextRow(ImGuiTableRowFlags_None, 28.0f);

                ImGui::TableNextColumn();
                ImGui::AlignTextToFramePadding();
                if (font_bold_ != nullptr) ImGui::PushFont(font_bold_);
                ImGui::TextUnformatted(r.exe_name.c_str());
                if (font_bold_ != nullptr) ImGui::PopFont();

                ImGui::TableNextColumn();
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 2.0f);
                if (r.enabled) DrawFixedBadge("Active", 68.0f, 20.0f, ok_bg, ok_fg);
                else DrawFixedBadge("Paused", 68.0f, 20.0f, muted_bg, muted_fg);

                ImGui::TableNextColumn();
                ImGui::AlignTextToFramePadding();
                std::string desc;
                if (r.set_priority) desc += std::string("Priority: ") + PriorityClassName(r.priority_class);
                if (r.set_eco_qos) {
                    if (!desc.empty()) desc += "   |   ";
                    desc += r.eco_qos_enable ? "EcoQoS: On" : "EcoQoS: Off";
                }
                if (r.set_affinity && r.affinity_mask != 0) {
                    if (!desc.empty()) desc += "   |   ";
                    desc += "Affinity: " + FormatAffinityMaskHex(r.affinity_mask);
                }
                ImGui::TextUnformatted(desc.c_str());

                ImGui::TableNextColumn();
                ImGui::PushID(static_cast<int>(i));
                if (ImGui::Button(r.enabled ? "Pause" : "Enable", ImVec2(60.0f, 22.0f))) {
                    r.enabled = !r.enabled;
                    SaveWatchdogRulesToDisk();
                    watchdog_applied_pids_.clear();
                    last_watchdog_seq_ = 0;
                }
                ImGui::SameLine(0.0f, 4.0f);
                if (ImGui::Button("Edit", ImVec2(54.0f, 22.0f))) {
                    std::snprintf(rule_exe_buf_, sizeof(rule_exe_buf_), "%s", r.exe_name.c_str());
                    rule_set_pri_ = r.set_priority;
                    rule_pri_idx_ = 2;
                    for (int pi = 0; pi < 6; ++pi) {
                        if (kPriorityOptions[pi].value == r.priority_class) { rule_pri_idx_ = pi; break; }
                    }
                    rule_set_eco_ = r.set_eco_qos;
                    rule_eco_enable_ = r.eco_qos_enable;
                    rule_set_aff_ = r.set_affinity;
                    rule_aff_mask_ = r.affinity_mask;
                    tools_ok_ = true;
                    tools_message_ = "Loaded " + r.exe_name + " into editor above.";
                }
                ImGui::TableNextColumn();
                if (ImGui::Button("Remove", ImVec2(64.0f, 22.0f))) {
                    delete_idx = static_cast<int>(i);
                }
                ImGui::PopID();
            }
            ImGui::EndTable();

            if (delete_idx >= 0) {
                watchdog_rules_.erase(watchdog_rules_.begin() + delete_idx);
                SaveWatchdogRulesToDisk();
                tools_ok_ = true;
                tools_message_ = "Removed watchdog rule.";
            }
        }
    }
    ImGui::EndChild();
}

}  // namespace taskbai
