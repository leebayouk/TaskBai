#include "app.hpp"
#include "metrics.hpp"
#include "version.hpp"
#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"
#include <algorithm>
#include <cstdio>
#include <string>

namespace taskbai {
namespace {
struct PriorityOption { const char* label; uint32_t value; };
constexpr PriorityOption kPriorityOptions[] = {
    {"Idle", kPriorityIdle}, {"Below Normal", kPriorityBelowNormal}, {"Normal", kPriorityNormal},
    {"Above Normal", kPriorityAboveNormal}, {"High", kPriorityHigh}, {"Realtime", kPriorityRealtime},
};
}  // namespace

Application::Application(AppWindow& window, Dx11Context& dx11, SnapshotEngine& snapshot_engine, ProcessInspector& inspector,
                         const PrivilegeStatus& priv_status, const LaunchOptions& launch_opts, void* wake_event_handle)
    : window_(window), dx11_(dx11), snapshot_engine_(snapshot_engine), inspector_(inspector),
      priv_status_(priv_status), launch_opts_(launch_opts), wake_event_(wake_event_handle) {
    theme_mode_ = LoadSavedThemeMode();
    ifeo_status_ = QueryIfeoStatus();
    SyncPollingScope();
}
Application::~Application() { ShutdownImGui(); }

bool Application::InitializeImGui() {
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.IniFilename = nullptr;
    SetTheme(theme_mode_, false);
    if (!ImGui_ImplWin32_Init(window_.Handle())) { ImGui::DestroyContext(); return false; }
    if (!ImGui_ImplDX11_Init(dx11_.Device(), dx11_.Context())) { ImGui_ImplWin32_Shutdown(); ImGui::DestroyContext(); return false; }
    imgui_initialized_ = true;
    return true;
}
void Application::ShutdownImGui() {
    if (!imgui_initialized_) return;
    ImGui_ImplDX11_Shutdown(); ImGui_ImplWin32_Shutdown(); ImGui::DestroyContext(); imgui_initialized_ = false;
}
void Application::SetTheme(ThemeMode mode, bool persist) {
    theme_mode_ = mode; ApplyImGuiTheme(mode, clear_color_);
    if (persist) SaveThemeMode(mode);
}
void Application::SyncPollingScope() {
    const bool want_gpu = (active_tab_ == ActiveTab::Performance || active_tab_ == ActiveTab::Hardware);
    snapshot_engine_.SetGpuPollingScope(want_gpu, want_gpu);
}
void Application::SetStatusBanner(const ActionResult& res) { status_ok_ = res.ok; status_message_ = res.message; }
void Application::OpenAffinityDialog(uint32_t pid, const std::string& name) {
    uint64_t pm = 0, sm = 0;
    if (!QueryTargetAffinity(pid, pm, sm)) { SetStatusBanner({false, "Unable to query CPU affinity."}); return; }
    affinity_pid_ = pid; affinity_proc_name_ = name; affinity_proc_mask_ = pm; affinity_sys_mask_ = sm; open_affinity_popup_ = true;
}
std::vector<ProcessNodeRef> Application::BuildNodeRefs(const SystemSnapshot& snap) const {
    std::vector<ProcessNodeRef> refs; refs.reserve(snap.processes.size());
    for (size_t i = 0; i < snap.processes.size(); ++i) refs.push_back(ProcessNodeRef{snap.processes[i].pid, snap.processes[i].parent_pid, i});
    return refs;
}

int Application::Run() {
    MSG msg{}; bool running = true; int burst_frames = 3;
    while (running) {
        const bool minimized = window_.IsMinimized();
        snapshot_engine_.SetWindowMinimized(minimized);
        if (minimized || occluded_) {
            if (occluded_ && !minimized && dx11_.Present(false) == PresentStatus::Ok) { occluded_ = false; burst_frames = 2; }
            if (wake_event_ != nullptr) { HANDLE h = static_cast<HANDLE>(wake_event_); MsgWaitForMultipleObjects(1, &h, FALSE, 250, QS_ALLINPUT); }
            else WaitMessage();
        } else if (burst_frames <= 0) {
            if (wake_event_ != nullptr) {
                HANDLE h = static_cast<HANDLE>(wake_event_);
                if (MsgWaitForMultipleObjects(1, &h, FALSE, INFINITE, QS_ALLINPUT) == WAIT_OBJECT_0) burst_frames = 2;
            } else WaitMessage();
        }

        bool saw_message = false;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            saw_message = true; TranslateMessage(&msg); DispatchMessageW(&msg);
            if (msg.message == WM_QUIT) running = false;
        }
        if (!running) break;
        if (saw_message) burst_frames = std::max(burst_frames, 3);
        if (window_.IsMinimized() || occluded_) continue;

        uint32_t nw = 0, nh = 0;
        if (window_.ConsumePendingResize(nw, nh)) { dx11_.Resize(nw, nh); burst_frames = std::max(burst_frames, 2); }
        if (burst_frames > 0) {
            RenderFrame(); --burst_frames;
            const PresentStatus st = dx11_.Present(true);
            if (st == PresentStatus::Occluded) occluded_ = true;
            else if (st == PresentStatus::DeviceLost) {
                RECT rc{}; GetClientRect(window_.Handle(), &rc);
                const uint32_t w = static_cast<uint32_t>(rc.right - rc.left), h = static_cast<uint32_t>(rc.bottom - rc.top);
                if (w > 0 && h > 0) { ShutdownImGui(); if (dx11_.Initialize(window_.Handle(), w, h)) { InitializeImGui(); burst_frames = 2; } }
            }
        }
    }
    return static_cast<int>(msg.wParam);
}

