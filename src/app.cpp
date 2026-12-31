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

void DrawKeyValueRow(const char* label, const std::string& value) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TextDisabled("%s", label);
    ImGui::TableNextColumn();
    ImGui::TextWrapped("%s", value.empty() ? "Unavailable" : value.c_str());
}

// Windows 10 Task Manager-style continuous warm yellow/beige resource column tint
ImU32 Win10MetricCellBg(ThemeMode mode, double intensity_0_to_1, bool is_group_row) {
    const float t = static_cast<float>(std::clamp(intensity_0_to_1, 0.0, 1.0));
    if (mode == ThemeMode::Light) {
        if (is_group_row) {
            return ImGui::GetColorU32(ImVec4(1.000f, 0.992f, 0.945f, 1.00f));
        }
        // Exact Windows 10 Task Manager warm pale yellow (#FFF7D1) -> amber (#FFB94E)
        const float r = 1.000f;
        const float g = 0.969f - 0.245f * t;
        const float b = 0.820f - 0.515f * t;
        return ImGui::GetColorU32(ImVec4(r, g, b, 1.00f));
    } else {
        if (is_group_row) {
            return ImGui::GetColorU32(ImVec4(0.24f, 0.21f, 0.12f, 0.20f));
        }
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

ImVec4 AccentImVec4(ThemeMode mode) {
    float rgba[4]{};
    GetAccentRgba(mode, rgba);
    return ImVec4(rgba[0], rgba[1], rgba[2], rgba[3]);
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

enum class WinCtrlIcon { Minimize, Maximize, Restore, Close };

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
    if (icon == WinCtrlIcon::Close && (hovered || held)) {
        fg = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
    }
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
    } else if (icon == WinCtrlIcon::Close) {
        dl->AddLine(ImVec2(c.x - 4.5f, c.y - 4.5f), ImVec2(c.x + 4.5f, c.y + 4.5f), col, 1.4f);
        dl->AddLine(ImVec2(c.x + 4.5f, c.y - 4.5f), ImVec2(c.x - 4.5f, c.y + 4.5f), col, 1.4f);
    }
    return clicked;
}

void DrawSmoothAreaChart(
    const char* id,
    const std::vector<float>& values,
    float max_val,
    const ImVec4& line_col,
    bool light_theme,
    float height
) {
    const float avail_w = std::max(60.0f, ImGui::GetContentRegionAvail().x);
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 p1(p0.x + avail_w, p0.y + height);
    ImGui::InvisibleButton(id, ImVec2(avail_w, height));

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 bg_col = ImGui::GetColorU32(light_theme ? ImVec4(0.965f, 0.970f, 0.978f, 1.0f) : ImVec4(0.045f, 0.052f, 0.068f, 0.85f));
    const ImU32 border_col = ImGui::GetColorU32(light_theme ? ImVec4(0.860f, 0.875f, 0.895f, 1.0f) : ImVec4(0.160f, 0.185f, 0.230f, 0.70f));
    const ImU32 grid_col = ImGui::GetColorU32(light_theme ? ImVec4(0.860f, 0.875f, 0.900f, 0.65f) : ImVec4(0.220f, 0.250f, 0.310f, 0.35f));

    dl->AddRectFilled(p0, p1, bg_col, 6.0f);
    for (int g = 1; g <= 3; ++g) {
        const float gy = p0.y + height * (static_cast<float>(g) / 4.0f);
        dl->AddLine(ImVec2(p0.x + 1.0f, gy), ImVec2(p1.x - 1.0f, gy), grid_col, 1.0f);
    }

    if (values.size() >= 2 && max_val > 0.0f) {
        const size_t n = values.size();
        const float inner_x0 = p0.x + 2.0f;
        const float inner_w = std::max(1.0f, avail_w - 4.0f);
        const float inner_y0 = p0.y + 4.0f;
        const float inner_h = std::max(1.0f, height - 6.0f);

        std::vector<ImVec2> pts;
        pts.reserve(n);
        for (size_t i = 0; i < n; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(n - 1);
            const float norm = std::clamp(values[i] / max_val, 0.0f, 1.0f);
            pts.emplace_back(inner_x0 + t * inner_w, inner_y0 + (1.0f - norm) * inner_h);
        }

        const ImU32 fill_col = ImGui::GetColorU32(ImVec4(line_col.x, line_col.y, line_col.z, light_theme ? 0.18f : 0.22f));
        const float bottom_y = p1.y - 2.0f;
        for (size_t i = 0; i + 1 < n; ++i) {
            dl->AddQuadFilled(
                pts[i],
                pts[i + 1],
                ImVec2(pts[i + 1].x, bottom_y),
                ImVec2(pts[i].x, bottom_y),
                fill_col
            );
        }

        dl->AddPolyline(pts.data(), static_cast<int>(pts.size()), ImGui::GetColorU32(line_col), ImDrawFlags_None, 2.0f);
        dl->AddCircleFilled(pts.back(), 3.2f, ImGui::GetColorU32(line_col));
    }

    dl->AddRect(p0, p1, border_col, 6.0f, 0, 1.0f);
}

ImFont* LoadUiFonts(float size_px) {
    ImGuiIO& io = ImGui::GetIO();
    io.Fonts->Clear();
    ImFontConfig cfg{};
    cfg.OversampleH = 2;
    cfg.OversampleV = 2;
    cfg.PixelSnapH = true;

    ImFont* regular = nullptr;
    const char* reg_candidates[] = {
        "C:\\Windows\\Fonts\\segoeui.ttf",
        "C:\\Windows\\Fonts\\arial.ttf",
    };
    for (const char* path : reg_candidates) {
        if (GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES) {
            regular = io.Fonts->AddFontFromFileTTF(path, size_px, &cfg);
            if (regular != nullptr) break;
        }
    }
    if (regular == nullptr) {
        regular = io.Fonts->AddFontDefault();
    }

    ImFont* bold = nullptr;
    const char* bold_candidates[] = {
        "C:\\Windows\\Fonts\\seguisb.ttf",
        "C:\\Windows\\Fonts\\segoeuib.ttf",
        "C:\\Windows\\Fonts\\arialbd.ttf",
    };
    for (const char* path : bold_candidates) {
        if (GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES) {
            bold = io.Fonts->AddFontFromFileTTF(path, size_px, &cfg);
            if (bold != nullptr) break;
        }
    }
    return bold != nullptr ? bold : regular;
}

}  // namespace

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
    if (prefs_.last_tab <= static_cast<uint32_t>(ActiveTab::Settings)) {
        active_tab_ = static_cast<ActiveTab>(prefs_.last_tab);
    }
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

    font_bold_ = LoadUiFonts(15.5f * (static_cast<float>(window_.CurrentDpi()) / 96.0f));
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

    icon_cache_.Initialize(dx11_.Device(), window_.Instance(), wake_event_);
    imgui_initialized_ = true;
    return true;
}

