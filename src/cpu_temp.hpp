#pragma once

#include <cstdint>
#include <string>

namespace taskbai {

struct CpuTempReading {
    int32_t temp_c = -1;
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
