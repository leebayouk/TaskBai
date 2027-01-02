#pragma once

#include "cmdline.hpp"
#include "dx11_context.hpp"
#include "hardware_info.hpp"
#include "icon_cache.hpp"
#include "ifeo.hpp"
#include "locked_file_finder.hpp"
#include "net_connections.hpp"
#include "nt_snapshot.hpp"
#include "prefs.hpp"
#include "privileges.hpp"
#include "process_control.hpp"
#include "process_inspector.hpp"
#include "process_rules.hpp"
#include "process_utils.hpp"
#include "services_manager.hpp"
#include "startup_manager.hpp"
#include "theme.hpp"
#include "updater.hpp"
#include "window.hpp"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

struct ImFont;

namespace taskbai {

enum class ActiveTab {
    Dashboard = 0,
    Processes,
    Performance,
    Connections,
    Tools,
    Hardware,
    Services,
    Startup,
    Settings
};

enum class PerfFocus {
    All = 0,
    Cpu,
    Memory,
    Disk,
    Network,
    Gpu
};

enum class ProcessFilterMode {
    All = 0,
    Apps,
    Background
};

enum class ServiceFilterMode {
    All = 0,
    Running,
    Stopped
};

enum class StartupFilterMode {
    All = 0,
    Enabled,
    Disabled
};

enum class ConnFilterMode {
    All = 0,
    Tcp,
    Udp,
    Established,
    Listening
};

enum class ProcessSortColumn {
    Name = 0,
    Cpu,
    WorkingSet,
    Disk,
    Network,
    Gpu,
    Pid,
    GpuVram,
    PrivateBytes,
    Threads,
    Handles
};

class Application {
public:
    Application(
        AppWindow& window,
        Dx11Context& dx11,
        SnapshotEngine& snapshot_engine,
        AutoUpdater& updater,
        const PrivilegeStatus& priv_status,
        const LaunchOptions& launch_opts,
        UserPrefs& prefs,
        void* wake_event_handle
    );
    ~Application();

    Application(const Application&) = delete;
    Application& operator=(const Application&) = delete;

    bool InitializeImGui();
    void ShutdownImGui();

    int Run();

private:
    struct DisplayRow {
        enum class Kind { GroupHeader, AppCluster, Process };
        Kind kind = Kind::Process;
        bool is_apps_group = false;
        uint32_t group_count = 0;
        size_t proc_index = 0;
        uint32_t depth = 0;

        std::string cluster_key;
        std::string cluster_label;
        double sum_cpu = 0.0;
        uint64_t sum_mem = 0;
        double sum_disk_bps = 0.0;
        double sum_net_bps = 0.0;
        double sum_gpu = 0.0;
        uint64_t sum_vram = 0;
        uint64_t sum_private = 0;
        uint32_t sum_threads = 0;
        uint32_t sum_handles = 0;
        std::vector<uint32_t> member_pids;
    };

    void SetTheme(ThemeMode mode, bool persist);
    void SwitchTab(ActiveTab tab);
    void RebuildFontsForDpi(uint32_t dpi);
    void SyncPollingScope();
    void HandleKeyboardShortcuts(const SystemSnapshot* snap);
    bool UpdateSmoothMeters(const SystemSnapshot* snap);
    void LoadWatchdogRulesFromDisk();
    void SaveWatchdogRulesToDisk();
    void EnforceWatchdogRules(const SystemSnapshot* snap);
    void OpenWatchdogRulePrefill(const std::string& exe_name);
    void ResetTableLayouts();

    void RenderFrame();
    void DrawMiniMonitorBar(const SystemSnapshot* snap);
    void DrawTitleBar(const SystemSnapshot* snap);
    void DrawSidebar(const SystemSnapshot* snap);
    void DrawActionToolbar(const SystemSnapshot* snap);
    void DrawDashboardTab(const SystemSnapshot* snap);
    void DrawProcessesTab(const SystemSnapshot* snap);
    void DrawPerformanceTab(const SystemSnapshot* snap);
    void DrawConnectionsTab(const SystemSnapshot* snap);
    void DrawToolsTab(const SystemSnapshot* snap);
    void DrawHardwareTab(const SystemSnapshot* snap);
    void DrawServicesTab();
    void StartServiceActionAsync(int op, std::wstring service_name);
    void PollCompletedServiceAction();
    void DrawStartupTab();
    void DrawSettingsTab();
    void DrawAffinityModal();
    void DrawRunTaskModal();
    void StartLockQueryAsync(std::string path_utf8);
    void PollCompletedLockQuery();
    void OpenProcessInspector(uint32_t pid, const std::string& display_name, const std::string& image_name);
    void PollCompletedInspection();
    void DrawProcessInspectorModal();
    void RebuildDisplayRows(const SystemSnapshot& snap);
    void SetStatusBanner(const ActionResult& res);
    void OpenAffinityDialog(uint32_t pid, const std::string& name);
    std::vector<ProcessNodeRef> BuildNodeRefs(const SystemSnapshot& snap) const;

    AppWindow& window_;
    Dx11Context& dx11_;
    SnapshotEngine& snapshot_engine_;
    AutoUpdater& updater_;
    PrivilegeStatus priv_status_;
    LaunchOptions launch_opts_;
    UserPrefs& prefs_;
    void* wake_event_ = nullptr;