void Application::RenderFrame() {
    const std::shared_ptr<const SystemSnapshot> snap = snapshot_engine_.LatestSnapshot();
    ImGui_ImplDX11_NewFrame(); ImGui_ImplWin32_NewFrame(); ImGui::NewFrame();
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos); ImGui::SetNextWindowSize(vp->Size);
    constexpr ImGuiWindowFlags root_flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    if (ImGui::Begin("##TaskBaiRoot", nullptr, root_flags)) {
        DrawTitleBar(snap.get());
        DrawNavBar(snap.get());
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14.0f, 10.0f));
        ImGui::BeginChild("##ContentArea", ImVec2(0.0f, 0.0f), false);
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
        ImGui::PopStyleVar();
    }
    ImGui::End();
    ImGui::PopStyleVar();
    ImGui::Render();
    dx11_.BeginFrame(clear_color_);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
}

void Application::DrawTitleBar(const SystemSnapshot* snap) {
    constexpr float kBarHeight = 38.0f;
    window_.SetTitleBarHeight(static_cast<int>(kBarHeight));
    window_.SetTitleBarButtonsWidth(262);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, theme_mode_ == ThemeMode::OledDark ? ImVec4(0.015f, 0.018f, 0.024f, 1.0f) : ImVec4(0.043f, 0.050f, 0.062f, 1.0f));
    ImGui::BeginChild("##TitleBar", ImVec2(0.0f, kBarHeight), false, ImGuiWindowFlags_NoScrollbar);
    ImGui::SetCursorPos(ImVec2(14.0f, 10.0f));
    ImGui::Text("TaskBai"); ImGui::SameLine(); ImGui::TextDisabled("v%s", kVersionString);
    if (priv_status_.is_elevated) { ImGui::SameLine(); ImGui::TextColored(ImVec4(0.45f, 0.80f, 0.98f, 1.0f), "[Admin]"); }
    if (priv_status_.has_debug_privilege) { ImGui::SameLine(); ImGui::TextColored(ImVec4(0.38f, 0.82f, 0.58f, 1.0f), "[SeDebug]"); }
    if (launch_opts_.launched_via_ifeo) { ImGui::SameLine(); ImGui::TextColored(ImVec4(0.95f, 0.78f, 0.35f, 1.0f), "[IFEO]"); }
    if (snap != nullptr) {
        ImGui::SameLine(0.0f, 14.0f);
        ImGui::TextDisabled("CPU %.1f%%  |  RAM %s / %s (%.0f%%)  |  %u procs", snap->total_cpu_percent,
            FormatBytes(snap->memory.used_phys_bytes).c_str(), FormatBytes(snap->memory.total_phys_bytes).c_str(),
            snap->memory.memory_load_percent, snap->total_processes);
    }
    const float start_x = ImGui::GetWindowWidth() - (54.0f + 62.0f + 36.0f * 3.0f + 4.0f * 5.0f + 8.0f);
    ImGui::SetCursorPos(ImVec2(start_x, 6.0f));
    const bool pinned = window_.IsAlwaysOnTop();
    if (pinned) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14f, 0.38f, 0.42f, 1.0f));
    if (ImGui::Button(pinned ? "Pinned" : "Pin", ImVec2(54.0f, 26.0f))) window_.SetAlwaysOnTop(!pinned);
    if (pinned) ImGui::PopStyleColor();
    ImGui::SameLine(0.0f, 4.0f);
    if (ImGui::Button(theme_mode_ == ThemeMode::OledDark ? "OLED" : "Slate", ImVec2(62.0f, 26.0f))) SetTheme(theme_mode_ == ThemeMode::OledDark ? ThemeMode::Slate : ThemeMode::OledDark, true);
    ImGui::SameLine(0.0f, 8.0f);
    if (ImGui::Button("_", ImVec2(36.0f, 26.0f))) window_.Minimize();
    ImGui::SameLine(0.0f, 4.0f);
    if (ImGui::Button(window_.IsMaximized() ? "[]" : "[+]", ImVec2(36.0f, 26.0f))) window_.ToggleMaximize();
    ImGui::SameLine(0.0f, 4.0f);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.75f, 0.20f, 0.24f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.60f, 0.14f, 0.18f, 1.0f));
    if (ImGui::Button("X", ImVec2(36.0f, 26.0f))) window_.Close();
    ImGui::PopStyleColor(2);
    ImGui::EndChild();
    ImGui::PopStyleColor();
}

void Application::DrawNavBar(const SystemSnapshot* snap) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, theme_mode_ == ThemeMode::OledDark ? ImVec4(0.025f, 0.030f, 0.038f, 1.0f) : ImVec4(0.065f, 0.075f, 0.092f, 1.0f));
    ImGui::BeginChild("##NavBar", ImVec2(0.0f, 38.0f), false, ImGuiWindowFlags_NoScrollbar);
    ImGui::SetCursorPos(ImVec2(12.0f, 6.0f));
    auto draw_tab = [this](const char* label, ActiveTab tab, float w) {
        const bool sel = (active_tab_ == tab);
        if (sel) ImGui::PushStyleColor(ImGuiCol_Button, theme_mode_ == ThemeMode::OledDark ? ImVec4(0.10f, 0.25f, 0.31f, 1.0f) : ImVec4(0.18f, 0.30f, 0.48f, 1.0f));
        if (ImGui::Button(label, ImVec2(w, 26.0f))) {
            active_tab_ = tab; SyncPollingScope();
            if (tab == ActiveTab::Hardware && !hardware_loaded_) { hardware_profile_ = CollectHardwareProfile(); hardware_loaded_ = true; }
            else if (tab == ActiveTab::Startup && !startup_loaded_) { startup_items_ = EnumerateStartupItems(); startup_loaded_ = true; }
            else if (tab == ActiveTab::Settings) ifeo_status_ = QueryIfeoStatus();
        }
        if (sel) ImGui::PopStyleColor();
        ImGui::SameLine(0.0f, 5.0f);
    };
    draw_tab("Processes", ActiveTab::Processes, 94.0f);
    draw_tab("Performance", ActiveTab::Performance, 102.0f);
    draw_tab("Hardware", ActiveTab::Hardware, 88.0f);
    draw_tab("Startup", ActiveTab::Startup, 78.0f);
    draw_tab("Inspector", ActiveTab::Inspector, 88.0f);
    draw_tab("Settings", ActiveTab::Settings, 82.0f);

    ImGui::SameLine(0.0f, 14.0f);
    const bool paused = snapshot_engine_.IsPaused();
    if (ImGui::Button(paused ? "Resume" : "Pause", ImVec2(66.0f, 26.0f))) snapshot_engine_.SetPaused(!paused);
    ImGui::SameLine(0.0f, 5.0f);
    const uint32_t cur_ms = snapshot_engine_.IntervalMs();
    for (auto [lbl, ms] : {std::pair{"0.5s", 500u}, std::pair{"1s", 1000u}, std::pair{"2s", 2000u}}) {
        if (cur_ms == ms) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14f, 0.34f, 0.27f, 1.0f));
        if (ImGui::Button(lbl, ImVec2(44.0f, 26.0f))) snapshot_engine_.SetIntervalMs(ms);
        if (cur_ms == ms) ImGui::PopStyleColor();
        ImGui::SameLine(0.0f, 4.0f);
    }
    if (snap != nullptr) { ImGui::SameLine(0.0f, 10.0f); ImGui::TextDisabled("Threads: %u  |  Handles: %u", snap->total_threads, snap->total_handles); }
    ImGui::EndChild();
    ImGui::PopStyleColor();
}

