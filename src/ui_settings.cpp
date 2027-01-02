#include "app.hpp"
#include "ui_widgets.hpp"
#include "version.hpp"
#include "imgui.h"

#include <algorithm>
#include <cstdio>

namespace taskbai {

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

    // 2. Layout & Behavior Card
    ImGui::BeginChild("##SetBehavior", ImVec2(0.0f, 0.0f), card_flags);
    {
        draw_section_hdr("Layout & Behavior", "v2.1");
        ImGui::Spacing();

        if (ImGui::Checkbox("Reset to Dashboard when restoring from system tray", &prefs_.reset_to_dashboard_on_tray_restore)) {
            SaveUserPrefs(prefs_);
        }
        ImGui::Spacing();
        if (ImGui::Button("Reset Table Layouts", ImVec2(162.0f, 28.0f))) {
            ResetTableLayouts();
        }
        ImGui::SameLine(0.0f, 8.0f);
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(accent.x, accent.y, accent.z, light ? 0.18f : 0.28f));
        if (ImGui::Button("Compact Mini-Monitor Mode (Ctrl+M)", ImVec2(246.0f, 28.0f))) {
            window_.SetMiniMode(true);
            SyncPollingScope();
        }
        ImGui::PopStyleColor();

        ImGui::SameLine(0.0f, 16.0f);
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("Default Refresh:");
        ImGui::SameLine(0.0f, 6.0f);
        const std::pair<const char*, uint32_t> rates[] = {{"0.5s", 500u}, {"1s", 1000u}, {"2s", 2000u}};
        for (size_t ri = 0; ri < 3; ++ri) {
            const auto [lbl, ms] = rates[ri];
            const bool active = (prefs_.refresh_interval_ms == ms);
            if (active) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(accent.x, accent.y, accent.z, light ? 0.22f : 0.36f));
            char rid[32]{};
            std::snprintf(rid, sizeof(rid), "%s##SetRate", lbl);
            if (ImGui::Button(rid, ImVec2(44.0f, 28.0f))) {
                prefs_.refresh_interval_ms = ms;
                snapshot_engine_.SetIntervalMs(ms);
                SaveUserPrefs(prefs_);
            }
            if (active) ImGui::PopStyleColor();
            if (ri < 2) ImGui::SameLine(0.0f, 4.0f);
        }
    }
    ImGui::EndChild();

    ImGui::Spacing();
    const float half_w = (ImGui::GetContentRegionAvail().x - 12.0f) * 0.5f;

    // 3. Updates + Default Task Manager side by side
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
