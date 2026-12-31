#include "app.hpp"
#include "metrics.hpp"
#include "version.hpp"
#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"

#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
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

void RightAlignedText(const char* text) {
    const float text_w = ImGui::CalcTextSize(text).x;
    const float avail_w = ImGui::GetContentRegionAvail().x;
    if (avail_w > text_w) {
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (avail_w - text_w));
    }
    ImGui::TextUnformatted(text);
}

void RightAlignedTextColored(const ImVec4& col, const char* text) {
    const float text_w = ImGui::CalcTextSize(text).x;
    const float avail_w = ImGui::GetContentRegionAvail().x;
    if (avail_w > text_w) {
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (avail_w - text_w));
    }
    ImGui::TextColored(col, "%s", text);
}

void DrawKeyValueRow(const char* label, const std::string& value) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TextDisabled("%s", label);
    ImGui::TableNextColumn();
    ImGui::TextWrapped("%s", value.empty() ? "Unavailable" : value.c_str());
}

// Windows 10 Task Manager-style soft heat-tinted cell backgrounds
ImU32 HeatCellBgColor(ThemeMode mode, double ratio) {
    if (ratio <= 0.015) return 0;
    const float t = static_cast<float>(std::clamp(ratio, 0.0, 1.0));
    if (mode == ThemeMode::Light) {
        // Soft warm yellow -> amber -> soft orange-coral on white
        const float r = 1.00f;
        const float g = 0.94f - 0.34f * t;
        const float b = 0.72f - 0.44f * t;
        const float a = 0.32f + 0.36f * t;
        return ImGui::GetColorU32(ImVec4(r, g, b, a));
    } else {
        // Subtle warm amber tint on dark backgrounds
        const float r = 0.85f;
        const float g = 0.62f - 0.30f * t;
        const float b = 0.18f;
        const float a = 0.10f + 0.24f * t;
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

void LoadUiFont() {
    ImGuiIO& io = ImGui::GetIO();
    ImFontConfig cfg{};
    cfg.OversampleH = 2;
    cfg.OversampleV = 2;
    cfg.PixelSnapH = true;

    const char* candidates[] = {
        "C:\\Windows\\Fonts\\segoeui.ttf",
        "C:\\Windows\\Fonts\\arial.ttf",
    };
    for (const char* path : candidates) {
        if (GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES) {
            if (io.Fonts->AddFontFromFileTTF(path, 15.5f, &cfg) != nullptr) {
                return;
            }
        }
    }
    io.Fonts->AddFontDefault();
}

}  // namespace

Application::Application(
    AppWindow& window,
    Dx11Context& dx11,
    SnapshotEngine& snapshot_engine,
    ProcessInspector& inspector,
    AutoUpdater& updater,
    const PrivilegeStatus& priv_status,
    const LaunchOptions& launch_opts,
    void* wake_event_handle
)
    : window_(window),
      dx11_(dx11),
      snapshot_engine_(snapshot_engine),
      inspector_(inspector),
      updater_(updater),
      priv_status_(priv_status),
      launch_opts_(launch_opts),
      wake_event_(wake_event_handle) {
    theme_mode_ = LoadSavedThemeMode();
    ifeo_status_ = QueryIfeoStatus();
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
    io.IniFilename = nullptr;

    LoadUiFont();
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

    icon_cache_.Initialize(dx11_.Device(), window_.Instance());
    imgui_initialized_ = true;
    return true;
}

void Application::ShutdownImGui() {
    icon_cache_.Shutdown();
    if (!imgui_initialized_) return;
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

void Application::SyncPollingScope() {
    const bool want_gpu = (active_tab_ == ActiveTab::Performance || active_tab_ == ActiveTab::Hardware);
    snapshot_engine_.SetGpuPollingScope(want_gpu, want_gpu);
}

bool Application::UpdateSmoothMeters(const SystemSnapshot* snap) {
    if (snap == nullptr) return false;
    constexpr float alpha = 0.24f;
    bool moving = false;

    auto step = [&](float& cur, float target) {
        const float diff = target - cur;
        if (std::fabs(diff) > 0.15f) {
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

    return moving && active_tab_ == ActiveTab::Performance;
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
    // Non-blocking background update check on startup
    updater_.CheckForUpdatesAsync();

    MSG msg{};
    bool running = true;
    int burst_frames = 6;

    while (running) {
        const bool minimized = window_.IsMinimized();
        snapshot_engine_.SetWindowMinimized(minimized);

        if (minimized || occluded_) {
            if (occluded_ && !minimized && dx11_.Present(false) == PresentStatus::Ok) {
                occluded_ = false;
                burst_frames = 4;
            }
            if (wake_event_ != nullptr) {
                HANDLE h = static_cast<HANDLE>(wake_event_);
                MsgWaitForMultipleObjects(1, &h, FALSE, 250, QS_ALLINPUT);
            } else {
                WaitMessage();
            }
        } else if (burst_frames <= 0) {
            if (wake_event_ != nullptr) {
                HANDLE h = static_cast<HANDLE>(wake_event_);
                if (MsgWaitForMultipleObjects(1, &h, FALSE, INFINITE, QS_ALLINPUT) == WAIT_OBJECT_0) {
                    burst_frames = 6;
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

        if (saw_message) burst_frames = std::max(burst_frames, 5);
        if (window_.IsMinimized() || occluded_) continue;

        uint32_t nw = 0, nh = 0;
        if (window_.ConsumePendingResize(nw, nh)) {
            dx11_.Resize(nw, nh);
            burst_frames = std::max(burst_frames, 4);
        }

        if (burst_frames > 0) {
            RenderFrame();
            --burst_frames;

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
    icon_cache_.BeginFrame();
    const std::shared_ptr<const SystemSnapshot> snap = snapshot_engine_.LatestSnapshot();

    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(vp->Size);

    constexpr ImGuiWindowFlags root_flags =
        ImGuiWindowFlags_NoDecoration |
        ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoBringToFrontOnFocus;

    // Subtle 1px outer frame border so the borderless window always has crisp visual separation
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(1.0f, 1.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
    if (ImGui::Begin("##TaskBaiRoot", nullptr, root_flags)) {
        DrawTitleBar(snap.get());
        DrawNavBar(snap.get());

        // Generous inner padding so text and tables never crowd the window border
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(18.0f, 14.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        ImGui::BeginChild("##ContentArea", ImVec2(0.0f, 0.0f), ImGuiChildFlags_AlwaysUseWindowPadding);
        switch (active_tab_) {
            case ActiveTab::Processes:   DrawProcessesTab(snap.get()); break;
            case ActiveTab::Performance: DrawPerformanceTab(snap.get()); break;
            case ActiveTab::Hardware:    DrawHardwareTab(snap.get()); break;
            case ActiveTab::Startup:     DrawStartupTab(); break;
            case ActiveTab::Inspector:   DrawInspectorTab(); break;
            case ActiveTab::Settings:    DrawSettingsTab(); break;
        }
        DrawAffinityModal();
        ImGui::EndChild();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(3);
    }
    ImGui::End();
    ImGui::PopStyleVar(2);

    ImGui::Render();
    dx11_.BeginFrame(clear_color_);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
}

void Application::DrawTitleBar(const SystemSnapshot* snap) {
    constexpr float kBarHeight = 42.0f;
    constexpr float pin_w = 58.0f;
    constexpr float theme_w = 64.0f;
    constexpr float btn_w = 34.0f;
    constexpr float btn_h = 26.0f;
    constexpr float gap = 5.0f;
    constexpr float right_pad = 12.0f;

    const UpdateSnapshot upd = updater_.Snapshot();
    const bool has_update = (upd.phase == UpdatePhase::UpdateAvailable);
    const float upd_w = has_update ? 96.0f : 0.0f;

    const float right_cluster_w =
        (has_update ? (upd_w + gap) : 0.0f) +
        pin_w + theme_w + btn_w * 3.0f + gap * 5.0f + right_pad + 8.0f;

    window_.SetTitleBarHeight(static_cast<int>(kBarHeight));
    window_.SetTitleBarButtonsWidth(static_cast<int>(right_cluster_w));

    ImVec4 bar_bg;
    if (theme_mode_ == ThemeMode::Light) {
        bar_bg = ImVec4(0.935f, 0.948f, 0.968f, 1.00f);
    } else if (theme_mode_ == ThemeMode::OledDark) {
        bar_bg = ImVec4(0.018f, 0.022f, 0.030f, 1.00f);
    } else {
        bar_bg = ImVec4(0.043f, 0.050f, 0.064f, 1.00f);
    }

    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, bar_bg);
    ImGui::BeginChild("##TitleBar", ImVec2(0.0f, kBarHeight), false, ImGuiWindowFlags_NoScrollbar);

    const float text_y = (kBarHeight - ImGui::GetTextLineHeight()) * 0.5f;
    const float btn_y = (kBarHeight - btn_h) * 0.5f;

    // Embedded TaskBai logo beside the TaskBai title
    float cur_x = 16.0f;
    if (ID3D11ShaderResourceView* logo = icon_cache_.AppLogoSrv(); logo != nullptr) {
        constexpr float logo_sz = 20.0f;
        ImGui::SetCursorPos(ImVec2(cur_x, (kBarHeight - logo_sz) * 0.5f));
        ImGui::Image(ToImGuiTex(logo), ImVec2(logo_sz, logo_sz));
        cur_x += logo_sz + 8.0f;
    }

    ImGui::SetCursorPos(ImVec2(cur_x, text_y));
    ImGui::TextUnformatted("TaskBai");
    ImGui::SameLine(0.0f, 6.0f);
    ImGui::TextDisabled("v%s", kVersionString);

    if (priv_status_.is_elevated) {
        ImGui::SameLine(0.0f, 10.0f);
        ImGui::TextColored(theme_mode_ == ThemeMode::Light ? ImVec4(0.00f, 0.42f, 0.78f, 1.0f) : ImVec4(0.45f, 0.80f, 0.98f, 1.0f), "Admin");
    }
    if (priv_status_.has_debug_privilege) {
        ImGui::SameLine(0.0f, 6.0f);
        ImGui::TextColored(theme_mode_ == ThemeMode::Light ? ImVec4(0.08f, 0.52f, 0.28f, 1.0f) : ImVec4(0.38f, 0.84f, 0.58f, 1.0f), "SeDebug");
    }
    if (launch_opts_.launched_via_ifeo) {
        ImGui::SameLine(0.0f, 6.0f);
        ImGui::TextColored(theme_mode_ == ThemeMode::Light ? ImVec4(0.72f, 0.45f, 0.00f, 1.0f) : ImVec4(0.95f, 0.78f, 0.35f, 1.0f), "IFEO");
    }

    const float win_w = ImGui::GetWindowWidth();
    const float start_x = win_w - ((has_update ? (upd_w + gap) : 0.0f) + pin_w + theme_w + btn_w * 3.0f + gap * 5.0f + right_pad);

    if (snap != nullptr) {
        char stats[128]{};
        std::snprintf(
            stats, sizeof(stats),
            "CPU %.1f%%   |   RAM %s / %s (%.0f%%)   |   %u procs",
            snap->total_cpu_percent,
            FormatBytes(snap->memory.used_phys_bytes).c_str(),
            FormatBytes(snap->memory.total_phys_bytes).c_str(),
            snap->memory.memory_load_percent,
            snap->total_processes
        );
        const float stats_w = ImGui::CalcTextSize(stats).x;
        const float cursor_after_badges = ImGui::GetCursorPosX() + 18.0f;
        if (cursor_after_badges + stats_w + 18.0f < start_x) {
            ImGui::SameLine(0.0f, 18.0f);
            ImGui::TextDisabled("%s", stats);
        }
    }

    ImGui::SetCursorPos(ImVec2(start_x, btn_y));

    if (has_update) {
        ImGui::PushStyleColor(ImGuiCol_Button, theme_mode_ == ThemeMode::Light ? ImVec4(0.00f, 0.47f, 0.83f, 0.18f) : ImVec4(0.12f, 0.38f, 0.30f, 1.0f));
        if (ImGui::Button("Update!", ImVec2(upd_w, btn_h))) {
            active_tab_ = ActiveTab::Settings;
            SyncPollingScope();
            ifeo_status_ = QueryIfeoStatus();
        }
        ImGui::PopStyleColor();
        ImGui::SameLine(0.0f, gap);
    }

    const bool pinned = window_.IsAlwaysOnTop();
    if (pinned) {
        ImGui::PushStyleColor(ImGuiCol_Button, theme_mode_ == ThemeMode::Light ? ImVec4(0.00f, 0.47f, 0.83f, 0.22f) : ImVec4(0.14f, 0.38f, 0.42f, 1.0f));
    }
    if (ImGui::Button(pinned ? "Pinned" : "Pin", ImVec2(pin_w, btn_h))) {
        window_.SetAlwaysOnTop(!pinned);
    }
    if (pinned) ImGui::PopStyleColor();

    ImGui::SameLine(0.0f, gap);
    if (ImGui::Button(ThemeModeShortLabel(theme_mode_), ImVec2(theme_w, btn_h))) {
        SetTheme(NextThemeMode(theme_mode_), true);
    }

    ImGui::SameLine(0.0f, gap * 2.0f);
    if (ImGui::Button("-", ImVec2(btn_w, btn_h))) window_.Minimize();
    ImGui::SameLine(0.0f, gap);
    if (ImGui::Button(window_.IsMaximized() ? "[]" : "+", ImVec2(btn_w, btn_h))) window_.ToggleMaximize();
    ImGui::SameLine(0.0f, gap);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.84f, 0.22f, 0.26f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.68f, 0.14f, 0.18f, 1.0f));
    if (ImGui::Button("X", ImVec2(btn_w, btn_h))) window_.Close();
    ImGui::PopStyleColor(2);

    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

void Application::DrawNavBar(const SystemSnapshot* snap) {
    constexpr float kNavHeight = 44.0f;
    constexpr float btn_h = 28.0f;
    const float btn_y = (kNavHeight - btn_h) * 0.5f;

    ImVec4 nav_bg;
    if (theme_mode_ == ThemeMode::Light) {
        nav_bg = ImVec4(0.968f, 0.975f, 0.985f, 1.00f);
    } else if (theme_mode_ == ThemeMode::OledDark) {
        nav_bg = ImVec4(0.028f, 0.033f, 0.043f, 1.00f);
    } else {
        nav_bg = ImVec4(0.068f, 0.078f, 0.098f, 1.00f);
    }

    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, nav_bg);
    ImGui::BeginChild("##NavBar", ImVec2(0.0f, kNavHeight), false, ImGuiWindowFlags_NoScrollbar);

    ImGui::SetCursorPos(ImVec2(16.0f, btn_y));
    auto draw_tab = [this, btn_h](const char* label, ActiveTab tab, float w) {
        const bool sel = (active_tab_ == tab);
        if (sel) {
            ImVec4 active_col;
            if (theme_mode_ == ThemeMode::Light) active_col = ImVec4(0.00f, 0.47f, 0.83f, 0.16f);
            else if (theme_mode_ == ThemeMode::OledDark) active_col = ImVec4(0.11f, 0.28f, 0.34f, 1.0f);
            else active_col = ImVec4(0.18f, 0.32f, 0.50f, 1.0f);
            ImGui::PushStyleColor(ImGuiCol_Button, active_col);
        } else {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        }
        if (ImGui::Button(label, ImVec2(w, btn_h))) {
            active_tab_ = tab;
            SyncPollingScope();
            if (tab == ActiveTab::Hardware && !hardware_loaded_) {
                hardware_profile_ = CollectHardwareProfile();
                hardware_loaded_ = true;
            } else if (tab == ActiveTab::Startup && !startup_loaded_) {
                startup_items_ = EnumerateStartupItems();
                startup_loaded_ = true;
            } else if (tab == ActiveTab::Settings) {
                ifeo_status_ = QueryIfeoStatus();
            }
        }
        ImGui::PopStyleColor();
        ImGui::SameLine(0.0f, 4.0f);
    };

    draw_tab("Processes", ActiveTab::Processes, 94.0f);
    draw_tab("Performance", ActiveTab::Performance, 104.0f);
    draw_tab("Hardware", ActiveTab::Hardware, 88.0f);
    draw_tab("Startup", ActiveTab::Startup, 78.0f);
    draw_tab("Inspector", ActiveTab::Inspector, 86.0f);
    draw_tab("Settings", ActiveTab::Settings, 80.0f);

    constexpr float pause_w = 68.0f;
    constexpr float rate_w = 42.0f;
    constexpr float gap = 4.0f;
    const float controls_w = pause_w + rate_w * 3.0f + gap * 4.0f + 16.0f;
    const float controls_x = ImGui::GetWindowWidth() - controls_w;

    if (snap != nullptr) {
        char counts[64]{};
        std::snprintf(counts, sizeof(counts), "%u threads   |   %u handles", snap->total_threads, snap->total_handles);
        const float counts_w = ImGui::CalcTextSize(counts).x;
        const float counts_x = controls_x - counts_w - 16.0f;
        if (counts_x > ImGui::GetCursorPosX() + 14.0f) {
            ImGui::SetCursorPos(ImVec2(counts_x, (kNavHeight - ImGui::GetTextLineHeight()) * 0.5f));
            ImGui::TextDisabled("%s", counts);
        }
    }

    ImGui::SetCursorPos(ImVec2(controls_x, btn_y));
    const bool paused = snapshot_engine_.IsPaused();
    if (paused) {
        ImGui::PushStyleColor(ImGuiCol_Button, theme_mode_ == ThemeMode::Light ? ImVec4(0.95f, 0.72f, 0.30f, 0.45f) : ImVec4(0.42f, 0.28f, 0.12f, 1.0f));
    }
    if (ImGui::Button(paused ? "Resume" : "Pause", ImVec2(pause_w, btn_h))) {
        snapshot_engine_.SetPaused(!paused);
    }
    if (paused) ImGui::PopStyleColor();

    ImGui::SameLine(0.0f, gap * 2.0f);
    const uint32_t cur_ms = snapshot_engine_.IntervalMs();
    for (auto [lbl, ms] : {std::pair{"0.5s", 500u}, std::pair{"1s", 1000u}, std::pair{"2s", 2000u}}) {
        if (cur_ms == ms) {
            ImGui::PushStyleColor(ImGuiCol_Button, theme_mode_ == ThemeMode::Light ? ImVec4(0.00f, 0.47f, 0.83f, 0.20f) : ImVec4(0.14f, 0.34f, 0.27f, 1.0f));
        }
        if (ImGui::Button(lbl, ImVec2(rate_w, btn_h))) {
            snapshot_engine_.SetIntervalMs(ms);
        }
        if (cur_ms == ms) ImGui::PopStyleColor();
        ImGui::SameLine(0.0f, gap);
    }

    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
    ImGui::Separator();
}

void Application::RebuildDisplayRows(const SystemSnapshot& snap) {
    display_rows_.clear();
    const std::string_view filter(filter_buf_);
    if (tree_view_ && filter.empty()) {
        display_rows_ = BuildProcessTreeRows(BuildNodeRefs(snap));
        cached_sequence_ = snap.sequence;
        rows_dirty_ = false;
        return;
    }

    std::vector<size_t> filtered;
    filtered.reserve(snap.processes.size());
    for (size_t i = 0; i < snap.processes.size(); ++i) {
        const ProcessEntry& p = snap.processes[i];
        if (!filter.empty() &&
            !ContainsIgnoreCaseAscii(p.name, filter) &&
            !ContainsIgnoreCaseAscii(std::to_string(p.pid), filter)) {
            continue;
        }
        filtered.push_back(i);
    }

    const auto& procs = snap.processes;
    std::stable_sort(filtered.begin(), filtered.end(), [&](size_t ai, size_t bi) {
        const ProcessEntry &a = procs[ai], &b = procs[bi];
        int cmp = 0;
        switch (sort_column_) {
            case ProcessSortColumn::Name:         cmp = a.name.compare(b.name); break;
            case ProcessSortColumn::Pid:          cmp = (a.pid < b.pid) ? -1 : (a.pid > b.pid ? 1 : 0); break;
            case ProcessSortColumn::Cpu:          cmp = (a.cpu_percent < b.cpu_percent) ? -1 : (a.cpu_percent > b.cpu_percent ? 1 : 0); break;
            case ProcessSortColumn::WorkingSet:   cmp = (a.working_set_bytes < b.working_set_bytes) ? -1 : (a.working_set_bytes > b.working_set_bytes ? 1 : 0); break;
            case ProcessSortColumn::PrivateBytes: cmp = (a.private_bytes < b.private_bytes) ? -1 : (a.private_bytes > b.private_bytes ? 1 : 0); break;
            case ProcessSortColumn::Threads:      cmp = (a.thread_count < b.thread_count) ? -1 : (a.thread_count > b.thread_count ? 1 : 0); break;
            case ProcessSortColumn::Handles:      cmp = (a.handle_count < b.handle_count) ? -1 : (a.handle_count > b.handle_count ? 1 : 0); break;
            case ProcessSortColumn::IoRead:       cmp = (a.io_read_bps < b.io_read_bps) ? -1 : (a.io_read_bps > b.io_read_bps ? 1 : 0); break;
            case ProcessSortColumn::IoWrite:      cmp = (a.io_write_bps < b.io_write_bps) ? -1 : (a.io_write_bps > b.io_write_bps ? 1 : 0); break;
        }
        return cmp == 0 ? (a.pid < b.pid) : (sort_ascending_ ? (cmp < 0) : (cmp > 0));
    });

    display_rows_.reserve(filtered.size());
    for (size_t idx : filtered) display_rows_.push_back(TreeDisplayRow{idx, 0});
    cached_sequence_ = snap.sequence;
    rows_dirty_ = false;
}

void Application::DrawProcessesTab(const SystemSnapshot* snap) {
    ImGui::SetNextItemWidth(270.0f);
    if (ImGui::InputTextWithHint("##Filter", "Search process name or PID...", filter_buf_, sizeof(filter_buf_))) {
        rows_dirty_ = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("Clear", ImVec2(60.0f, 0.0f)) && filter_buf_[0] != '\0') {
        filter_buf_[0] = '\0';
        rows_dirty_ = true;
    }
    ImGui::SameLine();
    if (tree_view_) {
        ImGui::PushStyleColor(ImGuiCol_Button, theme_mode_ == ThemeMode::Light ? ImVec4(0.00f, 0.47f, 0.83f, 0.20f) : ImVec4(0.12f, 0.34f, 0.40f, 1.0f));
    }
    if (ImGui::Button(tree_view_ ? "Tree View" : "Flat View", ImVec2(90.0f, 0.0f))) {
        tree_view_ = !tree_view_;
        rows_dirty_ = true;
    }
    if (tree_view_) ImGui::PopStyleColor();

    if (snap == nullptr) {
        ImGui::Spacing();
        ImGui::TextDisabled("Collecting initial system snapshot...");
        return;
    }

    if (!status_message_.empty()) {
        ImGui::SameLine(0.0f, 14.0f);
        ImGui::TextColored(
            status_ok_
                ? (theme_mode_ == ThemeMode::Light ? ImVec4(0.08f, 0.52f, 0.28f, 1.0f) : ImVec4(0.38f, 0.84f, 0.58f, 1.0f))
                : ImVec4(0.88f, 0.25f, 0.22f, 1.0f),
            "%s", status_message_.c_str()
        );
    }

    char count_buf[48]{};
    std::snprintf(count_buf, sizeof(count_buf), "%zu / %u processes", display_rows_.size(), snap->total_processes);
    const float count_w = ImGui::CalcTextSize(count_buf).x;
    const float right_x = ImGui::GetWindowContentRegionMax().x - count_w;
    if (right_x > ImGui::GetCursorPosX() + 12.0f) {
        ImGui::SameLine();
        ImGui::SetCursorPosX(right_x);
        ImGui::TextDisabled("%s", count_buf);
    }

    ImGui::Spacing();
    if (rows_dirty_ || cached_sequence_ != snap->sequence) RebuildDisplayRows(*snap);

    ImGuiTableFlags tf =
        ImGuiTableFlags_Resizable |
        ImGuiTableFlags_RowBg |
        ImGuiTableFlags_BordersOuter |
        ImGuiTableFlags_BordersInnerV |
        ImGuiTableFlags_ScrollY |
        ImGuiTableFlags_SizingFixedFit;
    if (!tree_view_ || filter_buf_[0] != '\0') tf |= ImGuiTableFlags_Sortable;

    if (ImGui::BeginTable("##ProcessTable", 9, tf, ImVec2(0.0f, ImGui::GetContentRegionAvail().y - 44.0f))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 0.0f, static_cast<ImGuiID>(ProcessSortColumn::Name));
        ImGui::TableSetupColumn("PID", ImGuiTableColumnFlags_WidthFixed, 68.0f, static_cast<ImGuiID>(ProcessSortColumn::Pid));
        ImGui::TableSetupColumn("CPU", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_DefaultSort | ImGuiTableColumnFlags_PreferSortDescending, 76.0f, static_cast<ImGuiID>(ProcessSortColumn::Cpu));
        ImGui::TableSetupColumn("Memory", ImGuiTableColumnFlags_WidthFixed, 98.0f, static_cast<ImGuiID>(ProcessSortColumn::WorkingSet));
        ImGui::TableSetupColumn("Private", ImGuiTableColumnFlags_WidthFixed, 92.0f, static_cast<ImGuiID>(ProcessSortColumn::PrivateBytes));
        ImGui::TableSetupColumn("Threads", ImGuiTableColumnFlags_WidthFixed, 70.0f, static_cast<ImGuiID>(ProcessSortColumn::Threads));
        ImGui::TableSetupColumn("Handles", ImGuiTableColumnFlags_WidthFixed, 74.0f, static_cast<ImGuiID>(ProcessSortColumn::Handles));
        ImGui::TableSetupColumn("Read/s", ImGuiTableColumnFlags_WidthFixed, 88.0f, static_cast<ImGuiID>(ProcessSortColumn::IoRead));
        ImGui::TableSetupColumn("Write/s", ImGuiTableColumnFlags_WidthFixed, 88.0f, static_cast<ImGuiID>(ProcessSortColumn::IoWrite));
        ImGui::TableHeadersRow();

        if (ImGuiTableSortSpecs* ss = ImGui::TableGetSortSpecs(); ss && ss->SpecsDirty && ss->SpecsCount > 0) {
            sort_column_ = static_cast<ProcessSortColumn>(ss->Specs[0].ColumnUserID);
            sort_ascending_ = (ss->Specs[0].SortDirection == ImGuiSortDirection_Ascending);
            ss->SpecsDirty = false;
            RebuildDisplayRows(*snap);
        }

        const double total_phys = snap->memory.total_phys_bytes > 0
            ? static_cast<double>(snap->memory.total_phys_bytes)
            : 1.0;

        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(display_rows_.size()));
        while (clipper.Step()) {
            for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
                const TreeDisplayRow& disp = display_rows_[static_cast<size_t>(row)];
                const ProcessEntry& p = snap->processes[disp.original_index];
                ImGui::TableNextRow(ImGuiTableRowFlags_None, 24.0f);
                ImGui::TableNextColumn();

                ImGui::PushID(static_cast<int>(p.pid));
                const bool selected = (has_selection_ && selected_pid_ == p.pid);

                // Full-row selectable behind the icon + process name
                const ImVec2 cell_start = ImGui::GetCursorPos();
                if (ImGui::Selectable("##row", selected, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap, ImVec2(0.0f, 18.0f))) {
                    selected_pid_ = p.pid;
                    has_selection_ = true;
                }

                if (ImGui::BeginPopupContextItem("ProcCtx")) {
                    selected_pid_ = p.pid;
                    has_selection_ = true;
                    if (ImGui::MenuItem("Inspect Process")) {
                        inspector_.RequestInspect(p.pid);
                        active_tab_ = ActiveTab::Inspector;
                        SyncPollingScope();
                    }
                    ImGui::Separator();
                    if (ImGui::MenuItem("Open File Location")) SetStatusBanner(OpenTargetFileLocation(p.pid));
                    if (ImGui::MenuItem("Copy Full Path")) {
                        std::string path;
                        if (QueryTargetImagePath(p.pid, path)) {
                            ImGui::SetClipboardText(path.c_str());
                            SetStatusBanner({true, "Copied image path."});
                        } else SetStatusBanner({false, "Unable to query path."});
                    }
                    if (ImGui::MenuItem("Copy Command Line")) {
                        std::string cmd;
                        if (QueryTargetCommandLine(p.pid, cmd)) {
                            ImGui::SetClipboardText(cmd.c_str());
                            SetStatusBanner({true, "Copied command line."});
                        } else SetStatusBanner({false, "Unable to read command line."});
                    }
                    if (ImGui::MenuItem("Restart Process")) {
                        SetStatusBanner(RestartTargetProcess(p.pid));
                        snapshot_engine_.RequestImmediateRefresh();
                    }
                    ImGui::Separator();
                    if (ImGui::MenuItem("Enable Efficiency Mode (EcoQoS)")) SetStatusBanner(SetTargetEfficiencyMode(p.pid, true));
                    if (ImGui::MenuItem("Disable Efficiency Mode")) SetStatusBanner(SetTargetEfficiencyMode(p.pid, false));
                    if (ImGui::MenuItem("Suspend")) SetStatusBanner(SuspendTargetProcess(p.pid));
                    if (ImGui::MenuItem("Resume")) SetStatusBanner(ResumeTargetProcess(p.pid));
                    if (ImGui::BeginMenu("Set Priority")) {
                        uint32_t cur = 0;
                        const bool hp = QueryTargetPriority(p.pid, cur);
                        for (const auto& opt : kPriorityOptions) {
                            if (ImGui::MenuItem(opt.label, nullptr, hp && cur == opt.value)) {
                                SetStatusBanner(SetTargetPriority(p.pid, opt.value));
                            }
                        }
                        ImGui::EndMenu();
                    }
                    if (ImGui::MenuItem("Set CPU Affinity...")) OpenAffinityDialog(p.pid, p.name);
                    ImGui::Separator();
                    if (ImGui::MenuItem("Terminate Process")) {
                        SetStatusBanner(TerminateTargetProcess(p.pid));
                        snapshot_engine_.RequestImmediateRefresh();
                    }
                    if (ImGui::MenuItem("End Process Tree")) {
                        SetStatusBanner(TerminateTargetProcessTree(BuildNodeRefs(*snap), p.pid));
                        snapshot_engine_.RequestImmediateRefresh();
                    }
                    ImGui::EndPopup();
                }

                // Draw Windows 10-style 16x16 process icon + name cleanly aligned
                const float indent = static_cast<float>(disp.depth) * 14.0f;
                ImGui::SetCursorPos(ImVec2(cell_start.x + indent, cell_start.y + 1.0f));
                if (ID3D11ShaderResourceView* icon_srv = icon_cache_.GetProcessIcon(p.pid, p.create_time); icon_srv != nullptr) {
                    ImGui::Image(ToImGuiTex(icon_srv), ImVec2(16.0f, 16.0f));
                    ImGui::SameLine(0.0f, 7.0f);
                }
                ImGui::SetCursorPosY(cell_start.y);
                ImGui::TextUnformatted(p.name.c_str());
                ImGui::PopID();

                char num[32]{};
                ImGui::TableNextColumn();
                std::snprintf(num, sizeof(num), "%u", p.pid);
                RightAlignedText(num);

                // CPU column with Windows 10-style subtle heat tint
                ImGui::TableNextColumn();
                if (const ImU32 bg = HeatCellBgColor(theme_mode_, p.cpu_percent / 35.0); bg != 0) {
                    ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, bg);
                }
                std::snprintf(num, sizeof(num), "%.1f%%", p.cpu_percent);
                if (p.cpu_percent >= 25.0) {
                    RightAlignedTextColored(theme_mode_ == ThemeMode::Light ? ImVec4(0.75f, 0.16f, 0.12f, 1.0f) : ImVec4(0.98f, 0.50f, 0.38f, 1.0f), num);
                } else {
                    RightAlignedText(num);
                }

                // Memory column with Windows 10-style subtle heat tint
                ImGui::TableNextColumn();
                const double mem_ratio = (static_cast<double>(p.working_set_bytes) / total_phys) * 4.0;
                if (const ImU32 bg = HeatCellBgColor(theme_mode_, mem_ratio); bg != 0) {
                    ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, bg);
                }
                RightAlignedText(FormatBytes(p.working_set_bytes).c_str());

                ImGui::TableNextColumn();
                RightAlignedText(FormatBytes(p.private_bytes).c_str());

                ImGui::TableNextColumn();
                std::snprintf(num, sizeof(num), "%u", p.thread_count);
                RightAlignedText(num);

                ImGui::TableNextColumn();
                std::snprintf(num, sizeof(num), "%u", p.handle_count);
                RightAlignedText(num);

                ImGui::TableNextColumn();
                RightAlignedText(FormatBytesPerSec(p.io_read_bps).c_str());

                ImGui::TableNextColumn();
                RightAlignedText(FormatBytesPerSec(p.io_write_bps).c_str());
            }
        }
        ImGui::EndTable();
    }

    ImGui::Spacing();
    if (has_selection_) {
        const ProcessEntry* sel = nullptr;
        for (const auto& p : snap->processes) {
            if (p.pid == selected_pid_) { sel = &p; break; }
        }
        if (sel != nullptr) {
            ImGui::AlignTextToFramePadding();
            ImGui::Text("%s", sel->name.c_str());
            ImGui::SameLine(0.0f, 6.0f);
            ImGui::TextDisabled("(PID %u)", sel->pid);

            constexpr float gap = 6.0f;
            const float btns_w = 72.0f + 72.0f + 72.0f + 72.0f + 72.0f + 86.0f + 80.0f + gap * 6.0f;
            const float btns_x = ImGui::GetWindowContentRegionMax().x - btns_w;
            if (btns_x > ImGui::GetCursorPosX() + 10.0f) {
                ImGui::SameLine();
                ImGui::SetCursorPosX(btns_x);
            } else {
                ImGui::SameLine(0.0f, 12.0f);
            }

            if (ImGui::Button("Inspect", ImVec2(72.0f, 26.0f))) {
                inspector_.RequestInspect(sel->pid);
                active_tab_ = ActiveTab::Inspector;
                SyncPollingScope();
            }
            ImGui::SameLine(0.0f, gap);
            if (ImGui::Button("EcoQoS", ImVec2(72.0f, 26.0f))) SetStatusBanner(SetTargetEfficiencyMode(sel->pid, true));
            ImGui::SameLine(0.0f, gap);
            if (ImGui::Button("Suspend", ImVec2(72.0f, 26.0f))) SetStatusBanner(SuspendTargetProcess(sel->pid));
            ImGui::SameLine(0.0f, gap);
            if (ImGui::Button("Resume", ImVec2(72.0f, 26.0f))) SetStatusBanner(ResumeTargetProcess(sel->pid));
            ImGui::SameLine(0.0f, gap);
            if (ImGui::Button("Affinity", ImVec2(72.0f, 26.0f))) OpenAffinityDialog(sel->pid, sel->name);
            ImGui::SameLine(0.0f, gap);

            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.76f, 0.20f, 0.22f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.86f, 0.26f, 0.28f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
            if (ImGui::Button("End Task", ImVec2(86.0f, 26.0f))) {
                SetStatusBanner(TerminateTargetProcess(sel->pid));
                snapshot_engine_.RequestImmediateRefresh();
            }
            ImGui::SameLine(0.0f, gap);
            if (ImGui::Button("End Tree", ImVec2(80.0f, 26.0f))) {
                SetStatusBanner(TerminateTargetProcessTree(BuildNodeRefs(*snap), sel->pid));
                snapshot_engine_.RequestImmediateRefresh();
            }
            ImGui::PopStyleColor(3);
        } else {
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("Selected PID %u has exited.", selected_pid_);
        }
    } else {
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("Select or right-click a process for End Task, End Tree, EcoQoS, Priority, Affinity, and Inspector.");
    }
}

void Application::DrawPerformanceTab(const SystemSnapshot* snap) {
    if (snap == nullptr) {
        ImGui::TextDisabled("Waiting for first performance snapshot...");
        return;
    }

    const ImVec4 accent = (theme_mode_ == ThemeMode::Light)
        ? ImVec4(0.00f, 0.45f, 0.80f, 1.0f)
        : (theme_mode_ == ThemeMode::OledDark ? ImVec4(0.28f, 0.86f, 0.94f, 1.0f) : ImVec4(0.42f, 0.78f, 0.98f, 1.0f));

    // CPU Card
    ImGui::BeginChild("##PerfCpuCard", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::TextColored(accent, "CPU");
    ImGui::SameLine(0.0f, 12.0f);
    ImGui::Text("%.1f%%", smooth_cpu_);
    ImGui::SameLine(0.0f, 12.0f);
    if (snap->cpu_current_mhz > 0) {
        ImGui::TextDisabled("%zu threads   |   %u MHz", snap->core_cpu_percent.size(), snap->cpu_current_mhz);
    } else {
        ImGui::TextDisabled("%zu threads", snap->core_cpu_percent.size());
    }
    if (!snap->cpu_history.empty()) {
        ImGui::PlotLines("##CpuHist", snap->cpu_history.data(), static_cast<int>(snap->cpu_history.size()), 0, nullptr, 0.0f, 100.0f, ImVec2(-1.0f, 74.0f));
    }
    if (!smooth_cores_.empty()) {
        const int cols = std::min<int>(4, static_cast<int>(smooth_cores_.size()));
        if (ImGui::BeginTable("##CoreGrid", cols, ImGuiTableFlags_SizingStretchSame)) {
            for (size_t i = 0; i < smooth_cores_.size(); ++i) {
                ImGui::TableNextColumn();
                char lbl[48]{};
                std::snprintf(lbl, sizeof(lbl), "Core %zu  %.0f%%", i, smooth_cores_[i]);
                ImGui::ProgressBar(std::clamp(smooth_cores_[i] / 100.0f, 0.0f, 1.0f), ImVec2(-1.0f, 18.0f), lbl);
            }
            ImGui::EndTable();
        }
    }
    ImGui::EndChild();

    ImGui::Spacing();

    // Memory Card
    ImGui::BeginChild("##PerfRamCard", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::TextColored(accent, "Memory");
    ImGui::SameLine(0.0f, 12.0f);
    ImGui::Text("%s / %s (%.1f%%)",
                FormatBytes(snap->memory.used_phys_bytes).c_str(),
                FormatBytes(snap->memory.total_phys_bytes).c_str(),
                smooth_ram_);
    ImGui::SameLine(0.0f, 12.0f);
    ImGui::TextDisabled("Commit %s / %s",
                        FormatBytes(snap->memory.used_commit_bytes).c_str(),
                        FormatBytes(snap->memory.total_commit_bytes).c_str());
    ImGui::ProgressBar(std::clamp(smooth_ram_ / 100.0f, 0.0f, 1.0f), ImVec2(-1.0f, 18.0f));
    if (!snap->ram_history.empty()) {
        ImGui::PlotLines("##RamHist", snap->ram_history.data(), static_cast<int>(snap->ram_history.size()), 0, nullptr, 0.0f, 100.0f, ImVec2(-1.0f, 66.0f));
    }
    ImGui::EndChild();

    ImGui::Spacing();

    // GPU Card
    ImGui::BeginChild("##PerfGpuCard", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
    if (snap->gpu.available) {
        ImGui::TextColored(accent, "Graphics");
        ImGui::SameLine(0.0f, 12.0f);
        ImGui::Text("%s", snap->gpu.adapter_name.c_str());
        ImGui::SameLine(0.0f, 12.0f);
        ImGui::TextDisabled("Load %.1f%%", smooth_gpu_);

        if (snap->gpu.has_sensors) {
            const std::string sensor_line = FormatGpuSensorLine(snap->gpu);
            if (!sensor_line.empty()) {
                ImGui::SameLine(0.0f, 14.0f);
                ImGui::TextColored(theme_mode_ == ThemeMode::Light ? ImVec4(0.08f, 0.52f, 0.28f, 1.0f) : ImVec4(0.38f, 0.84f, 0.62f, 1.0f), "%s", sensor_line.c_str());
            }
        }
        if (!snap->gpu_history.empty()) {
            ImGui::PlotLines("##GpuHist", snap->gpu_history.data(), static_cast<int>(snap->gpu_history.size()), 0, nullptr, 0.0f, 100.0f, ImVec2(-1.0f, 66.0f));
        }

        ImGui::Text("Dedicated VRAM: %s / %s (%.1f%%)",
                    FormatBytes(snap->gpu.vram_used_bytes).c_str(),
                    FormatBytes(snap->gpu.vram_dedicated_bytes).c_str(),
                    smooth_vram_);
        ImGui::SameLine(0.0f, 14.0f);
        ImGui::TextDisabled("Shared %s / %s",
                            FormatBytes(snap->gpu.shared_used_bytes).c_str(),
                            FormatBytes(snap->gpu.shared_total_bytes).c_str());
        ImGui::ProgressBar(std::clamp(smooth_vram_ / 100.0f, 0.0f, 1.0f), ImVec2(-1.0f, 18.0f));
    } else {
        ImGui::TextColored(accent, "Graphics");
        ImGui::SameLine(0.0f, 12.0f);
        ImGui::TextDisabled("No hardware DXGI GPU adapter detected.");
    }
    ImGui::EndChild();
}

void Application::DrawHardwareTab(const SystemSnapshot* snap) {
    if (!hardware_loaded_) {
        hardware_profile_ = CollectHardwareProfile();
        hardware_loaded_ = true;
    }

    const ImVec4 accent = (theme_mode_ == ThemeMode::Light)
        ? ImVec4(0.00f, 0.45f, 0.80f, 1.0f)
        : (theme_mode_ == ThemeMode::OledDark ? ImVec4(0.28f, 0.86f, 0.94f, 1.0f) : ImVec4(0.42f, 0.78f, 0.98f, 1.0f));

    ImGui::AlignTextToFramePadding();
    ImGui::Text("System Hardware");
    const float btn_w = 104.0f;
    ImGui::SameLine();
    ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - btn_w);
    if (ImGui::Button("Refresh", ImVec2(btn_w, 26.0f))) {
        hardware_profile_ = CollectHardwareProfile();
    }
    ImGui::Spacing();

    const float half_w = (ImGui::GetContentRegionAvail().x - 12.0f) * 0.5f;

    ImGui::BeginChild("##HwCpuCard", ImVec2(half_w, 212.0f), ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::TextColored(accent, "Processor");
    ImGui::Separator();
    if (ImGui::BeginTable("##CpuKv", 2, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Key", ImGuiTableColumnFlags_WidthFixed, 114.0f);
        ImGui::TableSetupColumn("Val", ImGuiTableColumnFlags_WidthStretch);
        const auto& cpu = hardware_profile_.cpu;
        const uint32_t cur_mhz = (snap != nullptr && snap->cpu_current_mhz > 0) ? snap->cpu_current_mhz : cpu.current_clock_mhz;
        DrawKeyValueRow("Model", cpu.brand.empty() ? "Unknown" : cpu.brand);
        DrawKeyValueRow("Vendor", cpu.vendor);
        DrawKeyValueRow("Cores / Threads", std::to_string(cpu.physical_cores) + " Cores / " + std::to_string(cpu.logical_threads) + " Threads");
        DrawKeyValueRow("Clock Speed", "Base " + std::to_string(cpu.max_clock_mhz) + " MHz   |   Current " + std::to_string(cur_mhz) + " MHz");
        DrawKeyValueRow("Cache", "L1 " + std::to_string(cpu.l1_cache_kb) + " KB   |   L2 " + std::to_string(cpu.l2_cache_kb) + " KB   |   L3 " + std::to_string(cpu.l3_cache_kb) + " KB");
        DrawKeyValueRow("Instructions", cpu.instruction_sets.empty() ? "Standard x64" : cpu.instruction_sets);
        ImGui::EndTable();
    }
    ImGui::EndChild();

    ImGui::SameLine(0.0f, 12.0f);

    ImGui::BeginChild("##HwGpuCard", ImVec2(0.0f, 212.0f), ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::TextColored(accent, "Graphics");
    ImGui::Separator();
    if (hardware_profile_.gpus.empty()) {
        ImGui::TextDisabled("No hardware GPU adapter enumerated.");
    } else if (ImGui::BeginTable("##GpuKv", 2, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Key", ImGuiTableColumnFlags_WidthFixed, 114.0f);
        ImGui::TableSetupColumn("Val", ImGuiTableColumnFlags_WidthStretch);
        const auto& g = hardware_profile_.gpus[0];
        char pci[64]{};
        std::snprintf(pci, sizeof(pci), "VEN_%04X & DEV_%04X (Rev %02X)", g.vendor_id, g.device_id, g.revision);
        DrawKeyValueRow("Adapter", g.name);
        DrawKeyValueRow("PCI ID", pci);
        DrawKeyValueRow("Driver", g.driver_version);
        DrawKeyValueRow("Memory", "Dedicated " + FormatBytes(g.dedicated_vram_bytes) + "   |   Shared " + FormatBytes(g.shared_vram_bytes));
        if (snap != nullptr && snap->gpu.available && snap->gpu.has_sensors) {
            const std::string sens = FormatGpuSensorLine(snap->gpu);
            DrawKeyValueRow("Live Sensors", sens.empty() ? "Unavailable" : sens);
        } else {
            DrawKeyValueRow("Live Sensors", "Unavailable on this adapter");
        }
        ImGui::EndTable();
    }
    ImGui::EndChild();

    ImGui::Spacing();

    const auto& sb = hardware_profile_.smbios;
    ImGui::BeginChild("##HwBoardCard", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::TextColored(accent, "Motherboard & BIOS");
    ImGui::Separator();
    if (ImGui::BeginTable("##BoardKv", 2, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Key", ImGuiTableColumnFlags_WidthFixed, 126.0f);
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
    ImGui::EndChild();

    ImGui::Spacing();

    ImGui::BeginChild("##HwRamCard", ImVec2(half_w, 0.0f), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::TextColored(accent, "Memory (%u / %u Slots)", sb.populated_memory_slots, sb.total_memory_slots);
    ImGui::Separator();
    if (sb.memory_sticks.empty()) {
        ImGui::TextDisabled("No SMBIOS memory device records exposed.");
    } else if (ImGui::BeginTable("##RamSticks", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Slot", ImGuiTableColumnFlags_WidthFixed, 76.0f);
        ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, 54.0f);
        ImGui::TableSetupColumn("Size", ImGuiTableColumnFlags_WidthFixed, 74.0f);
        ImGui::TableSetupColumn("Speed / Module", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableHeadersRow();
        for (const auto& st : sb.memory_sticks) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn(); ImGui::TextUnformatted(st.locator.empty() ? "DIMM" : st.locator.c_str());
            ImGui::TableNextColumn(); ImGui::TextUnformatted(st.memory_type.c_str());
            ImGui::TableNextColumn();
            char sz_buf[32]{};
            std::snprintf(sz_buf, sizeof(sz_buf), "%llu MB", static_cast<unsigned long long>(st.size_mb));
            RightAlignedText(sz_buf);
            ImGui::TableNextColumn();
            ImGui::Text("%u MT/s  %s %s", st.speed_mts, st.manufacturer.c_str(), st.part_number.c_str());
        }
        ImGui::EndTable();
    }
    ImGui::EndChild();

    ImGui::SameLine(0.0f, 12.0f);

    ImGui::BeginChild("##HwDiskCard", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::TextColored(accent, "Storage Drives");
    ImGui::Separator();
    if (hardware_profile_.drives.empty()) {
        ImGui::TextDisabled("No physical drives enumerated.");
    } else if (ImGui::BeginTable("##DrivesTable", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Model", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Bus", ImGuiTableColumnFlags_WidthFixed, 52.0f);
        ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, 46.0f);
        ImGui::TableSetupColumn("Capacity", ImGuiTableColumnFlags_WidthFixed, 84.0f);
        ImGui::TableHeadersRow();
        for (const auto& d : hardware_profile_.drives) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn(); ImGui::Text("#%u  %s", d.index, d.model.c_str());
            ImGui::TableNextColumn(); ImGui::TextUnformatted(d.bus_type.c_str());
            ImGui::TableNextColumn(); ImGui::TextUnformatted(d.media_type.c_str());
            ImGui::TableNextColumn(); RightAlignedText(FormatBytes(d.capacity_bytes).c_str());
        }
        ImGui::EndTable();
    }
    ImGui::EndChild();
}

void Application::DrawStartupTab() {
    if (!startup_loaded_) {
        startup_items_ = EnumerateStartupItems();
        startup_loaded_ = true;
    }

    ImGui::AlignTextToFramePadding();
    ImGui::Text("Startup Applications");
    ImGui::SameLine(0.0f, 10.0f);
    ImGui::TextDisabled("%zu entries", startup_items_.size());

    if (!startup_message_.empty()) {
        ImGui::SameLine(0.0f, 14.0f);
        ImGui::TextColored(
            startup_ok_
                ? (theme_mode_ == ThemeMode::Light ? ImVec4(0.08f, 0.52f, 0.28f, 1.0f) : ImVec4(0.38f, 0.84f, 0.58f, 1.0f))
                : ImVec4(0.88f, 0.25f, 0.22f, 1.0f),
            "%s", startup_message_.c_str()
        );
    }

    const float btn_w = 104.0f;
    ImGui::SameLine();
    ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - btn_w);
    if (ImGui::Button("Refresh", ImVec2(btn_w, 26.0f))) {
        startup_items_ = EnumerateStartupItems();
    }

    ImGui::Spacing();
    // Separate unmistakable Status badge column + explicit Action verb button column
    if (ImGui::BeginTable("##StartupTable", 5, ImGuiTableFlags_Resizable | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY, ImVec2(0.0f, 0.0f))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Application", ImGuiTableColumnFlags_WidthFixed, 210.0f);
        ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthFixed, 96.0f);
        ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthFixed, 92.0f);
        ImGui::TableSetupColumn("Location", ImGuiTableColumnFlags_WidthFixed, 108.0f);
        ImGui::TableSetupColumn("Command / Path", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableHeadersRow();

        for (size_t i = 0; i < startup_items_.size(); ++i) {
            StartupItem& item = startup_items_[i];
            ImGui::TableNextRow(ImGuiTableRowFlags_None, 28.0f);

            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(item.name.c_str());

            // Crystal-clear Status indicator (text badge, not a button)
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            if (item.enabled) {
                ImGui::TextColored(
                    theme_mode_ == ThemeMode::Light ? ImVec4(0.06f, 0.50f, 0.24f, 1.0f) : ImVec4(0.32f, 0.86f, 0.54f, 1.0f),
                    "[ON] Enabled"
                );
            } else {
                ImGui::TextColored(
                    theme_mode_ == ThemeMode::Light ? ImVec4(0.68f, 0.22f, 0.20f, 1.0f) : ImVec4(0.76f, 0.44f, 0.42f, 1.0f),
                    "[OFF] Disabled"
                );
            }

            // Explicit Action button ("Disable" when ON, "Enable" when OFF)
            ImGui::TableNextColumn();
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::Button(item.enabled ? "Disable" : "Enable", ImVec2(76.0f, 24.0f))) {
                const bool target = !item.enabled;
                const ActionResult res = SetStartupItemEnabled(item, target);
                startup_ok_ = res.ok;
                startup_message_ = res.message;
                if (res.ok) item.enabled = target;
            }
            ImGui::PopID();

            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("%s", StartupSourceLabel(item.source));

            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(item.command.c_str());
        }
        ImGui::EndTable();
    }
}

void Application::DrawInspectorTab() {
    const std::shared_ptr<const ProcessInspection> info = inspector_.LatestInspection();

    if (has_selection_) {
        if (ImGui::Button("Inspect Selected PID", ImVec2(156.0f, 26.0f))) {
            inspector_.RequestInspect(selected_pid_);
        }
        ImGui::SameLine();
    }
    if (info != nullptr) {
        if (ImGui::Button("Refresh", ImVec2(82.0f, 26.0f))) {
            inspector_.RequestInspect(info->pid);
        }
        ImGui::SameLine();
    }
    if (inspector_.IsBusy()) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(ImVec4(0.95f, 0.72f, 0.25f, 1.0f), "Inspecting...");
    }

    if (info == nullptr) {
        ImGui::Spacing();
        ImGui::TextDisabled("Select a process on the Processes tab and click Inspect.");
        return;
    }

    ImGui::Spacing();
    ImGui::BeginChild("##InspectSummary", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
    if (ImGui::BeginTable("##InspectKv", 2, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Key", ImGuiTableColumnFlags_WidthFixed, 122.0f);
        ImGui::TableSetupColumn("Val", ImGuiTableColumnFlags_WidthStretch);
        char overview[128]{};
        std::snprintf(overview, sizeof(overview), "PID %u   |   Priority: %s   |   Modules: %zu   |   Handles: %u",
                      info->pid, info->priority_name.c_str(), info->modules.size(), info->total_handles_seen);
        DrawKeyValueRow("Process", overview);
        DrawKeyValueRow("Image Path", info->image_path);
        DrawKeyValueRow("Command Line", info->command_line);
        ImGui::EndTable();
    }
    if (!info->access_note.empty()) {
        ImGui::TextColored(ImVec4(0.90f, 0.58f, 0.16f, 1.0f), "%s", info->access_note.c_str());
    }
    ImGui::EndChild();

    ImGui::Spacing();
    ImGui::SetNextItemWidth(260.0f);
    ImGui::InputTextWithHint("##InspectFilter", "Filter modules or handles...", inspect_filter_buf_, sizeof(inspect_filter_buf_));
    const std::string_view filter(inspect_filter_buf_);

    ImGui::Spacing();
    if (ImGui::BeginTabBar("##InspectSubTabs")) {
        if (ImGui::BeginTabItem("Loaded Modules")) {
            if (ImGui::BeginTable("##ModulesTable", 4, ImGuiTableFlags_Resizable | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY, ImVec2(0.0f, 0.0f))) {
                ImGui::TableSetupScrollFreeze(0, 1);
                ImGui::TableSetupColumn("Module", ImGuiTableColumnFlags_WidthFixed, 190.0f);
                ImGui::TableSetupColumn("Base Address", ImGuiTableColumnFlags_WidthFixed, 148.0f);
                ImGui::TableSetupColumn("Size", ImGuiTableColumnFlags_WidthFixed, 88.0f);
                ImGui::TableSetupColumn("Path", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableHeadersRow();
                for (const auto& m : info->modules) {
                    if (!filter.empty() && !ContainsIgnoreCaseAscii(m.name, filter) && !ContainsIgnoreCaseAscii(m.path, filter)) continue;
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn(); ImGui::TextUnformatted(m.name.c_str());
                    ImGui::TableNextColumn();
                    char addr[32]{};
                    std::snprintf(addr, sizeof(addr), "0x%016llX", static_cast<unsigned long long>(m.base_address));
                    RightAlignedText(addr);
                    ImGui::TableNextColumn(); RightAlignedText(FormatBytes(m.size_bytes).c_str());
                    ImGui::TableNextColumn(); ImGui::TextUnformatted(m.path.c_str());
                }
                ImGui::EndTable();
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Open Handles")) {
            if (info->handles_truncated) {
                ImGui::TextDisabled("Showing first %zu of %u handles.", info->handles.size(), info->total_handles_seen);
            }
            if (ImGui::BeginTable("##HandlesTable", 4, ImGuiTableFlags_Resizable | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY, ImVec2(0.0f, 0.0f))) {
                ImGui::TableSetupScrollFreeze(0, 1);
                ImGui::TableSetupColumn("Handle", ImGuiTableColumnFlags_WidthFixed, 88.0f);
                ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, 140.0f);
                ImGui::TableSetupColumn("Access", ImGuiTableColumnFlags_WidthFixed, 96.0f);
                ImGui::TableSetupColumn("Object Name", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableHeadersRow();
                for (const auto& h : info->handles) {
                    if (!filter.empty() && !ContainsIgnoreCaseAscii(h.type_name, filter) && !ContainsIgnoreCaseAscii(h.object_name, filter)) continue;
                    ImGui::TableNextRow();
                    char hex[32]{};
                    ImGui::TableNextColumn();
                    std::snprintf(hex, sizeof(hex), "0x%llX", static_cast<unsigned long long>(h.handle_value));
                    RightAlignedText(hex);
                    ImGui::TableNextColumn(); ImGui::TextUnformatted(h.type_name.c_str());
                    ImGui::TableNextColumn();
                    std::snprintf(hex, sizeof(hex), "0x%08X", h.granted_access);
                    RightAlignedText(hex);
                    ImGui::TableNextColumn(); ImGui::TextUnformatted(h.object_name.c_str());
                }
                ImGui::EndTable();
            }
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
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

void Application::DrawSettingsTab() {
    const ImVec4 accent = (theme_mode_ == ThemeMode::Light)
        ? ImVec4(0.00f, 0.45f, 0.80f, 1.0f)
        : (theme_mode_ == ThemeMode::OledDark ? ImVec4(0.28f, 0.86f, 0.94f, 1.0f) : ImVec4(0.42f, 0.78f, 0.98f, 1.0f));

    // Appearance Card
    ImGui::BeginChild("##SetAppearance", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::TextColored(accent, "Appearance");
    ImGui::Separator();
    if (ImGui::RadioButton("Light", theme_mode_ == ThemeMode::Light)) SetTheme(ThemeMode::Light, true);
    ImGui::SameLine(0.0f, 24.0f);
    if (ImGui::RadioButton("Slate Dark", theme_mode_ == ThemeMode::Slate)) SetTheme(ThemeMode::Slate, true);
    ImGui::SameLine(0.0f, 24.0f);
    if (ImGui::RadioButton("OLED Dark (True Black)", theme_mode_ == ThemeMode::OledDark)) SetTheme(ThemeMode::OledDark, true);
    ImGui::EndChild();

    ImGui::Spacing();

    // Auto-Updater Card
    const UpdateSnapshot upd = updater_.Snapshot();
    ImGui::BeginChild("##SetUpdates", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::TextColored(accent, "Updates (GitHub Releases)");
    ImGui::Separator();
    if (ImGui::BeginTable("##UpdKv", 2, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Key", ImGuiTableColumnFlags_WidthFixed, 148.0f);
        ImGui::TableSetupColumn("Val", ImGuiTableColumnFlags_WidthStretch);
        DrawKeyValueRow("Current Version", std::string("v") + kVersionString);
        ImGui::TableNextRow();
        ImGui::TableNextColumn(); ImGui::TextDisabled("Status");
        ImGui::TableNextColumn();
        ImVec4 st_col = ImGui::GetStyleColorVec4(ImGuiCol_Text);
        if (upd.phase == UpdatePhase::UpdateAvailable || upd.phase == UpdatePhase::UpToDate) {
            st_col = theme_mode_ == ThemeMode::Light ? ImVec4(0.06f, 0.50f, 0.24f, 1.0f) : ImVec4(0.38f, 0.84f, 0.58f, 1.0f);
        } else if (upd.phase == UpdatePhase::Error) {
            st_col = ImVec4(0.88f, 0.26f, 0.24f, 1.0f);
        }
        ImGui::TextColored(st_col, "%s", upd.status_text.c_str());
        if (upd.phase == UpdatePhase::UpdateAvailable && !upd.release.notes_summary.empty()) {
            DrawKeyValueRow("Release Notes", upd.release.notes_summary);
        }
        ImGui::EndTable();
    }

    ImGui::Spacing();
    const bool busy = (upd.phase == UpdatePhase::Checking || upd.phase == UpdatePhase::Downloading || upd.phase == UpdatePhase::Verifying);
    ImGui::BeginDisabled(busy);
    if (ImGui::Button("Check for Updates", ImVec2(160.0f, 28.0f))) {
        updater_.CheckForUpdatesAsync();
    }
    if (upd.phase == UpdatePhase::UpdateAvailable) {
        ImGui::SameLine(0.0f, 8.0f);
        ImGui::PushStyleColor(ImGuiCol_Button, theme_mode_ == ThemeMode::Light ? ImVec4(0.00f, 0.47f, 0.83f, 1.0f) : ImVec4(0.14f, 0.44f, 0.34f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
        if (ImGui::Button("Download & Install Update", ImVec2(210.0f, 28.0f))) {
            updater_.DownloadAndInstallAsync(window_.Handle());
        }
        ImGui::PopStyleColor(2);
    }
    ImGui::EndDisabled();
    ImGui::EndChild();

    ImGui::Spacing();

    // IFEO Card
    ImGui::BeginChild("##SetIfeo", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::TextColored(accent, "Default Task Manager Replacement");
    ImGui::Separator();

    const char* state_label = "Stock Windows Task Manager";
    ImVec4 state_col = ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
    if (ifeo_status_.state == IfeoRegistrationState::RegisteredToSelf) {
        state_label = "TaskBai is active as default Task Manager";
        state_col = theme_mode_ == ThemeMode::Light ? ImVec4(0.06f, 0.50f, 0.24f, 1.0f) : ImVec4(0.38f, 0.84f, 0.58f, 1.0f);
    } else if (ifeo_status_.state == IfeoRegistrationState::RegisteredToOther) {
        state_label = "Another tool is currently registered";
        state_col = ImVec4(0.88f, 0.60f, 0.12f, 1.0f);
    }

    if (ImGui::BeginTable("##IfeoKv", 2, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Key", ImGuiTableColumnFlags_WidthFixed, 148.0f);
        ImGui::TableSetupColumn("Val", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableNextRow();
        ImGui::TableNextColumn(); ImGui::TextDisabled("Status");
        ImGui::TableNextColumn(); ImGui::TextColored(state_col, "%s", state_label);
        DrawKeyValueRow("Executable", ifeo_status_.current_exe_path);
        if (!ifeo_status_.registered_debugger.empty()) {
            DrawKeyValueRow("Registered Debugger", ifeo_status_.registered_debugger);
        }
        ImGui::EndTable();
    }

    if (ifeo_status_.volatile_location_warning) {
        ImGui::Spacing();
        ImGui::TextColored(ImVec4(0.88f, 0.56f, 0.12f, 1.0f),
            "Warning: TaskBai.exe is running from Downloads, Desktop, or Temp. Move it to a permanent folder before registering.");
    }
    if (!priv_status_.is_elevated) {
        ImGui::Spacing();
        ImGui::TextColored(ImVec4(0.88f, 0.30f, 0.24f, 1.0f),
            "Administrator privileges are required to modify the HKLM IFEO registry key.");
    }

    ImGui::Spacing();
    if (ImGui::Button("Set as Default Task Manager", ImVec2(220.0f, 28.0f))) {
        const auto r = RegisterTaskBaiAsDefault();
        settings_ok_ = r.ok;
        settings_message_ = r.message;
        ifeo_status_ = QueryIfeoStatus();
    }
    ImGui::SameLine(0.0f, 8.0f);
    if (ImGui::Button("Restore Stock Task Manager", ImVec2(210.0f, 28.0f))) {
        const auto r = RestoreWindowsTaskManager();
        settings_ok_ = r.ok;
        settings_message_ = r.message;
        ifeo_status_ = QueryIfeoStatus();
    }
    ImGui::SameLine(0.0f, 8.0f);
    if (ImGui::Button("Refresh", ImVec2(90.0f, 28.0f))) {
        ifeo_status_ = QueryIfeoStatus();
    }

    if (!settings_message_.empty()) {
        ImGui::Spacing();
        ImGui::TextColored(
            settings_ok_
                ? (theme_mode_ == ThemeMode::Light ? ImVec4(0.06f, 0.50f, 0.24f, 1.0f) : ImVec4(0.38f, 0.84f, 0.58f, 1.0f))
                : ImVec4(0.88f, 0.26f, 0.24f, 1.0f),
            "%s", settings_message_.c_str()
        );
    }
    ImGui::EndChild();

    ImGui::Spacing();

    // Runtime Card
    ImGui::BeginChild("##SetRuntime", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::TextColored(accent, "Runtime");
    ImGui::Separator();
    ImGui::TextDisabled("Version v%s   |   Elevated: %s   |   SeDebug: %s   |   IFEO Launch: %s",
                        kVersionString,
                        priv_status_.is_elevated ? "Yes" : "No",
                        priv_status_.has_debug_privilege ? "Enabled" : "No",
                        launch_opts_.launched_via_ifeo ? "Yes" : "No");
    ImGui::EndChild();
}

}  // namespace taskbai