void Application::RebuildDisplayRows(const SystemSnapshot& snap) {
    display_rows_.clear();
    const std::string_view filter(filter_buf_);
    if (tree_view_ && filter.empty()) {
        display_rows_ = BuildProcessTreeRows(BuildNodeRefs(snap));
        cached_sequence_ = snap.sequence; rows_dirty_ = false; return;
    }
    std::vector<size_t> filtered; filtered.reserve(snap.processes.size());
    for (size_t i = 0; i < snap.processes.size(); ++i) {
        const ProcessEntry& p = snap.processes[i];
        if (!filter.empty() && !ContainsIgnoreCaseAscii(p.name, filter) && !ContainsIgnoreCaseAscii(std::to_string(p.pid), filter)) continue;
        filtered.push_back(i);
    }
    const auto& procs = snap.processes;
    std::stable_sort(filtered.begin(), filtered.end(), [&](size_t ai, size_t bi) {
        const ProcessEntry &a = procs[ai], &b = procs[bi]; int cmp = 0;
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
    cached_sequence_ = snap.sequence; rows_dirty_ = false;
}

void Application::DrawProcessesTab(const SystemSnapshot* snap) {
    ImGui::SetNextItemWidth(250.0f);
    if (ImGui::InputTextWithHint("##Filter", "Filter by name or PID...", filter_buf_, sizeof(filter_buf_))) rows_dirty_ = true;
    ImGui::SameLine();
    if (ImGui::Button("Clear") && filter_buf_[0] != '\0') { filter_buf_[0] = '\0'; rows_dirty_ = true; }
    ImGui::SameLine();
    if (tree_view_) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14f, 0.34f, 0.42f, 1.0f));
    if (ImGui::Button(tree_view_ ? "Tree View: ON" : "Tree View: OFF")) { tree_view_ = !tree_view_; rows_dirty_ = true; }
    if (tree_view_) ImGui::PopStyleColor();
    if (snap == nullptr) { ImGui::Spacing(); ImGui::TextDisabled("Collecting initial NT system snapshot..."); return; }
    ImGui::SameLine(0.0f, 12.0f); ImGui::TextDisabled("%zu / %u", display_rows_.size(), snap->total_processes);
    if (!status_message_.empty()) {
        ImGui::SameLine(0.0f, 14.0f);
        ImGui::TextColored(status_ok_ ? ImVec4(0.38f, 0.82f, 0.58f, 1.0f) : ImVec4(0.95f, 0.45f, 0.35f, 1.0f), "%s", status_message_.c_str());
    }
    if (rows_dirty_ || cached_sequence_ != snap->sequence) RebuildDisplayRows(*snap);

    ImGuiTableFlags tf = ImGuiTableFlags_Resizable | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingFixedFit;
    if (!tree_view_ || filter_buf_[0] != '\0') tf |= ImGuiTableFlags_Sortable;
    if (ImGui::BeginTable("##ProcessTable", 9, tf, ImVec2(0.0f, ImGui::GetContentRegionAvail().y - 38.0f))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 0.0f, static_cast<ImGuiID>(ProcessSortColumn::Name));
        ImGui::TableSetupColumn("PID", ImGuiTableColumnFlags_WidthFixed, 68.0f, static_cast<ImGuiID>(ProcessSortColumn::Pid));
        ImGui::TableSetupColumn("CPU %", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_DefaultSort | ImGuiTableColumnFlags_PreferSortDescending, 74.0f, static_cast<ImGuiID>(ProcessSortColumn::Cpu));
        ImGui::TableSetupColumn("Working Set", ImGuiTableColumnFlags_WidthFixed, 96.0f, static_cast<ImGuiID>(ProcessSortColumn::WorkingSet));
        ImGui::TableSetupColumn("Private Bytes", ImGuiTableColumnFlags_WidthFixed, 98.0f, static_cast<ImGuiID>(ProcessSortColumn::PrivateBytes));
        ImGui::TableSetupColumn("Threads", ImGuiTableColumnFlags_WidthFixed, 66.0f, static_cast<ImGuiID>(ProcessSortColumn::Threads));
        ImGui::TableSetupColumn("Handles", ImGuiTableColumnFlags_WidthFixed, 70.0f, static_cast<ImGuiID>(ProcessSortColumn::Handles));
        ImGui::TableSetupColumn("I/O Read/s", ImGuiTableColumnFlags_WidthFixed, 90.0f, static_cast<ImGuiID>(ProcessSortColumn::IoRead));
        ImGui::TableSetupColumn("I/O Write/s", ImGuiTableColumnFlags_WidthFixed, 90.0f, static_cast<ImGuiID>(ProcessSortColumn::IoWrite));
        ImGui::TableHeadersRow();
        if (ImGuiTableSortSpecs* ss = ImGui::TableGetSortSpecs(); ss && ss->SpecsDirty && ss->SpecsCount > 0) {
            sort_column_ = static_cast<ProcessSortColumn>(ss->Specs[0].ColumnUserID);
            sort_ascending_ = (ss->Specs[0].SortDirection == ImGuiSortDirection_Ascending);
            ss->SpecsDirty = false; RebuildDisplayRows(*snap);
        }
        ImGuiListClipper clipper; clipper.Begin(static_cast<int>(display_rows_.size()));
        while (clipper.Step()) {
            for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
                const TreeDisplayRow& disp = display_rows_[static_cast<size_t>(row)];
                const ProcessEntry& p = snap->processes[disp.original_index];
                ImGui::TableNextRow(); ImGui::TableNextColumn();
                ImGui::PushID(static_cast<int>(p.pid));
                std::string label;
                if (disp.depth > 0) { label.assign(static_cast<size_t>(disp.depth) * 2, ' '); label += "|- "; }
                label += p.name;
                if (ImGui::Selectable(label.c_str(), has_selection_ && selected_pid_ == p.pid, ImGuiSelectableFlags_SpanAllColumns)) {
                    selected_pid_ = p.pid; has_selection_ = true;
                }
                if (ImGui::BeginPopupContextItem("ProcCtx")) {
                    selected_pid_ = p.pid; has_selection_ = true;
                    if (ImGui::MenuItem("Inspect (Path, PEB, Modules, Handles)")) { inspector_.RequestInspect(p.pid); active_tab_ = ActiveTab::Inspector; SyncPollingScope(); }
                    ImGui::Separator();
                    if (ImGui::MenuItem("Open File Location")) SetStatusBanner(OpenTargetFileLocation(p.pid));
                    if (ImGui::MenuItem("Copy Full Path")) { std::string path; if (QueryTargetImagePath(p.pid, path)) { ImGui::SetClipboardText(path.c_str()); SetStatusBanner({true, "Copied image path."}); } else SetStatusBanner({false, "Unable to query path."}); }
                    if (ImGui::MenuItem("Copy Command Line")) { std::string cmd; if (QueryTargetCommandLine(p.pid, cmd)) { ImGui::SetClipboardText(cmd.c_str()); SetStatusBanner({true, "Copied command line."}); } else SetStatusBanner({false, "Unable to read PEB command line."}); }
                    if (ImGui::MenuItem("Restart Process")) { SetStatusBanner(RestartTargetProcess(p.pid)); snapshot_engine_.RequestImmediateRefresh(); }
                    ImGui::Separator();
                    if (ImGui::MenuItem("Enable Efficiency Mode (EcoQoS)")) SetStatusBanner(SetTargetEfficiencyMode(p.pid, true));
                    if (ImGui::MenuItem("Disable Efficiency Mode")) SetStatusBanner(SetTargetEfficiencyMode(p.pid, false));
                    if (ImGui::MenuItem("Suspend")) SetStatusBanner(SuspendTargetProcess(p.pid));
                    if (ImGui::MenuItem("Resume")) SetStatusBanner(ResumeTargetProcess(p.pid));
                    if (ImGui::BeginMenu("Set Priority")) {
                        uint32_t cur = 0; const bool hp = QueryTargetPriority(p.pid, cur);
                        for (const auto& opt : kPriorityOptions) if (ImGui::MenuItem(opt.label, nullptr, hp && cur == opt.value)) SetStatusBanner(SetTargetPriority(p.pid, opt.value));
                        ImGui::EndMenu();
                    }
                    if (ImGui::MenuItem("Set CPU Affinity...")) OpenAffinityDialog(p.pid, p.name);
                    ImGui::Separator();
                    if (ImGui::MenuItem("Terminate Process")) { SetStatusBanner(TerminateTargetProcess(p.pid)); snapshot_engine_.RequestImmediateRefresh(); }
                    if (ImGui::MenuItem("End Process Tree")) { SetStatusBanner(TerminateTargetProcessTree(BuildNodeRefs(*snap), p.pid)); snapshot_engine_.RequestImmediateRefresh(); }
                    ImGui::EndPopup();
                }
                ImGui::PopID();
                ImGui::TableNextColumn(); ImGui::Text("%u", p.pid);
                ImGui::TableNextColumn();
                if (p.cpu_percent >= 25.0) ImGui::TextColored(ImVec4(0.95f, 0.45f, 0.35f, 1.0f), "%.1f%%", p.cpu_percent);
                else if (p.cpu_percent >= 5.0) ImGui::TextColored(ImVec4(0.95f, 0.80f, 0.35f, 1.0f), "%.1f%%", p.cpu_percent);
                else ImGui::Text("%.1f%%", p.cpu_percent);
                ImGui::TableNextColumn(); ImGui::TextUnformatted(FormatBytes(p.working_set_bytes).c_str());
                ImGui::TableNextColumn(); ImGui::TextUnformatted(FormatBytes(p.private_bytes).c_str());
                ImGui::TableNextColumn(); ImGui::Text("%u", p.thread_count);
                ImGui::TableNextColumn(); ImGui::Text("%u", p.handle_count);
                ImGui::TableNextColumn(); ImGui::TextUnformatted(FormatBytesPerSec(p.io_read_bps).c_str());
                ImGui::TableNextColumn(); ImGui::TextUnformatted(FormatBytesPerSec(p.io_write_bps).c_str());
            }
        }
        ImGui::EndTable();
    }

    ImGui::Separator();
    if (has_selection_) {
        const ProcessEntry* sel = nullptr;
        for (const auto& p : snap->processes) if (p.pid == selected_pid_) { sel = &p; break; }
        if (sel != nullptr) {
            ImGui::Text("PID %u (%s)", sel->pid, sel->name.c_str()); ImGui::SameLine(0.0f, 12.0f);
            if (ImGui::Button("Inspect")) { inspector_.RequestInspect(sel->pid); active_tab_ = ActiveTab::Inspector; SyncPollingScope(); }
            ImGui::SameLine(); if (ImGui::Button("EcoQoS")) SetStatusBanner(SetTargetEfficiencyMode(sel->pid, true));
            ImGui::SameLine(); if (ImGui::Button("Suspend")) SetStatusBanner(SuspendTargetProcess(sel->pid));
            ImGui::SameLine(); if (ImGui::Button("Resume")) SetStatusBanner(ResumeTargetProcess(sel->pid));
            ImGui::SameLine(); if (ImGui::Button("Affinity")) OpenAffinityDialog(sel->pid, sel->name);
            ImGui::SameLine();
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.55f, 0.16f, 0.18f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.72f, 0.22f, 0.24f, 1.0f));
            if (ImGui::Button("Terminate")) { SetStatusBanner(TerminateTargetProcess(sel->pid)); snapshot_engine_.RequestImmediateRefresh(); }
            ImGui::SameLine();
            if (ImGui::Button("End Tree")) { SetStatusBanner(TerminateTargetProcessTree(BuildNodeRefs(*snap), sel->pid)); snapshot_engine_.RequestImmediateRefresh(); }
            ImGui::PopStyleColor(2);
        } else ImGui::TextDisabled("Selected PID %u has exited.", selected_pid_);
    } else ImGui::TextDisabled("Right-click any process for End Tree, EcoQoS, Restart, Open Location, Copy Path/Cmdline, Priority, Affinity, and Inspector.");
}