    IconCache icon_cache_;
    ImFont* font_bold_ = nullptr;
    ImFont* font_hero_ = nullptr;
    ThemeMode theme_mode_ = ThemeMode::Light;
    float clear_color_[4] = {0.957f, 0.965f, 0.976f, 1.0f};
    IfeoStatus ifeo_status_{};

    float smooth_cpu_ = 0.0f;
    float smooth_ram_ = 0.0f;
    float smooth_gpu_ = 0.0f;
    float smooth_vram_ = 0.0f;
    std::vector<float> smooth_cores_;

    bool hardware_loaded_ = false;
    HardwareProfile hardware_profile_{};

    bool services_loaded_ = false;
    std::vector<ServiceEntry> service_items_;
    ServiceFilterMode service_filter_mode_ = ServiceFilterMode::All;
    std::string service_message_;
    bool service_ok_ = true;
    std::atomic<bool> service_busy_{false};
    std::mutex service_async_mutex_;
    bool service_async_ready_ = false;
    ActionResult service_async_result_{};
    std::vector<ServiceEntry> service_async_items_;
    std::thread service_worker_;

    bool startup_loaded_ = false;
    std::vector<StartupItem> startup_items_;
    StartupFilterMode startup_filter_mode_ = StartupFilterMode::All;
    std::string startup_message_;
    bool startup_ok_ = true;

    bool connections_loaded_ = false;
    bool connections_auto_refresh_ = true;
    uint64_t last_conn_refresh_ms_ = 0;
    std::vector<NetConnectionEntry> conn_items_;
    std::vector<size_t> filtered_conn_indices_;
    ConnFilterMode conn_filter_mode_ = ConnFilterMode::All;
    uint64_t conn_pid_map_seq_ = 0;
    std::unordered_map<uint32_t, size_t> conn_pid_map_;

    // Tools: Locked File Finder
    char lock_path_buf_[512]{};
    LockQueryResult lock_result_{};
    bool lock_has_queried_ = false;
    std::atomic<bool> lock_busy_{false};
    std::mutex lock_mutex_;
    bool lock_ready_ = false;
    LockQueryResult lock_pending_{};
    std::thread lock_worker_;

    // Tools: Process Watchdog Rules
    std::string rules_path_;
    std::vector<ProcessRule> watchdog_rules_;
    uint64_t last_watchdog_seq_ = 0;
    uint32_t watchdog_applied_total_ = 0;
    std::unordered_map<uint32_t, int64_t> watchdog_applied_pids_;
    char rule_exe_buf_[128]{};
    bool rule_set_pri_ = true;
    int rule_pri_idx_ = 4;  // High
    bool rule_set_aff_ = false;
    uint64_t rule_aff_mask_ = 0;
    bool rule_set_eco_ = false;
    bool rule_eco_enable_ = true;
    std::string tools_message_;
    bool tools_ok_ = true;

    // Process Inspector v2
    bool open_inspector_popup_ = false;
    uint32_t inspector_pid_ = 0;
    std::string inspector_display_name_;
    std::string inspector_image_name_;
    char inspector_mod_filter_[96]{};
    char inspector_env_filter_[96]{};
    std::vector<size_t> inspector_mod_indices_;
    std::vector<size_t> inspector_env_indices_;
    std::atomic<bool> inspector_loading_{false};
    std::mutex inspector_mutex_;
    bool inspector_ready_ = false;
    ProcessInspection inspector_result_{};
    ProcessInspection inspector_pending_{};
    std::thread inspector_worker_;

    bool imgui_initialized_ = false;
    std::string ini_path_;
    bool skip_save_ini_on_exit_ = false;
    bool occluded_ = false;
    ActiveTab active_tab_ = ActiveTab::Dashboard;
    PerfFocus perf_focus_ = PerfFocus::All;
    bool sidebar_collapsed_ = false;
    bool perf_nav_expanded_ = true;

    bool tree_view_ = false;
    bool apps_expanded_ = true;
    bool bg_expanded_ = true;
    bool focus_search_next_ = false;
    ProcessFilterMode process_filter_ = ProcessFilterMode::All;
    std::unordered_set<std::string> expanded_clusters_;

    char filter_buf_[128]{};
    uint32_t selected_pid_ = 0;
    bool has_selection_ = false;

    ProcessSortColumn sort_column_ = ProcessSortColumn::Name;
    bool sort_ascending_ = true;
    uint64_t cached_sequence_ = 0;
    uint64_t dash_cached_sequence_ = 0;
    std::vector<size_t> dash_top_indices_;
    std::vector<size_t> filtered_service_indices_;
    std::vector<size_t> filtered_startup_indices_;
    uint64_t last_tray_sequence_ = 0;
    bool rows_dirty_ = true;
    uint32_t app_count_ = 0;
    uint32_t bg_count_ = 0;
    std::vector<DisplayRow> display_rows_;

    std::string status_message_;
    bool status_ok_ = true;

    std::string settings_message_;
    bool settings_ok_ = true;

    bool open_affinity_popup_ = false;
    uint32_t affinity_pid_ = 0;
    std::string affinity_proc_name_;
    uint64_t affinity_proc_mask_ = 0;
    uint64_t affinity_sys_mask_ = 0;

    bool open_run_task_popup_ = false;
    char run_cmd_buf_[260]{};
    bool run_as_admin_ = false;
};

}  // namespace taskbai
