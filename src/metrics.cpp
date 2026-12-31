#include "metrics.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
namespace taskbai {
namespace {
char ToLowerChar(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }
}  // namespace

double ComputeProcessCpuPercent(uint64_t proc_time_delta_100ns, uint64_t total_system_time_delta_100ns) {
    if (total_system_time_delta_100ns == 0 || proc_time_delta_100ns == 0) return 0.0;
    const double pct = (static_cast<double>(proc_time_delta_100ns) / static_cast<double>(total_system_time_delta_100ns)) * 100.0;
    return std::isfinite(pct) ? std::clamp(pct, 0.0, 100.0) : 0.0;
}

double ComputeCoreCpuPercent(uint64_t idle_delta, uint64_t kernel_delta, uint64_t user_delta) {
    const uint64_t total = kernel_delta + user_delta;
    if (total == 0) return 0.0;
    const uint64_t active_kernel = (kernel_delta > idle_delta) ? (kernel_delta - idle_delta) : 0;
    const double pct = (static_cast<double>(active_kernel + user_delta) / static_cast<double>(total)) * 100.0;
    return std::isfinite(pct) ? std::clamp(pct, 0.0, 100.0) : 0.0;
}

double ComputeBytesPerSec(uint64_t bytes_delta, double elapsed_seconds) {
    if (bytes_delta == 0 || !std::isfinite(elapsed_seconds) || elapsed_seconds <= 0.0) return 0.0;
    const double rate = static_cast<double>(bytes_delta) / elapsed_seconds;
    return (std::isfinite(rate) && rate > 0.0) ? rate : 0.0;
}

std::string FormatBytes(uint64_t bytes) {
    static constexpr const char* kUnits[] = {"B", "KB", "MB", "GB", "TB"};
    double value = static_cast<double>(bytes);
    size_t unit = 0;
    while (value >= 1024.0 && unit < 4) { value /= 1024.0; ++unit; }
    char buf[64]{};
    if (unit == 0) std::snprintf(buf, sizeof(buf), "%llu B", static_cast<unsigned long long>(bytes));
    else if (value >= 100.0) std::snprintf(buf, sizeof(buf), "%.0f %s", value, kUnits[unit]);
    else if (value >= 10.0) std::snprintf(buf, sizeof(buf), "%.1f %s", value, kUnits[unit]);
    else std::snprintf(buf, sizeof(buf), "%.2f %s", value, kUnits[unit]);
    return std::string(buf);
}

std::string FormatBytesPerSec(double bytes_per_sec) {
    if (!std::isfinite(bytes_per_sec) || bytes_per_sec < 1.0) return "0 B/s";
    static constexpr const char* kUnits[] = {"B/s", "KB/s", "MB/s", "GB/s"};
    double value = bytes_per_sec;
    size_t unit = 0;
    while (value >= 1024.0 && unit < 3) { value /= 1024.0; ++unit; }
    char buf[64]{};
    if (unit == 0) std::snprintf(buf, sizeof(buf), "%.0f B/s", value);
    else std::snprintf(buf, sizeof(buf), "%.1f %s", value, kUnits[unit]);
    return std::string(buf);
}

bool ContainsIgnoreCaseAscii(std::string_view haystack, std::string_view needle) {
    if (needle.empty()) return true;
    if (needle.size() > haystack.size()) return false;
    for (size_t i = 0; i <= haystack.size() - needle.size(); ++i) {
        bool match = true;
        for (size_t j = 0; j < needle.size(); ++j) {
            if (ToLowerChar(haystack[i + j]) != ToLowerChar(needle[j])) { match = false; break; }
        }
        if (match) return true;
    }
    return false;
}
int32_t KelvinToCelsius(double kelvin) {
    if (!std::isfinite(kelvin) || kelvin < 200.0 || kelvin > 420.0) {
        return -1;
    }
    const double c = kelvin - 273.15;
    if (c < 0.0 || c > 130.0) {
        return -1;
    }
    return static_cast<int32_t>(std::lround(c));
}

}  // namespace taskbai
