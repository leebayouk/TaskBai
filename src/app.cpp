#include "app.hpp"
#include "metrics.hpp"
#include "ui_widgets.hpp"
#include "version.hpp"
#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"

#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace taskbai {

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
    LoadWatchdogRulesFromDisk();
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
    ini_path_ = ResolveAppDataFilePath(L"layout.ini");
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

    icon_cache_.Initialize(dx11_.Device(), dx11_.Context(), window_.Instance(), wake_event_);
    imgui_initialized_ = true;
    return true;
}

void Application::ShutdownImGui() {
    if (service_worker_.joinable()) service_worker_.join();
    if (inspector_worker_.joinable()) inspector_worker_.join();
    if (lock_worker_.joinable()) lock_worker_.join();
    window_.CaptureGeometry(prefs_);
    SaveUserPrefs(prefs_);

    icon_cache_.Shutdown();
    if (!imgui_initialized_) return;
    if (!ini_path_.empty() && !skip_save_ini_on_exit_) {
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
    const bool mini = window_.IsMiniMode();
    const bool want_gpu_pdh = mini ||
                              active_tab_ == ActiveTab::Dashboard ||
                              active_tab_ == ActiveTab::Processes ||
                              active_tab_ == ActiveTab::Performance ||
                              active_tab_ == ActiveTab::Hardware;
    const bool want_sensors = !mini &&
                              (active_tab_ == ActiveTab::Performance ||
                               active_tab_ == ActiveTab::Hardware);
    snapshot_engine_.SetGpuPollingScope(want_gpu_pdh, want_sensors);
    snapshot_engine_.SetNetEtwCaptureEnabled(!mini && active_tab_ == ActiveTab::Processes && !window_.IsMinimized());
}

void Application::LoadWatchdogRulesFromDisk() {
    rules_path_ = ResolveAppDataFilePath(L"rules.ini");
    if (rules_path_.empty()) return;
    std::ifstream in(rules_path_, std::ios::binary);
    if (!in.is_open()) return;
    std::ostringstream ss;
    ss << in.rdbuf();
    watchdog_rules_ = ParseProcessRules(ss.str());
}

void Application::SaveWatchdogRulesToDisk() {
    if (rules_path_.empty()) rules_path_ = ResolveAppDataFilePath(L"rules.ini");
    if (rules_path_.empty()) return;
    std::ofstream out(rules_path_, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return;
    const std::string data = SerializeProcessRules(watchdog_rules_);
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
}

void Application::EnforceWatchdogRules(const SystemSnapshot* snap) {
    if (snap == nullptr || snap->sequence == last_watchdog_seq_) return;
    last_watchdog_seq_ = snap->sequence;
    if (watchdog_rules_.empty()) return;

    const uint32_t self_pid = GetCurrentProcessId();
    for (const auto& p : snap->processes) {
        if (IsProtectedSystemPid(p.pid, self_pid)) continue;
        const ProcessRule* rule = FindMatchingProcessRule(watchdog_rules_, p.name);
        if (rule == nullptr) continue;

        auto it = watchdog_applied_pids_.find(p.pid);
        if (it != watchdog_applied_pids_.end() && it->second == p.create_time) continue;

        bool any_ok = false;
        if (rule->set_priority) {
            if (SetTargetPriority(p.pid, rule->priority_class).ok) any_ok = true;
        }
        if (rule->set_affinity && rule->affinity_mask != 0) {
            if (SetTargetAffinity(p.pid, rule->affinity_mask).ok) any_ok = true;
        }
        if (rule->set_eco_qos) {
            if (SetTargetEfficiencyMode(p.pid, rule->eco_qos_enable).ok) any_ok = true;
        }
        watchdog_applied_pids_[p.pid] = p.create_time;
        if (any_ok) ++watchdog_applied_total_;
    }

    if (watchdog_applied_pids_.size() > 512) {
        watchdog_applied_pids_.clear();
    }
}

void Application::OpenWatchdogRulePrefill(const std::string& exe_name) {
    const std::string norm = NormalizeRuleExeName(exe_name);
    std::snprintf(rule_exe_buf_, sizeof(rule_exe_buf_), "%s", norm.c_str());
    SwitchTab(ActiveTab::Tools);
}

void Application::ResetTableLayouts() {
    if (!ini_path_.empty()) {
        DeleteFileA(ini_path_.c_str());
    }
    skip_save_ini_on_exit_ = true;
    ImGui::GetIO().IniFilename = nullptr;
    settings_ok_ = true;
    settings_message_ = "Cleared saved table layouts. Restart TaskBai to apply defaults.";
}

void Application::HandleKeyboardShortcuts(const SystemSnapshot* snap) {
    const ImGuiIO& io = ImGui::GetIO();
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_M, false)) {
        window_.SetMiniMode(!window_.IsMiniMode());
        SyncPollingScope();
    }
    if (window_.IsMiniMode()) return;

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
        if (ImGui::IsKeyPressed(ImGuiKey_5, false)) SwitchTab(ActiveTab::Tools);
        if (ImGui::IsKeyPressed(ImGuiKey_6, false)) SwitchTab(ActiveTab::Hardware);
        if (ImGui::IsKeyPressed(ImGuiKey_7, false)) SwitchTab(ActiveTab::Services);
        if (ImGui::IsKeyPressed(ImGuiKey_8, false)) SwitchTab(ActiveTab::Startup);
        if (ImGui::IsKeyPressed(ImGuiKey_9, false)) SwitchTab(ActiveTab::Settings);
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
    const bool animate = window_.IsFocused() && !window_.IsMiniMode() &&
                         (active_tab_ == ActiveTab::Performance || active_tab_ == ActiveTab::Dashboard);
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

    return moving;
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
        snapshot_engine_.SetTrayOnlyMode(hidden_tray && watchdog_rules_.empty());
        snapshot_engine_.SetNetEtwCaptureEnabled(!window_.IsMiniMode() && active_tab_ == ActiveTab::Processes && !minimized);

        const auto latest = snapshot_engine_.LatestSnapshot();
        if (latest != nullptr) {
            EnforceWatchdogRules(latest.get());
            if (latest->sequence != last_tray_sequence_) {
                last_tray_sequence_ = latest->sequence;
                wchar_t tip[128]{};
                swprintf_s(tip, L"TaskBai - CPU %.1f%% | RAM %.0f%%", latest->total_cpu_percent, latest->memory.memory_load_percent);
                window_.UpdateTrayTelemetry(latest->total_cpu_percent, tip);
            }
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

        if (window_.ConsumePendingTrayRestore() && prefs_.reset_to_dashboard_on_tray_restore && !window_.IsMiniMode()) {
            SwitchTab(ActiveTab::Dashboard);
        }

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

void Application::DrawMiniMonitorBar(const SystemSnapshot* snap) {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const bool light = (theme_mode_ == ThemeMode::Light);
    const ImVec4 accent = AccentImVec4(theme_mode_);
    const float h = vp->Size.y;
    const float w = vp->Size.x;

    window_.SetTitleBarHeight(static_cast<int>(h));
    window_.SetTitleBarButtonsWidth(86);
    window_.SetTitleBarInteractiveSpan(0, 0);

    const float line_h = ImGui::GetTextLineHeight();
    const float text_y = (h - line_h) * 0.5f;

    float x = 12.0f;
    if (ID3D11ShaderResourceView* logo = icon_cache_.AppLogoSrv(); logo != nullptr) {
        ImGui::SetCursorPos(ImVec2(x, (h - 18.0f) * 0.5f));
        ImGui::Image(ToImGuiTex(logo), ImVec2(18.0f, 18.0f));
        x += 26.0f;
    }

    ImGui::SetCursorPos(ImVec2(x, text_y));
    if (snap != nullptr) {
        if (font_bold_ != nullptr) ImGui::PushFont(font_bold_);
        ImGui::TextColored(accent, "CPU %.0f%%", snap->total_cpu_percent);
        if (font_bold_ != nullptr) ImGui::PopFont();
        ImGui::SameLine(0.0f, 12.0f);
        ImGui::Text("RAM %.0f%%", snap->memory.memory_load_percent);
        if (snap->gpu.available) {
            ImGui::SameLine(0.0f, 12.0f);
            ImGui::Text("GPU %.0f%%", snap->gpu.utilization_percent);
        }
        ImGui::SameLine(0.0f, 12.0f);
        char nbuf[32]{}; ImGui::TextDisabled("%s", FormatNetworkMbpsBuf(snap->network.recv_bps + snap->network.sent_bps, nbuf, sizeof(nbuf)));
    } else {
        ImGui::TextDisabled("TaskBai Mini");
    }

    const float btn_w = 34.0f;
    const float btn_h = 26.0f;
    const float btn_y = (h - btn_h) * 0.5f;
    ImGui::SetCursorPos(ImVec2(w - btn_w * 2.0f - 12.0f, btn_y));
    if (DrawWindowControlButton("##MiniExpand", WinCtrlIcon::Restore, btn_w, btn_h, light)) {
        window_.SetMiniMode(false);
        SyncPollingScope();
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Exit Mini Mode (Ctrl+M)");
    ImGui::SameLine(0.0f, 4.0f);
    if (DrawWindowControlButton("##MiniClose", WinCtrlIcon::Close, btn_w, btn_h, light)) {
        window_.Close();
    }

    if (ImGui::IsMouseDoubleClicked(0) && ImGui::GetIO().MousePos.x < (vp->Pos.x + w - btn_w * 2.0f - 16.0f)) {
        window_.SetMiniMode(false);
        SyncPollingScope();
    }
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
        if (window_.IsMiniMode()) {
            DrawMiniMonitorBar(snap.get());
        } else {
            DrawTitleBar(snap.get());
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
                    case ActiveTab::Tools:       DrawToolsTab(snap.get()); break;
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
        }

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
        btn_w * 4.0f + gap * 3.0f + right_pad + 8.0f;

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
    const float ctrl_x = win_w - (btn_w * 4.0f + gap * 3.0f + right_pad);
    const float start_x = ctrl_x - ((has_update || is_updating) ? (upd_w + gap * 2.0f) : 0.0f);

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

    ImGui::SetCursorPos(ImVec2(ctrl_x, btn_y));
    if (DrawWindowControlButton("##WinMini", WinCtrlIcon::MiniMode, btn_w, btn_h, light)) {
        window_.SetMiniMode(true);
        SyncPollingScope();
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Mini-Monitor Strip (Ctrl+M)");
    ImGui::SameLine(0.0f, gap);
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
            const float item_h = 33.0f;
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
            const float item_h = 26.0f;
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

        char rules_badge[24]{};
        if (!watchdog_rules_.empty()) std::snprintf(rules_badge, sizeof(rules_badge), "%zu", watchdog_rules_.size());
        if (draw_nav_item("##NavTools", NavIcon::Tools, "Tools & Rules", active_tab_ == ActiveTab::Tools, rules_badge, false, false)) {
            SwitchTab(ActiveTab::Tools);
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
                dl->AddText(ImVec2(wp.x + 36.0f, wp.y + footer_y + 10.0f), ImGui::GetColorU32(ImGuiCol_Text), line1);
                if (font_bold_ != nullptr) ImGui::PopFont();

                const char* mode_txt = snapshot_engine_.IsPaused()
                    ? (priv_status_.is_elevated ? "Admin • Paused" : "User • Paused")
                    : (priv_status_.is_elevated ? "Admin • Live" : "User • Live");
                dl->AddText(ImVec2(wp.x + 36.0f, wp.y + footer_y + 28.0f), ImGui::GetColorU32(ImGuiCol_TextDisabled), mode_txt);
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

        const char* tab_title = "Dashboard";
        switch (active_tab_) {
            case ActiveTab::Dashboard:   tab_title = "Dashboard"; break;
            case ActiveTab::Processes:   tab_title = "Processes"; break;
            case ActiveTab::Performance: tab_title = "Performance"; break;
            case ActiveTab::Connections: tab_title = "Active Network Connections"; break;
            case ActiveTab::Tools:       tab_title = "Tools & Watchdog Rules"; break;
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
            if (ImGui::Button(lbl, ImVec2(rate_w, btn_h))) {
                snapshot_engine_.SetIntervalMs(ms);
                prefs_.refresh_interval_ms = ms;
                SaveUserPrefs(prefs_);
            }
            if (cur_ms == ms) ImGui::PopStyleColor();
            if (ri < 2) ImGui::SameLine(0.0f, g);
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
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

void Application::StartLockQueryAsync(std::string path_utf8) {
    if (lock_busy_.exchange(true)) return;
    if (lock_worker_.joinable()) lock_worker_.join();
    lock_has_queried_ = true;
    lock_result_.ok = true;
    lock_result_.message = "Scanning file handles via Restart Manager...";
    lock_result_.processes.clear();

    lock_worker_ = std::thread([this, path = std::move(path_utf8)]() {
        LockQueryResult res = FindLockingProcessesUtf8(path);
        {
            std::lock_guard<std::mutex> lock(lock_mutex_);
            lock_pending_ = std::move(res);
            lock_ready_ = true;
        }
        lock_busy_.store(false);
        if (wake_event_ != nullptr) SetEvent(static_cast<HANDLE>(wake_event_));
    });
}

void Application::PollCompletedLockQuery() {
    std::lock_guard<std::mutex> lock(lock_mutex_);
    if (!lock_ready_) return;
    lock_result_ = std::move(lock_pending_);
    lock_ready_ = false;
}

void Application::OpenProcessInspector(uint32_t pid, const std::string& display_name, const std::string& image_name) {
    inspector_pid_ = pid;
    inspector_display_name_ = display_name;
    inspector_image_name_ = image_name;
    inspector_mod_filter_[0] = '\0';
    inspector_env_filter_[0] = '\0';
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

    ImGui::SetNextWindowSize(ImVec2(680.0f, 540.0f), ImGuiCond_FirstUseEver);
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

        const float body_h = std::max(160.0f, ImGui::GetContentRegionAvail().y - 38.0f);
        ImGui::BeginChild("##InspBody", ImVec2(0.0f, body_h), false);
        if (inspector_loading_.load()) {
            ImGui::TextDisabled("Verifying Authenticode signature, computing SHA-256, and collecting modules, sockets, and environment...");
        } else {
            const auto& r = inspector_result_;
            if (ImGui::BeginTabBar("##InspTabs")) {
                if (ImGui::BeginTabItem("General & Signature")) {
                    ImGui::Spacing();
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
                    ImGui::EndTabItem();
                }

                char mod_tab[48]{};
                std::snprintf(mod_tab, sizeof(mod_tab), "Modules (%zu)###InspModTab", r.loaded_modules.size());
                if (ImGui::BeginTabItem(mod_tab)) {
                    ImGui::Spacing();
                    ImGui::SetNextItemWidth(240.0f);
                    ImGui::InputTextWithHint("##ModFilt", "Filter DLLs...", inspector_mod_filter_, sizeof(inspector_mod_filter_));
                    ImGui::Spacing();
                    ImGui::BeginChild("##ModList", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders);
                    if (r.loaded_modules.empty()) {
                        ImGui::TextDisabled("No modules accessible (protected or elevated process).");
                    } else {
                        const std::string_view mf(inspector_mod_filter_);
                        inspector_mod_indices_.clear();
                        inspector_mod_indices_.reserve(r.loaded_modules.size());
                        for (size_t i = 0; i < r.loaded_modules.size(); ++i) {
                            if (mf.empty() || ContainsIgnoreCaseAscii(r.loaded_modules[i], mf)) inspector_mod_indices_.push_back(i);
                        }
                        ImGuiListClipper mclip;
                        mclip.Begin(static_cast<int>(inspector_mod_indices_.size()));
                        while (mclip.Step()) {
                            for (int i = mclip.DisplayStart; i < mclip.DisplayEnd; ++i) {
                                ImGui::TextUnformatted(r.loaded_modules[inspector_mod_indices_[static_cast<size_t>(i)]].c_str());
                            }
                        }
                    }
                    ImGui::EndChild();
                    ImGui::EndTabItem();
                }

                char sock_tab[48]{};
                std::snprintf(sock_tab, sizeof(sock_tab), "Sockets (%zu)###InspSockTab", r.active_sockets.size());
                if (ImGui::BeginTabItem(sock_tab)) {
                    ImGui::Spacing();
                    if (r.active_sockets.empty()) {
                        ImGui::TextDisabled("This process currently has no active TCP or UDP sockets.");
                    } else if (ImGui::BeginTable("##InspSockTbl", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingStretchProp, ImVec2(0.0f, 0.0f))) {
                        ImGui::TableSetupScrollFreeze(0, 1);
                        ImGui::TableSetupColumn("Proto", ImGuiTableColumnFlags_WidthFixed, 56.0f);
                        ImGui::TableSetupColumn("Local", ImGuiTableColumnFlags_WidthStretch);
                        ImGui::TableSetupColumn("Remote", ImGuiTableColumnFlags_WidthStretch);
                        ImGui::TableSetupColumn("State", ImGuiTableColumnFlags_WidthFixed, 96.0f);
                        ImGui::TableHeadersRow();
                        for (const auto& c : r.active_sockets) {
                            char loc[96]{}, rem[96]{};
                            std::snprintf(loc, sizeof(loc), "%s:%u", c.local_addr.c_str(), c.local_port);
                            if (c.remote_port > 0) std::snprintf(rem, sizeof(rem), "%s:%u", c.remote_addr.c_str(), c.remote_port);
                            else std::snprintf(rem, sizeof(rem), "*");
                            ImGui::TableNextRow();
                            ImGui::TableNextColumn(); ImGui::TextColored(accent, "%s", NetProtoLabel(c.proto));
                            ImGui::TableNextColumn(); ImGui::TextUnformatted(loc);
                            ImGui::TableNextColumn(); ImGui::TextUnformatted(rem);
                            ImGui::TableNextColumn(); ImGui::TextDisabled("%s", c.state.c_str());
                        }
                        ImGui::EndTable();
                    }
                    ImGui::EndTabItem();
                }

                char env_tab[48]{};
                std::snprintf(env_tab, sizeof(env_tab), "Environment (%zu)###InspEnvTab", r.env_vars.size());
                if (ImGui::BeginTabItem(env_tab)) {
                    ImGui::Spacing();
                    ImGui::SetNextItemWidth(240.0f);
                    ImGui::InputTextWithHint("##EnvFilt", "Filter environment variables...", inspector_env_filter_, sizeof(inspector_env_filter_));
                    ImGui::Spacing();
                    ImGui::BeginChild("##EnvList", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders);
                    if (r.env_vars.empty()) {
                        ImGui::TextDisabled("Environment block unavailable (access denied or protected process).");
                    } else {
                        const std::string_view ef(inspector_env_filter_);
                        inspector_env_indices_.clear();
                        inspector_env_indices_.reserve(r.env_vars.size());
                        for (size_t i = 0; i < r.env_vars.size(); ++i) {
                            if (ef.empty() || ContainsIgnoreCaseAscii(r.env_vars[i], ef)) inspector_env_indices_.push_back(i);
                        }
                        ImGuiListClipper eclip;
                        eclip.Begin(static_cast<int>(inspector_env_indices_.size()));
                        while (eclip.Step()) {
                            for (int i = eclip.DisplayStart; i < eclip.DisplayEnd; ++i) {
                                ImGui::TextUnformatted(r.env_vars[inspector_env_indices_[static_cast<size_t>(i)]].c_str());
                            }
                        }
                    }
                    ImGui::EndChild();
                    ImGui::EndTabItem();
                }

                ImGui::EndTabBar();
            }
        }
        ImGui::EndChild();

        ImGui::Spacing();
        const float close_w = 96.0f;
        ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - close_w);
        if (ImGui::Button("Close", ImVec2(close_w, 26.0f))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

}  // namespace taskbai
