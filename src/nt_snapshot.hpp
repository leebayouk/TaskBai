#pragma once

#include "cpu_temp.hpp"
#include "gpu_monitor.hpp"
#include "net_etw.hpp"

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace taskbai {

inline constexpr size_t kHistoryLength = 60;

struct ProcessEntry {
    uint32_t pid = 0;
    uint32_t parent_pid = 0;
    uint32_t session_id = 0;
    uint32_t thread_count = 0;
    uint32_t handle_count = 0;
    int32_t base_priority = 0;
    int64_t create_time = 0;

    std::string name;          // raw executable name (e.g. TaskBai.exe)
    std::string display_name;  // friendly window title or FileDescription
    double cpu_percent = 0.0;
    double gpu_percent = 0.0;
    uint64_t gpu_vram_bytes = 0;
    uint64_t working_set_bytes = 0;
    uint64_t private_bytes = 0;
    uint64_t pagefile_bytes = 0;
    double io_read_bps = 0.0;
    double io_write_bps = 0.0;
    double net_bps = 0.0;
    bool is_app = false;
};

struct MemorySummary {
    uint64_t total_phys_bytes = 0;
    uint64_t avail_phys_bytes = 0;
    uint64_t used_phys_bytes = 0;
    uint64_t total_commit_bytes = 0;
    uint64_t used_commit_bytes = 0;
    double memory_load_percent = 0.0;
};

struct NetworkAdapterSample {
    std::string name;
    double recv_bps = 0.0;
    double sent_bps = 0.0;
    uint64_t link_speed_bps = 0;
};

struct NetworkSummary {
    double recv_bps = 0.0;
    double sent_bps = 0.0;
    uint32_t active_adapters = 0;
};

struct SystemSnapshot {
    uint64_t sequence = 0;
    double total_cpu_percent = 0.0;
    uint32_t cpu_current_mhz = 0;
    int32_t cpu_temp_c = -1;
    int32_t cpu_tjmax_c = -1;
    std::vector<int32_t> cpu_core_temps_c;
    std::string cpu_temp_source;
    uint32_t total_processes = 0;
    uint32_t total_threads = 0;
    uint32_t total_handles = 0;

    MemorySummary memory{};
    NetworkSummary network{};
    std::vector<NetworkAdapterSample> network_adapters;
    std::vector<DiskDriveSample> disks;
    bool etw_net_active = false;
    double total_disk_read_bps = 0.0;
    double total_disk_write_bps = 0.0;
    GpuLiveMetrics gpu{};
    std::vector<double> core_cpu_percent;
    std::vector<ProcessEntry> processes;

    std::array<float, kHistoryLength> cpu_history{};
    std::array<float, kHistoryLength> ram_history{};
    std::array<float, kHistoryLength> gpu_history{};
    std::array<float, kHistoryLength> vram_history{};
    std::array<float, kHistoryLength> net_history_mbps{};
    std::array<float, kHistoryLength> disk_history_mbps{};
};

class SnapshotEngine {
public:
    SnapshotEngine();
    ~SnapshotEngine();

    SnapshotEngine(const SnapshotEngine&) = delete;
    SnapshotEngine& operator=(const SnapshotEngine&) = delete;

    bool Start(uint32_t interval_ms = 1000, void* notify_event_handle = nullptr);
    void Stop();

    void SetIntervalMs(uint32_t interval_ms);
    uint32_t IntervalMs() const noexcept { return interval_ms_.load(); }

    void SetPaused(bool paused);
    bool IsPaused() const noexcept { return paused_.load(); }

    void SetWindowMinimized(bool minimized);
    void SetTrayOnlyMode(bool tray_only);
    void SetGpuPollingScope(bool poll_gpu, bool poll_sensors);
    void SetNetEtwCaptureEnabled(bool enabled);

    void RequestImmediateRefresh();
    std::shared_ptr<const SystemSnapshot> LatestSnapshot() const;

private:
    struct PrevProcSample {
        int64_t create_time = 0;
        uint64_t cpu_time_100ns = 0;
        uint64_t read_bytes = 0;
        uint64_t write_bytes = 0;
    };

    struct PrevCoreSample {
        uint64_t idle_time = 0;
        uint64_t kernel_time = 0;
        uint64_t user_time = 0;
    };

    struct CachedDesc {
        int64_t create_time = 0;
        std::string description;
    };

    void WorkerLoop();
    void CollectOnce(bool tray_only);
    std::string ResolveFileDescription(uint32_t pid, int64_t create_time, int& budget);

    using NtQuerySystemInformationFn = long(__stdcall*)(unsigned long, void*, unsigned long, unsigned long*);
    NtQuerySystemInformationFn nt_query_system_info_ = nullptr;
    uint32_t logical_cpu_count_ = 1;
    void* notify_event_ = nullptr;

    std::atomic<bool> running_{false};
    std::atomic<bool> paused_{false};
    std::atomic<bool> minimized_{false};
    std::atomic<bool> tray_only_{false};
    std::atomic<bool> poll_gpu_{false};
    std::atomic<bool> poll_sensors_{false};
    std::atomic<bool> want_etw_{false};
    std::atomic<uint32_t> interval_ms_{1000};
    bool refresh_requested_ = false;

    mutable std::mutex wake_mutex_;
    std::condition_variable wake_cv_;
    std::thread worker_;

    mutable std::mutex snapshot_mutex_;
    std::shared_ptr<const SystemSnapshot> latest_snapshot_;

    std::vector<uint8_t> proc_buffer_;
    std::unordered_map<uint32_t, PrevProcSample> prev_procs_;
    std::unordered_map<uint32_t, PrevProcSample> next_prev_procs_;
    std::unordered_map<uint32_t, CachedDesc> desc_cache_;
    std::unordered_map<std::wstring, std::string> path_desc_cache_;
    std::vector<uint8_t> ver_info_buf_;
    std::unordered_map<uint32_t, std::string> app_windows_;
    std::vector<PrevCoreSample> prev_cores_;
    uint64_t prev_net_in_ = 0;
    uint64_t prev_net_out_ = 0;
    bool has_prev_net_ = false;
    struct PrevAdapterCounters { uint64_t in_octets = 0; uint64_t out_octets = 0; };
    std::unordered_map<uint64_t, PrevAdapterCounters> prev_adapters_;
    std::unordered_map<uint64_t, PrevAdapterCounters> next_adapters_;
    uint64_t prev_qpc_ = 0;
    uint64_t qpc_freq_ = 1;
    uint64_t sequence_ = 0;
    std::array<float, kHistoryLength> cpu_history_{};
    std::array<float, kHistoryLength> ram_history_{};
    std::array<float, kHistoryLength> gpu_history_{};
    std::array<float, kHistoryLength> vram_history_{};
    std::array<float, kHistoryLength> net_history_mbps_{};
    std::array<float, kHistoryLength> disk_history_mbps_{};
    GpuLiveMetrics last_gpu_{};
    std::unique_ptr<GpuMonitor> gpu_monitor_;
    std::unique_ptr<CpuTempMonitor> cpu_temp_monitor_;
    CpuTempReading last_cpu_temp_{};
    NetworkEtwTracker net_etw_;
};

}  // namespace taskbai
