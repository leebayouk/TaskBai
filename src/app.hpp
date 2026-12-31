#pragma once

#include "cmdline.hpp"
#include "dx11_context.hpp"
#include "hardware_info.hpp"
#include "icon_cache.hpp"
#include "ifeo.hpp"
#include "nt_snapshot.hpp"
#include "privileges.hpp"
#include "process_control.hpp"
#include "process_inspector.hpp"
#include "process_utils.hpp"
#include "startup_manager.hpp"
#include "theme.hpp"
#include "updater.hpp"
#include "window.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace taskbai {

enum class ActiveTab {
    Processes = 0,
    Performance,
    Hardware,
    Startup,
    Inspector,
    Settings
};

enum class ProcessSortColumn {
    Name = 0,
    Pid,
    Cpu,
    WorkingSet,
    PrivateBytes,
    Threads,
    Handles,
    IoRead,
    IoWrite
};

class Application {
public:
    Application(
        AppWindow& window,
        Dx11Context& dx11,
        SnapshotEngine& snapshot_engine,
        ProcessInspector& inspector,
        AutoUpdater& updater,
        const PrivilegeStatus& priv_status,
        const LaunchOptions& launch_opts,
        void* wake_event_handle
    );
    ~Application();

    Application(const Application&) = delete;
    Application& operator=(const Application&) = delete;

    bool InitializeImGui();
    void ShutdownImGui();

    int Run();

private:
    void SetTheme(ThemeMode mode, bool persist);
    void SyncPollingScope();
    bool UpdateSmoothMeters(const SystemSnapshot* snap);
    void RenderFrame();
    void DrawTitleBar(const SystemSnapshot* snap);
    void DrawNavBar(const SystemSnapshot* snap);
    void DrawProcessesTab(const SystemSnapshot* snap);
    void DrawPerformanceTab(const SystemSnapshot* snap);
    void DrawHardwareTab(const SystemSnapshot* snap);
    void DrawStartupTab();
    void DrawInspectorTab();
    void DrawSettingsTab();
    void DrawAffinityModal();
    void RebuildDisplayRows(const SystemSnapshot& snap);
    void SetStatusBanner(const ActionResult& res);
    void OpenAffinityDialog(uint32_t pid, const std::string& name);
    std::vector<ProcessNodeRef> BuildNodeRefs(const SystemSnapshot& snap) const;

    AppWindow& window_;
    Dx11Context& dx11_;
    SnapshotEngine& snapshot_engine_;
    ProcessInspector& inspector_;
    AutoUpdater& updater_;
    PrivilegeStatus priv_status_;
    LaunchOptions launch_opts_;
    void* wake_event_ = nullptr;

    IconCache icon_cache_;
    ThemeMode theme_mode_ = ThemeMode::OledDark;
    float clear_color_[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    IfeoStatus ifeo_status_{};

    // Smoothly interpolated meter values (0..100) for fluid UI motion
    float smooth_cpu_ = 0.0f;
    float smooth_ram_ = 0.0f;
    float smooth_gpu_ = 0.0f;
    float smooth_vram_ = 0.0f;
    std::vector<float> smooth_cores_;

    bool hardware_loaded_ = false;
    HardwareProfile hardware_profile_{};

    bool startup_loaded_ = false;
    std::vector<StartupItem> startup_items_;
    std::string startup_message_;
    bool startup_ok_ = true;

    bool imgui_initialized_ = false;
    bool occluded_ = false;
    ActiveTab active_tab_ = ActiveTab::Processes;
    bool tree_view_ = false;

    char filter_buf_[128]{};
    char inspect_filter_buf_[128]{};
    uint32_t selected_pid_ = 0;
    bool has_selection_ = false;

    ProcessSortColumn sort_column_ = ProcessSortColumn::Cpu;
    bool sort_ascending_ = false;
    uint64_t cached_sequence_ = 0;
    bool rows_dirty_ = true;
    std::vector<TreeDisplayRow> display_rows_;

    std::string status_message_;
    bool status_ok_ = true;

    std::string settings_message_;
    bool settings_ok_ = true;

    bool open_affinity_popup_ = false;
    uint32_t affinity_pid_ = 0;
    std::string affinity_proc_name_;
    uint64_t affinity_proc_mask_ = 0;
    uint64_t affinity_sys_mask_ = 0;
};

}  // namespace taskbai