void Application::ShutdownImGui() {
    if (service_worker_.joinable()) {
        service_worker_.join();
    }
    window_.CaptureGeometry(prefs_);
    prefs_.last_tab = static_cast<uint32_t>(active_tab_);
    SaveUserPrefs(prefs_);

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

void Application::RebuildFontsForDpi(uint32_t dpi) {
    const float scale = static_cast<float>(dpi) / 96.0f;
    font_bold_ = LoadUiFonts(15.5f * scale);
    ImGui_ImplDX11_InvalidateDeviceObjects();
}

void Application::SyncPollingScope() {
    const bool want_gpu_pdh = (active_tab_ == ActiveTab::Processes || active_tab_ == ActiveTab::Performance || active_tab_ == ActiveTab::Hardware);
    const bool want_sensors = (active_tab_ == ActiveTab::Performance || active_tab_ == ActiveTab::Hardware);
    snapshot_engine_.SetGpuPollingScope(want_gpu_pdh, want_sensors);
}

void Application::HandleKeyboardShortcuts(const SystemSnapshot* snap) {
    const ImGuiIO& io = ImGui::GetIO();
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
    }

    if (io.KeyCtrl && !io.WantTextInput) {
        auto switch_tab = [this](ActiveTab tab) {
            active_tab_ = tab;
            SyncPollingScope();
            if (tab == ActiveTab::Hardware && !hardware_loaded_) { hardware_profile_ = CollectHardwareProfile(); hardware_loaded_ = true; }
            else if (tab == ActiveTab::Services && !services_loaded_) { service_items_ = EnumerateServices(); services_loaded_ = true; }
            else if (tab == ActiveTab::Startup && !startup_loaded_) { startup_items_ = EnumerateStartupItems(); startup_loaded_ = true; }
            else if (tab == ActiveTab::Settings) ifeo_status_ = QueryIfeoStatus();
        };
        if (ImGui::IsKeyPressed(ImGuiKey_1, false)) switch_tab(ActiveTab::Processes);
        if (ImGui::IsKeyPressed(ImGuiKey_2, false)) switch_tab(ActiveTab::Performance);
        if (ImGui::IsKeyPressed(ImGuiKey_3, false)) switch_tab(ActiveTab::Hardware);
        if (ImGui::IsKeyPressed(ImGuiKey_4, false)) switch_tab(ActiveTab::Services);
        if (ImGui::IsKeyPressed(ImGuiKey_5, false)) switch_tab(ActiveTab::Startup);
        if (ImGui::IsKeyPressed(ImGuiKey_6, false)) switch_tab(ActiveTab::Settings);
    }

    if (!io.WantTextInput && active_tab_ == ActiveTab::Processes && has_selection_ && snap != nullptr) {
        if (ImGui::IsKeyPressed(ImGuiKey_Delete, false)) {
            if (io.KeyShift) {
                SetStatusBanner(TerminateTargetProcessTree(BuildNodeRefs(*snap), selected_pid_));
            } else {
                SetStatusBanner(TerminateTargetProcess(selected_pid_));
            }
            snapshot_engine_.RequestImmediateRefresh();
        }
    }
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
    updater_.CheckForUpdatesAsync();

    MSG msg{};
    bool running = true;
    int burst_frames = 6;

    while (running) {
        const bool minimized = window_.IsMinimized();
        const bool hidden_tray = window_.IsHiddenToTray();
        snapshot_engine_.SetWindowMinimized(minimized && !hidden_tray);
        snapshot_engine_.SetTrayOnlyMode(hidden_tray);

        const auto latest = snapshot_engine_.LatestSnapshot();
        if (latest != nullptr && latest->sequence != last_tray_sequence_) {
            last_tray_sequence_ = latest->sequence;
            wchar_t tip[128]{};
            swprintf_s(tip, L"TaskBai - CPU %.1f%% | RAM %.0f%%", latest->total_cpu_percent, latest->memory.memory_load_percent);
            window_.UpdateTrayTelemetry(latest->total_cpu_percent, tip);
        }

        if (minimized || occluded_) {
            if (occluded_ && !minimized && dx11_.Present(false) == PresentStatus::Ok) {
                occluded_ = false;
                burst_frames = 4;
            }
            if (wake_event_ != nullptr) {
                HANDLE h = static_cast<HANDLE>(wake_event_);
                MsgWaitForMultipleObjects(1, &h, FALSE, 500, QS_ALLINPUT);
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
    if (ImGui::Begin("##TaskBaiRoot", nullptr, root_flags)) {
        DrawTitleBar(snap.get());
        DrawNavBar(snap.get());

        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16.0f, 14.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));

        const bool lock_outer_scroll =
            (active_tab_ == ActiveTab::Processes ||
             active_tab_ == ActiveTab::Hardware ||
             active_tab_ == ActiveTab::Services ||
             active_tab_ == ActiveTab::Startup);
        const ImGuiWindowFlags content_flags = lock_outer_scroll
            ? (ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)
            : ImGuiWindowFlags_None;

        ImGui::BeginChild("##ContentArea", ImVec2(0.0f, 0.0f), ImGuiChildFlags_AlwaysUseWindowPadding, content_flags);
        switch (active_tab_) {
            case ActiveTab::Processes:   DrawProcessesTab(snap.get()); break;
            case ActiveTab::Performance: DrawPerformanceTab(snap.get()); break;
            case ActiveTab::Hardware:    DrawHardwareTab(snap.get()); break;
            case ActiveTab::Services:    DrawServicesTab(); break;
            case ActiveTab::Startup:     DrawStartupTab(); break;
            case ActiveTab::Settings:    DrawSettingsTab(); break;
        }
        DrawAffinityModal();
        DrawRunTaskModal();
        ImGui::EndChild();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(3);

        if (!window_.IsMaximized() && !window_.UsesNativeDwmRounding()) {
            ImDrawList* fg_dl = ImGui::GetForegroundDrawList();
            const ImVec2 p0(vp->Pos.x + 0.5f, vp->Pos.y + 0.5f);
            const ImVec2 p1(vp->Pos.x + vp->Size.x - 0.5f, vp->Pos.y + vp->Size.y - 0.5f);
            fg_dl->AddRect(p0, p1, ImGui::GetColorU32(ImGuiCol_Border), 8.0f, 0, 1.0f);
        }
    }
    ImGui::End();
    ImGui::PopStyleVar(3);

    ImGui::Render();
    dx11_.BeginFrame(clear_color_);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
}

void Application::DrawTitleBar(const SystemSnapshot* snap) {
    constexpr float kBarHeight = 40.0f;
    constexpr float btn_w = 38.0f;
    constexpr float btn_h = 28.0f;
    constexpr float gap = 4.0f;
    constexpr float right_pad = 10.0f;

    const UpdateSnapshot upd = updater_.Snapshot();
    const bool has_update = (upd.phase == UpdatePhase::UpdateAvailable);
    const bool is_updating = (upd.phase == UpdatePhase::Downloading ||
                              upd.phase == UpdatePhase::Verifying ||
                              upd.phase == UpdatePhase::ReadyToRestart);
    const float upd_w = has_update ? 104.0f : (is_updating ? 214.0f : 0.0f);

    const float right_cluster_w =
        ((has_update || is_updating) ? (upd_w + gap * 2.0f) : 0.0f) +
        btn_w * 3.0f + gap * 2.0f + right_pad + 8.0f;

    window_.SetTitleBarHeight(static_cast<int>(kBarHeight));
    window_.SetTitleBarButtonsWidth(static_cast<int>(right_cluster_w));

    ImVec4 bar_bg;
    if (theme_mode_ == ThemeMode::Light) bar_bg = ImVec4(0.945f, 0.949f, 0.957f, 1.00f);
    else if (theme_mode_ == ThemeMode::OledDark) bar_bg = ImVec4(0.018f, 0.022f, 0.030f, 1.00f);
    else bar_bg = ImVec4(0.043f, 0.050f, 0.064f, 1.00f);

    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    ImGui::BeginChild("##TitleBar", ImVec2(0.0f, kBarHeight), false, ImGuiWindowFlags_NoScrollbar);
    {
        const ImVec2 wp = ImGui::GetWindowPos();
        const ImVec2 ws = ImGui::GetWindowSize();
        const float r = window_.IsMaximized() ? 0.0f : 8.0f;
        ImGui::GetWindowDrawList()->AddRectFilled(
            wp, ImVec2(wp.x + ws.x, wp.y + ws.y),
            ImGui::GetColorU32(bar_bg), r, ImDrawFlags_RoundCornersTop
        );
    }

    const float line_h = ImGui::GetTextLineHeight();
    const float text_y = (kBarHeight - line_h) * 0.5f;
    const float pill_y = (kBarHeight - (line_h + 4.0f)) * 0.5f;
    const float btn_y = (kBarHeight - btn_h) * 0.5f;

    float cur_x = 14.0f;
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

    const bool light = (theme_mode_ == ThemeMode::Light);
    if (priv_status_.is_elevated) {
        ImGui::SameLine(0.0f, 10.0f);
        ImGui::SetCursorPosY(pill_y);
        DrawStatusPill("Admin",
            light ? ImVec4(0.00f, 0.40f, 0.80f, 0.14f) : ImVec4(0.18f, 0.42f, 0.62f, 0.32f),
            light ? ImVec4(0.00f, 0.34f, 0.70f, 1.00f) : ImVec4(0.54f, 0.84f, 0.99f, 1.00f));
    }
    if (priv_status_.has_debug_privilege) {
        ImGui::SameLine(0.0f, 6.0f);
        ImGui::SetCursorPosY(pill_y);
        DrawStatusPill("SeDebug",
            light ? ImVec4(0.06f, 0.50f, 0.24f, 0.14f) : ImVec4(0.14f, 0.46f, 0.30f, 0.32f),
            light ? ImVec4(0.04f, 0.42f, 0.18f, 1.00f) : ImVec4(0.42f, 0.88f, 0.62f, 1.00f));
    }
    if (launch_opts_.launched_via_ifeo) {
        ImGui::SameLine(0.0f, 6.0f);
        ImGui::SetCursorPosY(pill_y);
        DrawStatusPill("IFEO",
            light ? ImVec4(0.75f, 0.48f, 0.04f, 0.16f) : ImVec4(0.58f, 0.44f, 0.12f, 0.32f),
            light ? ImVec4(0.58f, 0.34f, 0.02f, 1.00f) : ImVec4(0.96f, 0.80f, 0.38f, 1.00f));
    }

    const float win_w = ImGui::GetWindowWidth();
    const float start_x = win_w - (((has_update || is_updating) ? (upd_w + gap * 2.0f) : 0.0f) + btn_w * 3.0f + gap * 2.0f + right_pad);

    if (snap != nullptr) {
        char stats[128]{};
        std::snprintf(stats, sizeof(stats), "CPU %.1f%%   |   RAM %.0f%% (%s)   |   %u procs",
                      snap->total_cpu_percent, snap->memory.memory_load_percent,
                      FormatBytes(snap->memory.used_phys_bytes).c_str(), snap->total_processes);
        const float stats_w = ImGui::CalcTextSize(stats).x;
        const float left_end = ImGui::GetCursorPosX() + 18.0f;
        if (left_end + stats_w + 18.0f < start_x) {
            const float center_x = left_end + ((start_x - 18.0f - left_end) - stats_w) * 0.5f;
            ImGui::SetCursorPos(ImVec2(center_x, text_y));
            ImGui::TextDisabled("%s", stats);
        }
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
        ImGui::SameLine(0.0f, gap * 2.0f);
    } else if (is_updating) {
        const ImVec4 cy = AccentImVec4(theme_mode_);
        char pct_lbl[32]{};
        if (upd.phase == UpdatePhase::Verifying) {
            std::snprintf(pct_lbl, sizeof(pct_lbl), "Verifying...");
        } else if (upd.phase == UpdatePhase::ReadyToRestart) {
            std::snprintf(pct_lbl, sizeof(pct_lbl), "Restarting...");
        } else {
            std::snprintf(pct_lbl, sizeof(pct_lbl), "Updating %d%%", static_cast<int>(upd.progress * 100.0f));
        }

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
        ImGui::Dummy(ImVec2(bar_w, btn_h));
        ImGui::SameLine(0.0f, gap * 2.0f);
        ImGui::SetCursorPosY(btn_y);
    }

    if (DrawWindowControlButton("##WinMin", WinCtrlIcon::Minimize, btn_w, btn_h, light)) window_.Minimize();
    ImGui::SameLine(0.0f, gap);
    if (DrawWindowControlButton("##WinMax", window_.IsMaximized() ? WinCtrlIcon::Restore : WinCtrlIcon::Maximize, btn_w, btn_h, light)) window_.ToggleMaximize();
    ImGui::SameLine(0.0f, gap);
    if (DrawWindowControlButton("##WinClose", WinCtrlIcon::Close, btn_w, btn_h, light)) window_.Close();

    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

void Application::DrawNavBar(const SystemSnapshot* snap) {
    constexpr float kNavHeight = 44.0f;
    constexpr float btn_h = 28.0f;
    const float btn_y = (kNavHeight - btn_h) * 0.5f;

    ImVec4 nav_bg;
    if (theme_mode_ == ThemeMode::Light) nav_bg = ImVec4(0.960f, 0.964f, 0.970f, 1.00f);
    else if (theme_mode_ == ThemeMode::OledDark) nav_bg = ImVec4(0.028f, 0.033f, 0.043f, 1.00f);
    else nav_bg = ImVec4(0.068f, 0.078f, 0.098f, 1.00f);

    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, nav_bg);
    ImGui::BeginChild("##NavBar", ImVec2(0.0f, kNavHeight), false, ImGuiWindowFlags_NoScrollbar);

    ImGui::SetCursorPos(ImVec2(16.0f, btn_y));
    const ImVec4 nav_accent = AccentImVec4(theme_mode_);
    auto draw_tab = [this, btn_h, nav_accent](const char* label, ActiveTab tab, float w) {
        const bool sel = (active_tab_ == tab);
        ImGui::PushStyleColor(ImGuiCol_Button, sel ? ImVec4(nav_accent.x, nav_accent.y, nav_accent.z, 0.14f) : ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(nav_accent.x, nav_accent.y, nav_accent.z, 0.10f));
        if (sel) ImGui::PushStyleColor(ImGuiCol_Text, nav_accent);
        const ImVec2 p0 = ImGui::GetCursorScreenPos();
        if (ImGui::Button(label, ImVec2(w, btn_h))) {
            active_tab_ = tab;
            SyncPollingScope();
            if (tab == ActiveTab::Hardware && !hardware_loaded_) { hardware_profile_ = CollectHardwareProfile(); hardware_loaded_ = true; }
            else if (tab == ActiveTab::Services && !services_loaded_) { service_items_ = EnumerateServices(); services_loaded_ = true; }
            else if (tab == ActiveTab::Startup && !startup_loaded_) { startup_items_ = EnumerateStartupItems(); startup_loaded_ = true; }
            else if (tab == ActiveTab::Settings) ifeo_status_ = QueryIfeoStatus();
        }
        if (sel) {
            ImGui::GetWindowDrawList()->AddRectFilled(
                ImVec2(p0.x + 8.0f, p0.y + btn_h - 2.0f),
                ImVec2(p0.x + w - 8.0f, p0.y + btn_h),
                ImGui::GetColorU32(nav_accent),
                2.0f
            );
            ImGui::PopStyleColor();
        }
        ImGui::PopStyleColor(2);
        ImGui::SameLine(0.0f, 4.0f);
    };

    draw_tab("Processes", ActiveTab::Processes, 92.0f);
    draw_tab("Performance", ActiveTab::Performance, 102.0f);
    draw_tab("Hardware", ActiveTab::Hardware, 86.0f);
    draw_tab("Services", ActiveTab::Services, 80.0f);
    draw_tab("Startup", ActiveTab::Startup, 76.0f);
    draw_tab("Settings", ActiveTab::Settings, 78.0f);

    constexpr float run_w = 80.0f;
    constexpr float pause_w = 64.0f;
    constexpr float rate_w = 40.0f;
    constexpr float gap = 4.0f;
    const float controls_w = run_w + pause_w + rate_w * 3.0f + gap * 6.0f + 16.0f;
    const float controls_x = ImGui::GetWindowWidth() - controls_w;

    if (snap != nullptr) {
        char counts[64]{};
        std::snprintf(counts, sizeof(counts), "%u threads  |  %u handles", snap->total_threads, snap->total_handles);
        const float counts_w = ImGui::CalcTextSize(counts).x;
        const float counts_x = controls_x - counts_w - 14.0f;
        if (counts_x > ImGui::GetCursorPosX() + 12.0f) {
            ImGui::SetCursorPos(ImVec2(counts_x, (kNavHeight - ImGui::GetTextLineHeight()) * 0.5f));
            ImGui::TextDisabled("%s", counts);
        }
    }

    ImGui::SetCursorPos(ImVec2(controls_x, btn_y));
    if (ImGui::Button("Run Task", ImVec2(run_w, btn_h))) {
        open_run_task_popup_ = true;
    }
    ImGui::SameLine(0.0f, gap * 2.0f);

    const bool paused = snapshot_engine_.IsPaused();
    if (paused) ImGui::PushStyleColor(ImGuiCol_Button, theme_mode_ == ThemeMode::Light ? ImVec4(0.86f, 0.56f, 0.14f, 0.40f) : ImVec4(0.42f, 0.28f, 0.12f, 1.0f));
    if (ImGui::Button(paused ? "Resume" : "Pause", ImVec2(pause_w, btn_h))) snapshot_engine_.SetPaused(!paused);
    if (paused) ImGui::PopStyleColor();

    ImGui::SameLine(0.0f, gap * 2.0f);
    const uint32_t cur_ms = snapshot_engine_.IntervalMs();
    for (auto [lbl, ms] : {std::pair{"0.5s", 500u}, std::pair{"1s", 1000u}, std::pair{"2s", 2000u}}) {
        if (cur_ms == ms) ImGui::PushStyleColor(ImGuiCol_Button, theme_mode_ == ThemeMode::Light ? ImVec4(0.06f, 0.36f, 0.68f, 0.24f) : ImVec4(0.14f, 0.34f, 0.27f, 1.0f));
        if (ImGui::Button(lbl, ImVec2(rate_w, btn_h))) snapshot_engine_.SetIntervalMs(ms);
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
        return ContainsIgnoreCaseAscii(p.display_name, filter) ||
               ContainsIgnoreCaseAscii(p.name, filter) ||
               ContainsIgnoreCaseAscii(std::to_string(p.pid), filter);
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
    if (focus_search_next_) {
        ImGui::SetKeyboardFocusHere();
        focus_search_next_ = false;
    }
    ImGui::SetNextItemWidth(220.0f);
    if (ImGui::InputTextWithHint("##Filter", "Search (Ctrl+F)...", filter_buf_, sizeof(filter_buf_))) {
        rows_dirty_ = true;
    }
    ImGui::SameLine(0.0f, 6.0f);
    if (ImGui::Button("Clear", ImVec2(52.0f, 0.0f)) && filter_buf_[0] != '\0') {
        filter_buf_[0] = '\0';
        rows_dirty_ = true;
    }

    if (snap == nullptr) {
        ImGui::Spacing();
        ImGui::TextDisabled("Collecting initial system snapshot...");
        return;
    }

    if (rows_dirty_ || cached_sequence_ != snap->sequence) RebuildDisplayRows(*snap);

    ImGui::SameLine(0.0f, 10.0f);
    auto draw_filter_pill = [this](const char* label, ProcessFilterMode mode) {
        const bool active = (process_filter_ == mode);
        if (active) {
            ImGui::PushStyleColor(ImGuiCol_Button, theme_mode_ == ThemeMode::Light ? ImVec4(0.06f, 0.36f, 0.68f, 0.26f) : ImVec4(0.12f, 0.34f, 0.40f, 1.0f));
        }
        if (ImGui::Button(label)) {
            process_filter_ = mode;
            rows_dirty_ = true;
        }
        if (active) ImGui::PopStyleColor();
        ImGui::SameLine(0.0f, 4.0f);
    };

    char lbl_all[32]{}, lbl_apps[32]{}, lbl_bg[40]{};
    std::snprintf(lbl_all, sizeof(lbl_all), "All (%u)", snap->total_processes);
    std::snprintf(lbl_apps, sizeof(lbl_apps), "Apps (%u)", app_count_);
    std::snprintf(lbl_bg, sizeof(lbl_bg), "Background (%u)", bg_count_);

    draw_filter_pill(lbl_all, ProcessFilterMode::All);
    draw_filter_pill(lbl_apps, ProcessFilterMode::Apps);
    draw_filter_pill(lbl_bg, ProcessFilterMode::Background);

    ImGui::SameLine(0.0f, 6.0f);
    if (tree_view_) ImGui::PushStyleColor(ImGuiCol_Button, theme_mode_ == ThemeMode::Light ? ImVec4(0.06f, 0.36f, 0.68f, 0.24f) : ImVec4(0.12f, 0.34f, 0.40f, 1.0f));
    if (ImGui::Button(tree_view_ ? "Tree" : "Grouped", ImVec2(72.0f, 0.0f))) {
        tree_view_ = !tree_view_;
        rows_dirty_ = true;
    }
    if (tree_view_) ImGui::PopStyleColor();

    ImGui::SameLine(0.0f, 4.0f);
    if (prefs_.detailed_process_columns) ImGui::PushStyleColor(ImGuiCol_Button, theme_mode_ == ThemeMode::Light ? ImVec4(0.06f, 0.36f, 0.68f, 0.24f) : ImVec4(0.12f, 0.34f, 0.40f, 1.0f));
    if (ImGui::Button(prefs_.detailed_process_columns ? "Detailed" : "Compact", ImVec2(72.0f, 0.0f))) {
        prefs_.detailed_process_columns = !prefs_.detailed_process_columns;
        SaveUserPrefs(prefs_);
    }
    if (prefs_.detailed_process_columns) ImGui::PopStyleColor();

    if (!status_message_.empty()) {
        ImGui::SameLine(0.0f, 10.0f);
        ImGui::TextColored(
            status_ok_
                ? (theme_mode_ == ThemeMode::Light ? ImVec4(0.04f, 0.44f, 0.22f, 1.0f) : ImVec4(0.38f, 0.84f, 0.58f, 1.0f))
                : ImVec4(0.84f, 0.20f, 0.18f, 1.0f),
            "%s", status_message_.c_str()
        );
    }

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
    const float footer_reserve = (active_sel != nullptr) ? 40.0f : 0.0f;
    constexpr float kUniformRowH = 28.0f;
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(9.0f, 5.0f));
    if (ImGui::BeginTable("##ProcessTable", col_count, tf, ImVec2(0.0f, ImGui::GetContentRegionAvail().y - footer_reserve))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_DefaultSort, 0.0f, static_cast<ImGuiID>(ProcessSortColumn::Name));
        ImGui::TableSetupColumn("CPU", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_PreferSortDescending, 82.0f, static_cast<ImGuiID>(ProcessSortColumn::Cpu));
        ImGui::TableSetupColumn("Memory", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_PreferSortDescending, 98.0f, static_cast<ImGuiID>(ProcessSortColumn::WorkingSet));
        ImGui::TableSetupColumn("Disk", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_PreferSortDescending, 84.0f, static_cast<ImGuiID>(ProcessSortColumn::Disk));
        ImGui::TableSetupColumn("Network", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_PreferSortDescending, 84.0f, static_cast<ImGuiID>(ProcessSortColumn::Network));
        ImGui::TableSetupColumn("GPU", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_PreferSortDescending, 66.0f, static_cast<ImGuiID>(ProcessSortColumn::Gpu));
        ImGui::TableSetupColumn("PID", ImGuiTableColumnFlags_WidthFixed, 66.0f, static_cast<ImGuiID>(ProcessSortColumn::Pid));
        if (prefs_.detailed_process_columns) {
            ImGui::TableSetupColumn("VRAM", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_PreferSortDescending, 84.0f, static_cast<ImGuiID>(ProcessSortColumn::GpuVram));
            ImGui::TableSetupColumn("Private", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_PreferSortDescending, 88.0f, static_cast<ImGuiID>(ProcessSortColumn::PrivateBytes));
            ImGui::TableSetupColumn("Threads", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_PreferSortDescending, 68.0f, static_cast<ImGuiID>(ProcessSortColumn::Threads));
            ImGui::TableSetupColumn("Handles", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_PreferSortDescending, 72.0f, static_cast<ImGuiID>(ProcessSortColumn::Handles));
        }
        ImGui::TableHeadersRow();

        if (ImGuiTableSortSpecs* ss = ImGui::TableGetSortSpecs(); ss && ss->SpecsDirty && ss->SpecsCount > 0) {
            sort_column_ = static_cast<ProcessSortColumn>(ss->Specs[0].ColumnUserID);
            sort_ascending_ = (ss->Specs[0].SortDirection == ImGuiSortDirection_Ascending);
            ss->SpecsDirty = false;
            RebuildDisplayRows(*snap);
        }

        const double total_phys = snap->memory.total_phys_bytes > 0 ? static_cast<double>(snap->memory.total_phys_bytes) : 1.0;
        const ImVec4 group_col = AccentImVec4(theme_mode_);

        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(display_rows_.size()), kUniformRowH);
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
                    ImGui::PushStyleColor(ImGuiCol_Text, group_col);
                    if (ImGui::Selectable(hdr, false, ImGuiSelectableFlags_SpanAllColumns, ImVec2(0.0f, 20.0f))) {
                        if (dr.is_apps_group) apps_expanded_ = !apps_expanded_;
                        else bg_expanded_ = !bg_expanded_;
                        rows_dirty_ = true;
                    }
                    ImGui::PopStyleColor();
                    if (font_bold_ != nullptr) ImGui::PopFont();

                    for (int c = 1; c < 6; ++c) {
                        ImGui::TableNextColumn();
                        if (prefs_.show_heat_tint) {
                            ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, Win10MetricCellBg(theme_mode_, 0.0, true));
                        }
                    }
                    for (int c = 6; c < col_count; ++c) {
                        ImGui::TableNextColumn();
                    }
                    continue;
                }

                if (dr.kind == DisplayRow::Kind::AppCluster) {
                    constexpr float row_h = kUniformRowH;
                    ImGui::TableNextRow(ImGuiTableRowFlags_None, row_h);
                    ImGui::TableNextColumn();

                    ImGui::PushID(dr.cluster_key.c_str());
                    const ImVec2 cell_start = ImGui::GetCursorPos();
                    const bool expanded = (expanded_clusters_.count(dr.cluster_key) > 0);
                    if (ImGui::Selectable("##cluster", false, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap, ImVec2(0.0f, row_h - 6.0f))) {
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

                    const ImVec2 scr = ImGui::GetCursorScreenPos();
                    const ImVec2 chev_center(scr.x + 6.0f, scr.y - (row_h - 6.0f) * 0.5f - 2.0f);
                    DrawChevronIcon(chev_center, expanded, ImGui::GetColorU32(ImGuiCol_TextDisabled));
                    ImGui::SetCursorPos(ImVec2(cell_start.x + 16.0f, cell_start.y));
                    const ProcessEntry& rep = snap->processes[dr.proc_index];
                    if (ID3D11ShaderResourceView* icon_srv = icon_cache_.GetProcessIcon(rep.pid, rep.create_time); icon_srv != nullptr) {
                        ImGui::SetCursorPosY(cell_start.y + 1.0f);
                        ImGui::Image(ToImGuiTex(icon_srv), ImVec2(16.0f, 16.0f));
                        ImGui::SameLine(0.0f, 8.0f);
                    }
                    ImGui::SetCursorPosY(cell_start.y);
                    ImGui::Text("%s (%u)", dr.cluster_label.c_str(), dr.group_count);
                    ImGui::PopID();

                    char num[32]{};
                    ImGui::TableNextColumn();
                    if (prefs_.show_heat_tint) ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, Win10MetricCellBg(theme_mode_, dr.sum_cpu / 30.0, false));
                    std::snprintf(num, sizeof(num), (dr.sum_cpu > 0.05 && dr.sum_cpu < 1.0) ? "%.1f%%" : "%.0f%%", dr.sum_cpu);
                    RightAlignedText(num);

                    ImGui::TableNextColumn();
                    if (prefs_.show_heat_tint) ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, Win10MetricCellBg(theme_mode_, (static_cast<double>(dr.sum_mem) / total_phys) * 5.0, false));
                    RightAlignedText(FormatBytes(dr.sum_mem).c_str());

                    ImGui::TableNextColumn();
                    if (prefs_.show_heat_tint) ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, Win10MetricCellBg(theme_mode_, dr.sum_disk_bps / (15.0 * 1024.0 * 1024.0), false));
                    RightAlignedText(FormatDiskMbPerSec(dr.sum_disk_bps).c_str());

                    ImGui::TableNextColumn();
                    if (prefs_.show_heat_tint) ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, Win10MetricCellBg(theme_mode_, dr.sum_net_bps / (2.0 * 1024.0 * 1024.0), false));
                    RightAlignedText(FormatNetworkMbps(dr.sum_net_bps).c_str());

                    ImGui::TableNextColumn();
                    if (prefs_.show_heat_tint) ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, Win10MetricCellBg(theme_mode_, dr.sum_gpu / 35.0, false));
                    std::snprintf(num, sizeof(num), (dr.sum_gpu > 0.05 && dr.sum_gpu < 1.0) ? "%.1f%%" : "%.0f%%", dr.sum_gpu);
                    RightAlignedText(num);

                    ImGui::TableNextColumn();
                    RightAlignedText("-");

                    if (prefs_.detailed_process_columns) {
                        ImGui::TableNextColumn(); RightAlignedText(dr.sum_vram > 0 ? FormatBytes(dr.sum_vram).c_str() : "0 B");
                        ImGui::TableNextColumn(); RightAlignedText(FormatBytes(dr.sum_private).c_str());
                        ImGui::TableNextColumn(); std::snprintf(num, sizeof(num), "%u", dr.sum_threads); RightAlignedText(num);
                        ImGui::TableNextColumn(); std::snprintf(num, sizeof(num), "%u", dr.sum_handles); RightAlignedText(num);
                    }
                    continue;
                }

                const ProcessEntry& p = snap->processes[dr.proc_index];
                constexpr float row_h = kUniformRowH;
                ImGui::TableNextRow(ImGuiTableRowFlags_None, row_h);
                ImGui::TableNextColumn();

                ImGui::PushID(static_cast<int>(p.pid));
                const bool selected = (has_selection_ && selected_pid_ == p.pid);
                const ImVec2 cell_start = ImGui::GetCursorPos();

                if (ImGui::Selectable("##row", selected, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap, ImVec2(0.0f, 20.0f))) {
                    selected_pid_ = p.pid;
                    has_selection_ = true;
                }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
                    ImGui::SetTooltip("%s\nExecutable: %s\nPID: %u", p.display_name.c_str(), p.name.c_str(), p.pid);
                }

                if (ImGui::BeginPopupContextItem("ProcCtx")) {
                    selected_pid_ = p.pid;
                    has_selection_ = true;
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

                // Icon + Friendly Display Name (Win10 Task Manager style)
                const float indent = static_cast<float>(dr.depth) * 14.0f + 10.0f;
                ImGui::SetCursorPos(ImVec2(cell_start.x + indent, cell_start.y + 1.0f));
                if (ID3D11ShaderResourceView* icon_srv = icon_cache_.GetProcessIcon(p.pid, p.create_time); icon_srv != nullptr) {
                    ImGui::Image(ToImGuiTex(icon_srv), ImVec2(16.0f, 16.0f));
                    ImGui::SameLine(0.0f, 8.0f);
                }
                ImGui::SetCursorPosY(cell_start.y);
                ImGui::TextUnformatted(p.display_name.c_str());
                ImGui::PopID();

                char num[32]{};

                // CPU Column
                ImGui::TableNextColumn();
                if (prefs_.show_heat_tint) {
                    ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, Win10MetricCellBg(theme_mode_, p.cpu_percent / 30.0, false));
                }
                std::snprintf(num, sizeof(num), "%.0f%%", p.cpu_percent);
                if (p.cpu_percent > 0.05 && p.cpu_percent < 1.0) std::snprintf(num, sizeof(num), "%.1f%%", p.cpu_percent);
                RightAlignedText(num);

                // Memory Column
                ImGui::TableNextColumn();
                const double mem_ratio = (static_cast<double>(p.working_set_bytes) / total_phys) * 5.0;
                if (prefs_.show_heat_tint) {
                    ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, Win10MetricCellBg(theme_mode_, mem_ratio, false));
                }
                RightAlignedText(FormatBytes(p.working_set_bytes).c_str());

                // Disk Column
                ImGui::TableNextColumn();
                const double disk_bps = p.io_read_bps + p.io_write_bps;
                if (prefs_.show_heat_tint) {
                    ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, Win10MetricCellBg(theme_mode_, disk_bps / (15.0 * 1024.0 * 1024.0), false));
                }
                RightAlignedText(FormatDiskMbPerSec(disk_bps).c_str());

                // Network Column (ETW per-process TCPIP/UDPIP throughput)
                ImGui::TableNextColumn();
                if (prefs_.show_heat_tint) {
                    ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, Win10MetricCellBg(theme_mode_, p.net_bps / (2.0 * 1024.0 * 1024.0), false));
                }
                RightAlignedText(FormatNetworkMbps(p.net_bps).c_str());

                // GPU Column (PDH per-process GPU Engine utilization)
                ImGui::TableNextColumn();
                if (prefs_.show_heat_tint) {
                    ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, Win10MetricCellBg(theme_mode_, p.gpu_percent / 35.0, false));
                }
                std::snprintf(num, sizeof(num), "%.0f%%", p.gpu_percent);
                if (p.gpu_percent > 0.05 && p.gpu_percent < 1.0) std::snprintf(num, sizeof(num), "%.1f%%", p.gpu_percent);
                RightAlignedText(num);

                // PID Column
                ImGui::TableNextColumn();
                std::snprintf(num, sizeof(num), "%u", p.pid);
                RightAlignedText(num);

                if (prefs_.detailed_process_columns) {
                    ImGui::TableNextColumn();
                    RightAlignedText(p.gpu_vram_bytes > 0 ? FormatBytes(p.gpu_vram_bytes).c_str() : "0 B");
                    ImGui::TableNextColumn();
                    RightAlignedText(FormatBytes(p.private_bytes).c_str());
                    ImGui::TableNextColumn();
                    std::snprintf(num, sizeof(num), "%u", p.thread_count);
                    RightAlignedText(num);
                    ImGui::TableNextColumn();
                    std::snprintf(num, sizeof(num), "%u", p.handle_count);
                    RightAlignedText(num);
                }
            }
        }
        ImGui::EndTable();
    }
    ImGui::PopStyleVar();

    if (active_sel != nullptr) {
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 6.0f);
        ImGui::AlignTextToFramePadding();
        ImGui::Text("%s", active_sel->display_name.c_str());
        ImGui::SameLine(0.0f, 6.0f);
        ImGui::TextDisabled("(%s, PID %u)", active_sel->name.c_str(), active_sel->pid);

        constexpr float gap = 6.0f;
        const float btns_w = 74.0f + 74.0f + 74.0f + 74.0f + 86.0f + 80.0f + gap * 5.0f;
        const float btns_x = ImGui::GetWindowContentRegionMax().x - btns_w;
        if (btns_x > ImGui::GetCursorPosX() + 10.0f) {
            ImGui::SameLine();
            ImGui::SetCursorPosX(btns_x);
        } else {
            ImGui::SameLine(0.0f, 12.0f);
        }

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

    constexpr ImGuiChildFlags card_flags =
        ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding;

    // 1. Hero CPU Card
    ImGui::BeginChild("##PerfCpuCard", ImVec2(0.0f, 0.0f), card_flags);
    {
        ImGui::TextColored(cpu_col, "CPU");
        ImGui::SameLine(0.0f, 10.0f);
        std::string meta = std::to_string(snap->core_cpu_percent.size()) + " Logical Processors";
        if (snap->cpu_current_mhz > 0) meta += "   |   " + std::to_string(snap->cpu_current_mhz) + " MHz";
        ImGui::TextDisabled("%s", meta.c_str());

        if (snap->cpu_temp_c >= 0) {
            char tbuf[32]{};
            std::snprintf(tbuf, sizeof(tbuf), "%d C", snap->cpu_temp_c);
            ImGui::SameLine(0.0f, 10.0f);
            DrawStatusPill(
                tbuf,
                snap->cpu_temp_c >= 80
                    ? ImVec4(0.86f, 0.22f, 0.20f, light ? 0.18f : 0.30f)
                    : ImVec4(cpu_col.x, cpu_col.y, cpu_col.z, light ? 0.14f : 0.22f),
                snap->cpu_temp_c >= 80
                    ? ImVec4(0.84f, 0.20f, 0.18f, 1.0f)
                    : cpu_col
            );
        }

        char hero[32]{};
        std::snprintf(hero, sizeof(hero), "%.1f%%", smooth_cpu_);
        const float hw = ImGui::CalcTextSize(hero).x;
        ImGui::SameLine();
        ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - hw);
        ImGui::TextColored(cpu_col, "%s", hero);

        DrawSmoothAreaChart("##CpuArea", snap->cpu_history, 100.0f, cpu_col, light, 82.0f);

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

    ImGui::Spacing();
    const float half_w = (ImGui::GetContentRegionAvail().x - 10.0f) * 0.5f;

    // 2. Memory + Graphics Row
    ImGui::BeginChild("##PerfRamCard", ImVec2(half_w, 0.0f), card_flags);
    {
        ImGui::TextColored(ram_col, "Memory");
        ImGui::SameLine(0.0f, 10.0f);
        ImGui::TextDisabled("%s / %s", FormatBytes(snap->memory.used_phys_bytes).c_str(), FormatBytes(snap->memory.total_phys_bytes).c_str());

        char hero[32]{};
        std::snprintf(hero, sizeof(hero), "%.1f%%", smooth_ram_);
        ImGui::SameLine();
        ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - ImGui::CalcTextSize(hero).x);
        ImGui::TextColored(ram_col, "%s", hero);

        DrawSmoothAreaChart("##RamArea", snap->ram_history, 100.0f, ram_col, light, 68.0f);
        ImGui::TextDisabled("Committed: %s / %s   |   Available: %s",
                            FormatBytes(snap->memory.used_commit_bytes).c_str(),
                            FormatBytes(snap->memory.total_commit_bytes).c_str(),
                            FormatBytes(snap->memory.avail_phys_bytes).c_str());
    }
    ImGui::EndChild();

    ImGui::SameLine(0.0f, 10.0f);

    ImGui::BeginChild("##PerfGpuCard", ImVec2(0.0f, 0.0f), card_flags);
    {
        ImGui::TextColored(gpu_col, "Graphics");
        if (snap->gpu.available) {
            ImGui::SameLine(0.0f, 10.0f);
            ImGui::TextDisabled("%s", snap->gpu.adapter_name.c_str());

            char hero[32]{};
            std::snprintf(hero, sizeof(hero), "%.1f%%", smooth_gpu_);
            ImGui::SameLine();
            ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - ImGui::CalcTextSize(hero).x);
            ImGui::TextColored(gpu_col, "%s", hero);

            DrawSmoothAreaChart("##GpuArea", snap->gpu_history, 100.0f, gpu_col, light, 68.0f);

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

    ImGui::Spacing();

    // 3. Network + Disk I/O Row
    ImGui::BeginChild("##PerfNetCard", ImVec2(half_w, 0.0f), card_flags);
    {
        ImGui::TextColored(net_col, "Network");
        ImGui::SameLine(0.0f, 10.0f);
        ImGui::TextDisabled("%u active adapter%s", snap->network.active_adapters, snap->network.active_adapters == 1 ? "" : "s");

        const std::string hero = "Down " + FormatNetworkMbps(snap->network.recv_bps) + "  /  Up " + FormatNetworkMbps(snap->network.sent_bps);
        ImGui::SameLine();
        ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - ImGui::CalcTextSize(hero.c_str()).x);
        ImGui::TextColored(net_col, "%s", hero.c_str());

        float peak = 10.0f;
        for (float v : snap->net_history_mbps) if (v > peak) peak = v;
        DrawSmoothAreaChart("##NetArea", snap->net_history_mbps, peak * 1.15f, net_col, light, 62.0f);
    }
    ImGui::EndChild();

    ImGui::SameLine(0.0f, 10.0f);

    ImGui::BeginChild("##PerfDiskCard", ImVec2(0.0f, 0.0f), card_flags);
    {
        ImGui::TextColored(dsk_col, "Disk I/O");
        ImGui::SameLine(0.0f, 10.0f);
        ImGui::TextDisabled("Total %s", FormatDiskMbPerSec(snap->total_disk_read_bps + snap->total_disk_write_bps).c_str());

        const std::string hero = "R " + FormatDiskMbPerSec(snap->total_disk_read_bps) + "  /  W " + FormatDiskMbPerSec(snap->total_disk_write_bps);
        ImGui::SameLine();
        ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - ImGui::CalcTextSize(hero.c_str()).x);
        ImGui::TextColored(dsk_col, "%s", hero.c_str());

        float peak = 10.0f;
        for (float v : snap->disk_history_mbps) if (v > peak) peak = v;
        DrawSmoothAreaChart("##DiskArea", snap->disk_history_mbps, peak * 1.15f, dsk_col, light, 62.0f);
    }
    ImGui::EndChild();
}

