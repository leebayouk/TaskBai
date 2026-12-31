#pragma once
#include "smbios_parser.hpp"
#include <cstdint>
#include <string>
#include <vector>
namespace taskbai {
struct CpuStaticInfo {
    std::string vendor;
    std::string brand;
    uint32_t physical_cores = 0;
    uint32_t logical_threads = 0;
    uint32_t l1_cache_kb = 0;
    uint32_t l2_cache_kb = 0;
    uint32_t l3_cache_kb = 0;
    uint32_t max_clock_mhz = 0;
    uint32_t current_clock_mhz = 0;
    std::string instruction_sets;
};
struct GpuStaticInfo {
    std::string name;
    uint32_t vendor_id = 0;
    uint32_t device_id = 0;
    uint32_t subsys_id = 0;
    uint32_t revision = 0;
    uint64_t dedicated_vram_bytes = 0;
    uint64_t shared_vram_bytes = 0;
    std::string driver_version;
};
struct StorageDriveInfo {
    uint32_t index = 0;
    std::string model;
    std::string bus_type;
    std::string media_type;
    uint64_t capacity_bytes = 0;
};
struct HardwareProfile {
    CpuStaticInfo cpu;
    std::vector<GpuStaticInfo> gpus;
    SmbiosData smbios;
    std::vector<StorageDriveInfo> drives;
};
HardwareProfile CollectHardwareProfile();
uint32_t QueryCurrentCpuClockMhz();
}  // namespace taskbai