void Application::DrawPerformanceTab(const SystemSnapshot* snap) {
    if (snap == nullptr) { ImGui::TextDisabled("Waiting for first performance snapshot..."); return; }
    ImGui::Text("CPU Utilization: %.1f%% (%zu logical processors%s)", snap->total_cpu_percent, snap->core_cpu_percent.size(),
                snap->cpu_current_mhz > 0 ? (", " + std::to_string(snap->cpu_current_mhz) + " MHz").c_str() : "");
    if (!snap->cpu_history.empty()) ImGui::PlotLines("##CpuHist", snap->cpu_history.data(), static_cast<int>(snap->cpu_history.size()), 0, nullptr, 0.0f, 100.0f, ImVec2(-1.0f, 84.0f));
    if (!snap->core_cpu_percent.empty()) {
        const int cols = std::min<int>(4, static_cast<int>(snap->core_cpu_percent.size()));
        if (ImGui::BeginTable("##CoreGrid", cols, ImGuiTableFlags_SizingStretchSame)) {
            for (size_t i = 0; i < snap->core_cpu_percent.size(); ++i) {
                ImGui::TableNextColumn(); char lbl[48]{}; std::snprintf(lbl, sizeof(lbl), "Core %zu: %.0f%%", i, snap->core_cpu_percent[i]);
                ImGui::ProgressBar(static_cast<float>(snap->core_cpu_percent[i] / 100.0), ImVec2(-1.0f, 16.0f), lbl);
            }
            ImGui::EndTable();
        }
    }
    ImGui::Spacing(); ImGui::Separator(); ImGui::Spacing();
    ImGui::Text("Physical Memory: %s / %s (%.1f%%)   |   Commit: %s / %s",
        FormatBytes(snap->memory.used_phys_bytes).c_str(), FormatBytes(snap->memory.total_phys_bytes).c_str(), snap->memory.memory_load_percent,
        FormatBytes(snap->memory.used_commit_bytes).c_str(), FormatBytes(snap->memory.total_commit_bytes).c_str());
    ImGui::ProgressBar(static_cast<float>(snap->memory.memory_load_percent / 100.0), ImVec2(-1.0f, 18.0f));
    if (!snap->ram_history.empty()) ImGui::PlotLines("##RamHist", snap->ram_history.data(), static_cast<int>(snap->ram_history.size()), 0, nullptr, 0.0f, 100.0f, ImVec2(-1.0f, 72.0f));
    ImGui::Spacing(); ImGui::Separator(); ImGui::Spacing();
    if (snap->gpu.available) {
        ImGui::Text("GPU: %s   |   Load: %.1f%%", snap->gpu.adapter_name.c_str(), snap->gpu.utilization_percent);
        if (snap->gpu.has_sensors) {
            ImGui::SameLine(0.0f, 16.0f);
            ImGui::TextColored(ImVec4(0.38f, 0.84f, 0.94f, 1.0f), "Temp: %d C  |  Core: %d MHz  |  Mem: %d MHz", snap->gpu.temperature_c, snap->gpu.core_clock_mhz, snap->gpu.mem_clock_mhz);
        }
        if (!snap->gpu_history.empty()) ImGui::PlotLines("##GpuHist", snap->gpu_history.data(), static_cast<int>(snap->gpu_history.size()), 0, nullptr, 0.0f, 100.0f, ImVec2(-1.0f, 72.0f));
        const double vram_pct = snap->gpu.vram_dedicated_bytes > 0 ? (static_cast<double>(snap->gpu.vram_used_bytes) / static_cast<double>(snap->gpu.vram_dedicated_bytes)) * 100.0 : 0.0;
        ImGui::Text("Dedicated VRAM: %s / %s (%.1f%%)   |   Shared Used: %s / %s",
            FormatBytes(snap->gpu.vram_used_bytes).c_str(), FormatBytes(snap->gpu.vram_dedicated_bytes).c_str(), vram_pct,
            FormatBytes(snap->gpu.shared_used_bytes).c_str(), FormatBytes(snap->gpu.shared_total_bytes).c_str());
        ImGui::ProgressBar(static_cast<float>(std::clamp(vram_pct / 100.0, 0.0, 1.0)), ImVec2(-1.0f, 18.0f));
    } else ImGui::TextDisabled("No hardware DXGI GPU adapter detected.");
}

