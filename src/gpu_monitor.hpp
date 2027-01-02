#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace taskbai {

struct DiskDriveSample {
    std::string name;
    double read_bps = 0.0;
    double write_bps = 0.0;
};

struct GpuLiveMetrics {
    bool available = false;
    std::string adapter_name;
    double utilization_percent = 0.0;
    uint64_t vram_used_bytes = 0;
    uint64_t vram_budget_bytes = 0;
    uint64_t vram_dedicated_bytes = 0;
    uint64_t shared_used_bytes = 0;
    uint64_t shared_total_bytes = 0;
    bool has_sensors = false;
    int32_t temperature_c = -1;
    int32_t core_clock_mhz = -1;
    int32_t mem_clock_mhz = -1;
    int32_t fan_rpm = -1;
    int32_t fan_percent = -1;
    std::string sensor_source;
    int32_t cpu_temp_c = -1;

    std::unordered_map<uint32_t, double> per_pid_gpu_percent;
    std::unordered_map<uint32_t, uint64_t> per_pid_vram_bytes;
    std::vector<DiskDriveSample> per_disk;
};

class GpuMonitor {
public:
    GpuMonitor();
    ~GpuMonitor();
    GpuMonitor(const GpuMonitor&) = delete;
    GpuMonitor& operator=(const GpuMonitor&) = delete;
    GpuLiveMetrics Sample(bool include_sensors);

private:
    struct Impl;
    Impl* impl_ = nullptr;
};

}  // namespace taskbai