void Application::DrawHardwareTab(const SystemSnapshot* snap) {
    if (!hardware_loaded_) {
        hardware_profile_ = CollectHardwareProfile();
        hardware_loaded_ = true;
    }

    const bool light = (theme_mode_ == ThemeMode::Light);
    const ImVec4 accent = AccentImVec4(theme_mode_);
    const ImVec4 pill_bg(accent.x, accent.y, accent.z, light ? 0.13f : 0.20f);

    if (font_bold_ != nullptr) ImGui::PushFont(font_bold_);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("System Hardware");
    if (font_bold_ != nullptr) ImGui::PopFont();

    ImGui::SameLine(0.0f, 12.0f);
    ImGui::TextDisabled("Live user-mode hardware specification");

    const float btn_w = 96.0f;
    ImGui::SameLine();
    ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - btn_w);
    if (ImGui::Button("Refresh", ImVec2(btn_w, 26.0f))) hardware_profile_ = CollectHardwareProfile();
    ImGui::Spacing();

    constexpr ImGuiChildFlags card_flags =
        ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding;
    constexpr ImGuiWindowFlags no_scroll =
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;

    auto draw_card_header = [&](const char* title, const char* badge_text) {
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
        if (badge_text != nullptr && badge_text[0] != '\0') {
            ImGui::SameLine();
            const float bw = ImGui::CalcTextSize(badge_text).x + 14.0f;
            ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - bw);
            DrawStatusPill(badge_text, pill_bg, accent);
        }
        ImGui::Separator();
    };

    const float half_w = (ImGui::GetContentRegionAvail().x - 10.0f) * 0.5f;
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(6.0f, 3.0f));

    ImGui::BeginChild("##HwCpuCard", ImVec2(half_w, 0.0f), card_flags, no_scroll);
    {
        const auto& cpu = hardware_profile_.cpu;
        char cpu_badge[40]{};
        std::snprintf(cpu_badge, sizeof(cpu_badge), "%uC / %uT", cpu.physical_cores, cpu.logical_threads);
        draw_card_header("Processor", cpu_badge);

        if (ImGui::BeginTable("##CpuKv", 2, ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("Key", ImGuiTableColumnFlags_WidthFixed, 108.0f);
            ImGui::TableSetupColumn("Val", ImGuiTableColumnFlags_WidthStretch);
            const uint32_t cur_mhz = (snap != nullptr && snap->cpu_current_mhz > 0) ? snap->cpu_current_mhz : cpu.current_clock_mhz;
            DrawKeyValueRow("Model", cpu.brand.empty() ? "Unknown" : cpu.brand);
            DrawKeyValueRow("Clock Speed", "Base " + std::to_string(cpu.max_clock_mhz) + " MHz   |   Current " + std::to_string(cur_mhz) + " MHz");

            const int32_t cpu_temp = (snap != nullptr) ? snap->cpu_temp_c : -1;
            if (cpu_temp >= 0) {
                std::string temp_str = std::to_string(cpu_temp) + " C";
                if (snap != nullptr && snap->cpu_tjmax_c > 0) {
                    temp_str += "  (TjMax " + std::to_string(snap->cpu_tjmax_c) + " C)";
                }
                if (snap != nullptr && !snap->cpu_temp_source.empty()) {
                    temp_str += "  [" + snap->cpu_temp_source + "]";
                }
                DrawKeyValueRow("Temperature", temp_str);
            }
            DrawKeyValueRow("Cache", "L1 " + std::to_string(cpu.l1_cache_kb) + " KB   |   L2 " + std::to_string(cpu.l2_cache_kb) + " KB   |   L3 " + std::to_string(cpu.l3_cache_kb) + " KB");
            DrawKeyValueRow("Features", cpu.instruction_sets.empty() ? "Standard x64" : cpu.instruction_sets);
            ImGui::EndTable();
        }

        if (snap != nullptr && !snap->cpu_core_temps_c.empty()) {
            ImGui::Spacing();
            const size_t shown = std::min<size_t>(snap->cpu_core_temps_c.size(), 8);
            for (size_t i = 0; i < shown; ++i) {
                char ct[24]{};
                std::snprintf(ct, sizeof(ct), "C%zu: %dC", i, snap->cpu_core_temps_c[i]);
                DrawStatusPill(ct, pill_bg, accent);
                if (i + 1 < shown) ImGui::SameLine(0.0f, 4.0f);
            }
        }
    }
    ImGui::EndChild();

    ImGui::SameLine(0.0f, 10.0f);

    ImGui::BeginChild("##HwGpuCard", ImVec2(0.0f, 0.0f), card_flags, no_scroll);
    {
        const char* vendor_badge = "GPU";
        if (!hardware_profile_.gpus.empty()) {
            const uint32_t vid = hardware_profile_.gpus[0].vendor_id;
            if (vid == 0x1002) vendor_badge = "AMD Radeon";
            else if (vid == 0x10DE) vendor_badge = "NVIDIA";
            else if (vid == 0x8086) vendor_badge = "Intel";
        }
        draw_card_header("Graphics", vendor_badge);

        if (hardware_profile_.gpus.empty()) {
            ImGui::TextDisabled("No hardware GPU adapter enumerated.");
        } else if (ImGui::BeginTable("##GpuKv", 2, ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("Key", ImGuiTableColumnFlags_WidthFixed, 108.0f);
            ImGui::TableSetupColumn("Val", ImGuiTableColumnFlags_WidthStretch);
            const auto& g = hardware_profile_.gpus[0];
            char pci[64]{};
            std::snprintf(pci, sizeof(pci), "VEN_%04X & DEV_%04X (Rev %02X)", g.vendor_id, g.device_id, g.revision);
            DrawKeyValueRow("Adapter", g.name);
            DrawKeyValueRow("Driver", g.driver_version);
            DrawKeyValueRow("VRAM", "Dedicated " + FormatBytes(g.dedicated_vram_bytes) + "   |   Shared " + FormatBytes(g.shared_vram_bytes));
            DrawKeyValueRow("PCI ID", pci);
            if (snap != nullptr && snap->gpu.available && snap->gpu.has_sensors) {
                const std::string sens = FormatGpuSensorLine(snap->gpu);
                if (!sens.empty()) {
                    DrawKeyValueRow("Live Sensors", sens);
                }
            }
            ImGui::EndTable();
        }
    }
    ImGui::EndChild();

    ImGui::Spacing();

    const auto& sb = hardware_profile_.smbios;
    ImGui::BeginChild("##HwBoardCard", ImVec2(0.0f, 0.0f), card_flags, no_scroll);
    {
        draw_card_header("Motherboard & BIOS", sb.bios_version.empty() ? nullptr : sb.bios_version.c_str());
        if (ImGui::BeginTable("##BoardKv", 2, ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("Key", ImGuiTableColumnFlags_WidthFixed, 108.0f);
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
    }
    ImGui::EndChild();

    ImGui::Spacing();

    ImGui::BeginChild("##HwRamCard", ImVec2(half_w, 0.0f), card_flags, no_scroll);
    {
        char slot_badge[32]{};
        std::snprintf(slot_badge, sizeof(slot_badge), "%u / %u Slots", sb.populated_memory_slots, sb.total_memory_slots);
        draw_card_header("Memory Modules", slot_badge);

        if (sb.memory_sticks.empty()) {
            ImGui::TextDisabled("No SMBIOS memory device records exposed.");
        } else if (ImGui::BeginTable("##RamSticks", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("Slot", ImGuiTableColumnFlags_WidthFixed, 72.0f);
            ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, 52.0f);
            ImGui::TableSetupColumn("Size", ImGuiTableColumnFlags_WidthFixed, 70.0f);
            ImGui::TableSetupColumn("Speed / Module", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableHeadersRow();
            for (const auto& st : sb.memory_sticks) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn(); ImGui::TextUnformatted(st.locator.empty() ? "DIMM" : st.locator.c_str());
                ImGui::TableNextColumn(); ImGui::TextColored(accent, "%s", st.memory_type.c_str());
                ImGui::TableNextColumn();
                char sz_buf[32]{};
                std::snprintf(sz_buf, sizeof(sz_buf), "%llu MB", static_cast<unsigned long long>(st.size_mb));
                RightAlignedText(sz_buf);
                ImGui::TableNextColumn();
                ImGui::Text("%u MT/s  %s %s", st.speed_mts, st.manufacturer.c_str(), st.part_number.c_str());
            }
            ImGui::EndTable();
        }
    }
    ImGui::EndChild();

    ImGui::SameLine(0.0f, 10.0f);

    ImGui::BeginChild("##HwDiskCard", ImVec2(0.0f, 0.0f), card_flags, no_scroll);
    {
        char drv_badge[32]{};
        std::snprintf(drv_badge, sizeof(drv_badge), "%zu Drive%s", hardware_profile_.drives.size(), hardware_profile_.drives.size() == 1 ? "" : "s");
        draw_card_header("Storage Drives", drv_badge);

        if (hardware_profile_.drives.empty()) {
            ImGui::TextDisabled("No physical drives enumerated.");
        } else if (ImGui::BeginTable("##DrivesTable", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("Model", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("Bus", ImGuiTableColumnFlags_WidthFixed, 50.0f);
            ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, 44.0f);
            ImGui::TableSetupColumn("Capacity", ImGuiTableColumnFlags_WidthFixed, 82.0f);
            ImGui::TableHeadersRow();
            for (const auto& d : hardware_profile_.drives) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn(); ImGui::Text("#%u  %s", d.index, d.model.c_str());
                ImGui::TableNextColumn(); ImGui::TextColored(accent, "%s", d.bus_type.c_str());
                ImGui::TableNextColumn(); ImGui::TextUnformatted(d.media_type.c_str());
                ImGui::TableNextColumn(); RightAlignedText(FormatBytes(d.capacity_bytes).c_str());
            }
            ImGui::EndTable();
        }
    }
    ImGui::EndChild();

    ImGui::PopStyleVar();
}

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

    if (focus_search_next_) {
        ImGui::SetKeyboardFocusHere();
        focus_search_next_ = false;
    }
    ImGui::SetNextItemWidth(230.0f);
    ImGui::InputTextWithHint("##SvcFilter", "Search services...", service_filter_buf_, sizeof(service_filter_buf_));
    ImGui::SameLine(0.0f, 6.0f);
    if (ImGui::Button("Clear", ImVec2(52.0f, 0.0f))) service_filter_buf_[0] = '\0';

    ImGui::SameLine(0.0f, 10.0f);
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
    const std::string_view filter(service_filter_buf_);

    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(9.0f, 4.0f));
    if (ImGui::BeginTable("##ServicesTable", 5, ImGuiTableFlags_Resizable | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY, ImVec2(0.0f, 0.0f))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Service Name", ImGuiTableColumnFlags_WidthFixed, 196.0f);
        ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthFixed, 94.0f);
        ImGui::TableSetupColumn("PID", ImGuiTableColumnFlags_WidthFixed, 64.0f);
        ImGui::TableSetupColumn("Controls", ImGuiTableColumnFlags_WidthFixed, 158.0f);
        ImGui::TableSetupColumn("Description", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableHeadersRow();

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

            ImGui::TableNextRow(ImGuiTableRowFlags_None, 30.0f);

            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            if (font_bold_ != nullptr) ImGui::PushFont(font_bold_);
            ImGui::TextUnformatted(s.name.c_str());
            if (font_bold_ != nullptr) ImGui::PopFont();

            ImGui::TableNextColumn();
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 6.0f);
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
                if (ImGui::Button("Stop", ImVec2(62.0f, 23.0f))) {
                    StartServiceActionAsync(1, s.raw_name);
                }
                ImGui::SameLine(0.0f, 5.0f);
                if (ImGui::Button("Restart", ImVec2(72.0f, 23.0f))) {
                    StartServiceActionAsync(2, s.raw_name);
                }
            } else {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(accent.x, accent.y, accent.z, light ? 0.18f : 0.28f));
                if (ImGui::Button("Start", ImVec2(62.0f, 23.0f))) {
                    StartServiceActionAsync(0, s.raw_name);
                }
                ImGui::PopStyleColor();
            }
            ImGui::EndDisabled();
            ImGui::PopID();

            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("%s", s.display_name.c_str());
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

    if (focus_search_next_) {
        ImGui::SetKeyboardFocusHere();
        focus_search_next_ = false;
    }
    ImGui::SetNextItemWidth(230.0f);
    ImGui::InputTextWithHint("##StartupFilter", "Search startup apps...", startup_filter_buf_, sizeof(startup_filter_buf_));
    ImGui::SameLine(0.0f, 6.0f);
    if (ImGui::Button("Clear", ImVec2(52.0f, 0.0f))) startup_filter_buf_[0] = '\0';

    ImGui::SameLine(0.0f, 10.0f);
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
    const std::string_view filter(startup_filter_buf_);

    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(9.0f, 4.0f));
    if (ImGui::BeginTable("##StartupTable", 5, ImGuiTableFlags_Resizable | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY, ImVec2(0.0f, 0.0f))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Application", ImGuiTableColumnFlags_WidthFixed, 215.0f);
        ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthFixed, 96.0f);
        ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthFixed, 92.0f);
        ImGui::TableSetupColumn("Location", ImGuiTableColumnFlags_WidthFixed, 118.0f);
        ImGui::TableSetupColumn("Command / Path", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableHeadersRow();

        for (size_t i = 0; i < startup_items_.size(); ++i) {
            StartupItem& item = startup_items_[i];
            if (startup_filter_mode_ == StartupFilterMode::Enabled && !item.enabled) continue;
            if (startup_filter_mode_ == StartupFilterMode::Disabled && item.enabled) continue;
            if (!filter.empty() &&
                !ContainsIgnoreCaseAscii(item.name, filter) &&
                !ContainsIgnoreCaseAscii(item.command, filter)) {
                continue;
            }

            ImGui::TableNextRow(ImGuiTableRowFlags_None, 30.0f);

            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            if (font_bold_ != nullptr) ImGui::PushFont(font_bold_);
            ImGui::TextUnformatted(item.name.c_str());
            if (font_bold_ != nullptr) ImGui::PopFont();

            ImGui::TableNextColumn();
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 6.0f);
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
            if (!item.enabled) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(accent.x, accent.y, accent.z, light ? 0.18f : 0.28f));
            }
            if (ImGui::Button(item.enabled ? "Disable" : "Enable", ImVec2(76.0f, 23.0f))) {
                const bool target = !item.enabled;
                const ActionResult res = SetStartupItemEnabled(item, target);
                startup_ok_ = res.ok; startup_message_ = res.message;
                if (res.ok) item.enabled = target;
            }
            if (!item.enabled) ImGui::PopStyleColor();
            ImGui::PopID();

            ImGui::TableNextColumn();
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 6.0f);
            DrawStatusPill(StartupSourceLabel(item.source),
                ImVec4(accent.x, accent.y, accent.z, light ? 0.11f : 0.18f),
                light ? ImVec4(0.22f, 0.28f, 0.36f, 1.00f) : ImVec4(0.72f, 0.80f, 0.88f, 1.00f));

            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("%s", item.command.c_str());
        }
        ImGui::EndTable();
    }
    ImGui::PopStyleVar();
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
        if (ImGui::Button("Cancel", ImVec2(96.0f, 26.0f))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void Application::DrawSettingsTab() {
    const bool light = (theme_mode_ == ThemeMode::Light);
    const ImVec4 accent = AccentImVec4(theme_mode_);
    const ImVec4 pill_bg(accent.x, accent.y, accent.z, light ? 0.13f : 0.20f);

    if (font_bold_ != nullptr) ImGui::PushFont(font_bold_);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Settings");
    if (font_bold_ != nullptr) ImGui::PopFont();
    ImGui::SameLine(0.0f, 12.0f);
    ImGui::TextDisabled("Appearance, updates, and Windows integration");
    ImGui::Spacing();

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
            const ImU32 bdr = selected
                ? ImGui::GetColorU32(accent)
                : ImGui::GetColorU32(ImGuiCol_Border);

            dl->AddRectFilled(p0, p1, ImGui::GetColorU32(bg), 8.0f);
            dl->AddRect(p0, p1, bdr, 8.0f, 0, selected ? 1.8f : 1.0f);

            // Mini window swatch on left
            const ImVec2 s0(p0.x + 12.0f, p0.y + 14.0f);
            const ImVec2 s1(s0.x + 68.0f, s0.y + 56.0f);
            dl->AddRectFilled(s0, s1, ImGui::GetColorU32(prev_bg), 5.0f);
            dl->AddRectFilled(s0, ImVec2(s1.x, s0.y + 14.0f), ImGui::GetColorU32(prev_bar), 5.0f, ImDrawFlags_RoundCornersTop);
            dl->AddRectFilled(ImVec2(s0.x + 6.0f, s0.y + 20.0f), ImVec2(s1.x - 6.0f, s0.y + 30.0f), ImGui::GetColorU32(prev_row), 2.0f);
            dl->AddRectFilled(ImVec2(s0.x + 6.0f, s0.y + 35.0f), ImVec2(s1.x - 16.0f, s0.y + 45.0f), ImGui::GetColorU32(prev_row), 2.0f);
            dl->AddRect(s0, s1, ImGui::GetColorU32(ImGuiCol_Border), 5.0f, 0, 1.0f);

            // Title & subtitle
            const float tx = s1.x + 14.0f;
            if (font_bold_ != nullptr) ImGui::PushFont(font_bold_);
            dl->AddText(ImVec2(tx, p0.y + 20.0f), ImGui::GetColorU32(ImGuiCol_Text), title);
            if (font_bold_ != nullptr) ImGui::PopFont();
            dl->AddText(ImVec2(tx, p0.y + 42.0f), ImGui::GetColorU32(ImGuiCol_TextDisabled), subtitle);

            if (selected) {
                dl->AddCircleFilled(ImVec2(p1.x - 14.0f, p0.y + 14.0f), 4.5f, ImGui::GetColorU32(accent));
            }
            if (clicked) SetTheme(mode, true);
        };

        draw_theme_card("##ThLight", "Windows 10 Light", "Clean classic white", ThemeMode::Light,
                        ImVec4(1.00f, 1.00f, 1.00f, 1.0f), ImVec4(0.92f, 0.93f, 0.95f, 1.0f), ImVec4(1.00f, 0.96f, 0.82f, 1.0f));
        ImGui::SameLine(0.0f, card_gap);
        draw_theme_card("##ThSlate", "Slate Dark", "Soft blue-gray dark", ThemeMode::Slate,
                        ImVec4(0.08f, 0.09f, 0.12f, 1.0f), ImVec4(0.05f, 0.06f, 0.08f, 1.0f), ImVec4(0.16f, 0.22f, 0.28f, 1.0f));
        ImGui::SameLine(0.0f, card_gap);
        draw_theme_card("##ThOled", "OLED Dark", "True pitch black", ThemeMode::OledDark,
                        ImVec4(0.00f, 0.00f, 0.00f, 1.0f), ImVec4(0.03f, 0.04f, 0.05f, 1.0f), ImVec4(0.10f, 0.22f, 0.26f, 1.0f));
    }
    ImGui::EndChild();

    ImGui::Spacing();
    const float half_w = (ImGui::GetContentRegionAvail().x - 12.0f) * 0.5f;

    // 2. Updates + Default Task Manager side by side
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

    // Default Task Manager (IFEO) Card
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

    // 3. System & Engine Diagnostics Card (clean pill badges)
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