void Application::DrawHardwareTab(const SystemSnapshot* snap) {
    if (!hardware_loaded_) { hardware_profile_ = CollectHardwareProfile(); hardware_loaded_ = true; }
    if (ImGui::Button("Refresh Hardware Info")) hardware_profile_ = CollectHardwareProfile();
    ImGui::SameLine(); ImGui::TextDisabled("100%% user-mode hardware specs (CPUID, DXGI, SMBIOS, IOCTL, AMD ADL / NVIDIA NVAPI).");
    ImGui::Separator();

    ImGui::TextColored(ImVec4(0.38f, 0.84f, 0.94f, 1.0f), "CPU (CPU-Z Lite)");
    const auto& cpu = hardware_profile_.cpu;
    const uint32_t cur_mhz = (snap != nullptr && snap->cpu_current_mhz > 0) ? snap->cpu_current_mhz : cpu.current_clock_mhz;
    ImGui::Text("Model: %s (%s)", cpu.brand.empty() ? "Unknown" : cpu.brand.c_str(), cpu.vendor.c_str());
    ImGui::Text("Topology: %u Physical Cores / %u Logical Threads   |   Base: %u MHz   |   Current: %u MHz", cpu.physical_cores, cpu.logical_threads, cpu.max_clock_mhz, cur_mhz);
    ImGui::Text("Cache: L1 %u KB   |   L2 %u KB   |   L3 %u KB", cpu.l1_cache_kb, cpu.l2_cache_kb, cpu.l3_cache_kb);
    ImGui::TextWrapped("Instruction Sets: %s", cpu.instruction_sets.empty() ? "Standard x64" : cpu.instruction_sets.c_str());

    ImGui::Spacing(); ImGui::Separator();
    ImGui::TextColored(ImVec4(0.38f, 0.84f, 0.94f, 1.0f), "GPU (GPU-Z Lite)");
    for (size_t i = 0; i < hardware_profile_.gpus.size(); ++i) {
        const auto& g = hardware_profile_.gpus[i];
        ImGui::Text("Adapter #%zu: %s", i, g.name.c_str());
        ImGui::Text("PCI ID: VEN_%04X & DEV_%04X (Rev %02X)   |   Driver: %s", g.vendor_id, g.device_id, g.revision, g.driver_version.c_str());
        ImGui::Text("Memory: Dedicated %s   |   Shared %s", FormatBytes(g.dedicated_vram_bytes).c_str(), FormatBytes(g.shared_vram_bytes).c_str());
    }
    if (snap != nullptr && snap->gpu.available) {
        if (snap->gpu.has_sensors) {
            ImGui::Text("Live Sensors (%s): Temp %d C   |   Core %d MHz   |   Mem %d MHz   |   Fan %d RPM (%d%%)",
                snap->gpu.sensor_source.c_str(), snap->gpu.temperature_c, snap->gpu.core_clock_mhz, snap->gpu.mem_clock_mhz, snap->gpu.fan_rpm, snap->gpu.fan_percent);
        } else ImGui::TextDisabled("Live GPU temp/clock/fan sensors unavailable on this adapter.");
    }

    ImGui::Spacing(); ImGui::Separator();
    ImGui::TextColored(ImVec4(0.38f, 0.84f, 0.94f, 1.0f), "Motherboard & BIOS (SMBIOS)");
    const auto& sb = hardware_profile_.smbios;
    ImGui::Text("Board: %s %s %s", sb.board_manufacturer.empty() ? "Unknown" : sb.board_manufacturer.c_str(), sb.board_product.c_str(), sb.board_version.c_str());
    ImGui::Text("BIOS: %s   |   Version: %s   |   Date: %s", sb.bios_vendor.empty() ? "Unknown" : sb.bios_vendor.c_str(), sb.bios_version.empty() ? "Unknown" : sb.bios_version.c_str(), sb.bios_release_date.empty() ? "Unknown" : sb.bios_release_date.c_str());

    ImGui::Spacing(); ImGui::Separator();
    ImGui::TextColored(ImVec4(0.38f, 0.84f, 0.94f, 1.0f), "Memory (%u / %u Slots Populated)", sb.populated_memory_slots, sb.total_memory_slots);
    if (!sb.memory_sticks.empty() && ImGui::BeginTable("##RamSticks", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Slot"); ImGui::TableSetupColumn("Type"); ImGui::TableSetupColumn("Size"); ImGui::TableSetupColumn("Speed"); ImGui::TableSetupColumn("Manufacturer / Part");
        ImGui::TableHeadersRow();
        for (const auto& st : sb.memory_sticks) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn(); ImGui::TextUnformatted(st.locator.empty() ? "DIMM" : st.locator.c_str());
            ImGui::TableNextColumn(); ImGui::TextUnformatted(st.memory_type.c_str());
            ImGui::TableNextColumn(); ImGui::Text("%llu MB", static_cast<unsigned long long>(st.size_mb));
            ImGui::TableNextColumn(); ImGui::Text("%u MT/s", st.speed_mts);
            ImGui::TableNextColumn(); ImGui::Text("%s %s", st.manufacturer.c_str(), st.part_number.c_str());
        }
        ImGui::EndTable();
    }

    ImGui::Spacing(); ImGui::Separator();
    ImGui::TextColored(ImVec4(0.38f, 0.84f, 0.94f, 1.0f), "Storage Drives");
    if (!hardware_profile_.drives.empty() && ImGui::BeginTable("##DrivesTable", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Drive"); ImGui::TableSetupColumn("Bus"); ImGui::TableSetupColumn("Media"); ImGui::TableSetupColumn("Capacity");
        ImGui::TableHeadersRow();
        for (const auto& d : hardware_profile_.drives) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn(); ImGui::Text("#%u  %s", d.index, d.model.c_str());
            ImGui::TableNextColumn(); ImGui::TextUnformatted(d.bus_type.c_str());
            ImGui::TableNextColumn(); ImGui::TextUnformatted(d.media_type.c_str());
            ImGui::TableNextColumn(); ImGui::TextUnformatted(FormatBytes(d.capacity_bytes).c_str());
        }
        ImGui::EndTable();
    }
}

