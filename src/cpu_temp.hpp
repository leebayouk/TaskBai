#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace taskbai {

struct CpuTempReading {
    int32_t temp_c = -1;
    int32_t tjmax_c = -1;
    std::vector<int32_t> core_temps_c;
    std::string source;
};

class CpuTempMonitor {
public:
    CpuTempMonitor();
    ~CpuTempMonitor();

    CpuTempMonitor(const CpuTempMonitor&) = delete;
    CpuTempMonitor& operator=(const CpuTempMonitor&) = delete;

    // Must be called from the same worker thread that owns this instance.
    CpuTempReading Sample(int32_t pdh_fallback_c);

private:
    struct Impl;
    Impl* impl_ = nullptr;
};

}  // namespace taskbai