void Application::DrawStartupTab() {
    if (!startup_loaded_) { startup_items_ = EnumerateStartupItems(); startup_loaded_ = true; }
    if (ImGui::Button("Refresh Startup List")) startup_items_ = EnumerateStartupItems();
    ImGui::SameLine(); ImGui::TextDisabled("%zu startup entries found", startup_items_.size());
    if (!startup_message_.empty()) {
        ImGui::SameLine(0.0f, 16.0f);
        ImGui::TextColored(startup_ok_ ? ImVec4(0.38f, 0.82f, 0.58f, 1.0f) : ImVec4(0.95f, 0.45f, 0.35f, 1.0f), "%s", startup_message_.c_str());
    }
    ImGui::Separator();
    if (ImGui::BeginTable("##StartupTable", 4, ImGuiTableFlags_Resizable | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY, ImVec2(0.0f, 0.0f))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthFixed, 96.0f);
        ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthFixed, 210.0f);
        ImGui::TableSetupColumn("Source", ImGuiTableColumnFlags_WidthFixed, 110.0f);
        ImGui::TableSetupColumn("Command / Path", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableHeadersRow();
        for (size_t i = 0; i < startup_items_.size(); ++i) {
            StartupItem& item = startup_items_[i];
            ImGui::TableNextRow(); ImGui::TableNextColumn(); ImGui::PushID(static_cast<int>(i));
            if (item.enabled) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14f, 0.36f, 0.25f, 1.0f));
            if (ImGui::Button(item.enabled ? "Enabled" : "Disabled", ImVec2(82.0f, 22.0f))) {
                const bool target = !item.enabled;
                const ActionResult res = SetStartupItemEnabled(item, target);
                startup_ok_ = res.ok; startup_message_ = res.message;
                if (res.ok) item.enabled = target;
            }
            if (item.enabled) ImGui::PopStyleColor();
            ImGui::PopID();
            ImGui::TableNextColumn(); ImGui::TextUnformatted(item.name.c_str());
            ImGui::TableNextColumn(); ImGui::TextDisabled("%s", StartupSourceLabel(item.source));
            ImGui::TableNextColumn(); ImGui::TextUnformatted(item.command.c_str());
        }
        ImGui::EndTable();
    }
}

void Application::DrawInspectorTab() {
    const std::shared_ptr<const ProcessInspection> info = inspector_.LatestInspection();
    if (has_selection_) { if (ImGui::Button("Inspect Selected PID")) inspector_.RequestInspect(selected_pid_); ImGui::SameLine(); }
    if (info != nullptr) { if (ImGui::Button("Refresh")) inspector_.RequestInspect(info->pid); ImGui::SameLine(); }
    if (inspector_.IsBusy()) ImGui::TextColored(ImVec4(0.95f, 0.80f, 0.35f, 1.0f), "Inspecting...");
    if (info == nullptr) { ImGui::Spacing(); ImGui::TextDisabled("Select a process on the Processes tab and click Inspect."); return; }

    ImGui::Separator();
    ImGui::Text("PID: %u   |   Priority: %s   |   Modules: %zu   |   Handles: %u", info->pid, info->priority_name.c_str(), info->modules.size(), info->total_handles_seen);
    if (!info->access_note.empty()) ImGui::TextColored(ImVec4(0.95f, 0.72f, 0.32f, 1.0f), "%s", info->access_note.c_str());
    ImGui::TextWrapped("Image Path: %s", info->image_path.empty() ? "<unavailable>" : info->image_path.c_str());
    ImGui::TextWrapped("Command Line: %s", info->command_line.empty() ? "<unavailable>" : info->command_line.c_str());
    ImGui::Spacing(); ImGui::SetNextItemWidth(260.0f);
    ImGui::InputTextWithHint("##InspectFilter", "Filter modules or handles...", inspect_filter_buf_, sizeof(inspect_filter_buf_));
    const std::string_view filter(inspect_filter_buf_);

    if (ImGui::BeginTabBar("##InspectSubTabs")) {
        if (ImGui::BeginTabItem("Loaded Modules")) {
            if (ImGui::BeginTable("##ModulesTable", 4, ImGuiTableFlags_Resizable | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY, ImVec2(0.0f, 0.0f))) {
                ImGui::TableSetupScrollFreeze(0, 1);
                ImGui::TableSetupColumn("Module", ImGuiTableColumnFlags_WidthFixed, 190.0f);
                ImGui::TableSetupColumn("Base Address", ImGuiTableColumnFlags_WidthFixed, 140.0f);
                ImGui::TableSetupColumn("Size", ImGuiTableColumnFlags_WidthFixed, 90.0f);
                ImGui::TableSetupColumn("Path", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableHeadersRow();
                for (const auto& m : info->modules) {
                    if (!filter.empty() && !ContainsIgnoreCaseAscii(m.name, filter) && !ContainsIgnoreCaseAscii(m.path, filter)) continue;
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn(); ImGui::TextUnformatted(m.name.c_str());
                    ImGui::TableNextColumn(); ImGui::Text("0x%016llX", static_cast<unsigned long long>(m.base_address));
                    ImGui::TableNextColumn(); ImGui::TextUnformatted(FormatBytes(m.size_bytes).c_str());
                    ImGui::TableNextColumn(); ImGui::TextUnformatted(m.path.c_str());
                }
                ImGui::EndTable();
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Open Handles")) {
            if (info->handles_truncated) ImGui::TextDisabled("Showing first %zu of %u handles.", info->handles.size(), info->total_handles_seen);
            if (ImGui::BeginTable("##HandlesTable", 4, ImGuiTableFlags_Resizable | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY, ImVec2(0.0f, 0.0f))) {
                ImGui::TableSetupScrollFreeze(0, 1);
                ImGui::TableSetupColumn("Handle", ImGuiTableColumnFlags_WidthFixed, 92.0f);
                ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, 140.0f);
                ImGui::TableSetupColumn("Access", ImGuiTableColumnFlags_WidthFixed, 96.0f);
                ImGui::TableSetupColumn("Object Name", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableHeadersRow();
                for (const auto& h : info->handles) {
                    if (!filter.empty() && !ContainsIgnoreCaseAscii(h.type_name, filter) && !ContainsIgnoreCaseAscii(h.object_name, filter)) continue;
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn(); ImGui::Text("0x%llX", static_cast<unsigned long long>(h.handle_value));
                    ImGui::TableNextColumn(); ImGui::TextUnformatted(h.type_name.c_str());
                    ImGui::TableNextColumn(); ImGui::Text("0x%08X", h.granted_access);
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
    if (open_affinity_popup_) { ImGui::OpenPopup("Set CPU Affinity"); open_affinity_popup_ = false; }
    if (ImGui::BeginPopupModal("Set CPU Affinity", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Process: %s (PID %u)", affinity_proc_name_.c_str(), affinity_pid_);
        ImGui::TextDisabled("System Mask: %s", FormatAffinityMaskHex(affinity_sys_mask_).c_str());
        ImGui::Separator();
        int shown = 0;
        for (int core = 0; core < 64; ++core) {
            const uint64_t bit = (1ULL << core);
            if ((affinity_sys_mask_ & bit) == 0) continue;
            bool enabled = (affinity_proc_mask_ & bit) != 0;
            char lbl[32]{}; std::snprintf(lbl, sizeof(lbl), "CPU %d", core);
            if (ImGui::Checkbox(lbl, &enabled)) { if (enabled) affinity_proc_mask_ |= bit; else affinity_proc_mask_ &= ~bit; }
            if ((++shown % 4) != 0) ImGui::SameLine(0.0f, 16.0f);
        }
        ImGui::NewLine(); ImGui::Separator();
        if (ImGui::Button("All CPUs")) affinity_proc_mask_ = affinity_sys_mask_;
        ImGui::SameLine(); if (ImGui::Button("Apply", ImVec2(90.0f, 0.0f))) { SetStatusBanner(SetTargetAffinity(affinity_pid_, affinity_proc_mask_)); ImGui::CloseCurrentPopup(); }
        ImGui::SameLine(); if (ImGui::Button("Cancel", ImVec2(90.0f, 0.0f))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

void Application::DrawSettingsTab() {
    ImGui::Text("Appearance"); ImGui::Separator();
    ImGui::Text("Active Theme: %s", ThemeModeName(theme_mode_));
    if (ImGui::RadioButton("OLED Dark (True Black)", theme_mode_ == ThemeMode::OledDark)) SetTheme(ThemeMode::OledDark, true);
    ImGui::SameLine(0.0f, 18.0f);
    if (ImGui::RadioButton("Slate Dark", theme_mode_ == ThemeMode::Slate)) SetTheme(ThemeMode::Slate, true);

    ImGui::Spacing(); ImGui::Spacing();
    ImGui::Text("Windows Task Manager Replacement (IFEO Hook)"); ImGui::Separator();
    const char* state_label = "Stock Windows Task Manager"; ImVec4 state_col(0.75f, 0.78f, 0.84f, 1.0f);
    if (ifeo_status_.state == IfeoRegistrationState::RegisteredToSelf) { state_label = "TaskBai is active as default Task Manager"; state_col = ImVec4(0.38f, 0.84f, 0.58f, 1.0f); }
    else if (ifeo_status_.state == IfeoRegistrationState::RegisteredToOther) { state_label = "Another tool is currently registered"; state_col = ImVec4(0.95f, 0.78f, 0.35f, 1.0f); }
    ImGui::Text("Status: "); ImGui::SameLine(); ImGui::TextColored(state_col, "%s", state_label);
    ImGui::TextWrapped("Current Executable: %s", ifeo_status_.current_exe_path.c_str());
    if (!ifeo_status_.registered_debugger.empty()) ImGui::TextWrapped("Registry Debugger Value: %s", ifeo_status_.registered_debugger.c_str());
    if (ifeo_status_.volatile_location_warning) {
        ImGui::Spacing();
        ImGui::TextColored(ImVec4(0.95f, 0.72f, 0.30f, 1.0f), "Warning: TaskBai.exe is running from Downloads, Desktop, or Temp. Move it to a permanent folder before registering.");
    }
    if (!priv_status_.is_elevated) {
        ImGui::Spacing();
        ImGui::TextColored(ImVec4(0.95f, 0.50f, 0.38f, 1.0f), "Administrator privileges are required to modify the HKLM IFEO registry key.");
    }
    ImGui::Spacing();
    if (ImGui::Button("Set TaskBai as Default Task Manager", ImVec2(270.0f, 30.0f))) { const auto r = RegisterTaskBaiAsDefault(); settings_ok_ = r.ok; settings_message_ = r.message; ifeo_status_ = QueryIfeoStatus(); }
    ImGui::SameLine();
    if (ImGui::Button("Restore Stock Task Manager", ImVec2(220.0f, 30.0f))) { const auto r = RestoreWindowsTaskManager(); settings_ok_ = r.ok; settings_message_ = r.message; ifeo_status_ = QueryIfeoStatus(); }
    ImGui::SameLine();
    if (ImGui::Button("Refresh Status", ImVec2(120.0f, 30.0f))) ifeo_status_ = QueryIfeoStatus();
    if (!settings_message_.empty()) {
        ImGui::Spacing();
        ImGui::TextColored(settings_ok_ ? ImVec4(0.38f, 0.84f, 0.58f, 1.0f) : ImVec4(0.95f, 0.45f, 0.35f, 1.0f), "%s", settings_message_.c_str());
    }
    ImGui::Spacing(); ImGui::Spacing();
    ImGui::Text("Runtime Info"); ImGui::Separator();
    ImGui::Text("Version: %s  |  Elevated: %s  |  SeDebug: %s  |  IFEO Launch: %s",
        kVersionString, priv_status_.is_elevated ? "Yes" : "No", priv_status_.has_debug_privilege ? "Enabled" : "No", launch_opts_.launched_via_ifeo ? "Yes" : "No");
}
}  // namespace taskbai
