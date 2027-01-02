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

const char* FormatBytesBuf(uint64_t bytes, char* buf, size_t buf_size) {
    if (buf == nullptr || buf_size == 0) return "";
    static constexpr const char* kUnits[] = {"B", "KB", "MB", "GB", "TB"};
    double value = static_cast<double>(bytes);
    size_t unit = 0;
    while (value >= 1024.0 && unit < 4) { value /= 1024.0; ++unit; }
    if (unit == 0) std::snprintf(buf, buf_size, "%llu B", static_cast<unsigned long long>(bytes));
    else std::snprintf(buf, buf_size, "%.1f %s", value, kUnits[unit]);
    return buf;
}

const char* FormatDiskMbPerSecBuf(double bytes_per_sec, char* buf, size_t buf_size) {
    if (buf == nullptr || buf_size == 0) return "";
    if (!std::isfinite(bytes_per_sec) || bytes_per_sec < 52428.8) {  // < 0.05 MB/s
        std::snprintf(buf, buf_size, "0 MB/s");
        return buf;
    }
    const double mbps = bytes_per_sec / (1024.0 * 1024.0);
    std::snprintf(buf, buf_size, "%.1f MB/s", mbps);
    return buf;
}

const char* FormatNetworkMbpsBuf(double bytes_per_sec, char* buf, size_t buf_size) {
    if (buf == nullptr || buf_size == 0) return "";
    if (!std::isfinite(bytes_per_sec) || bytes_per_sec < 6250.0) {  // < 0.05 Mbps
        std::snprintf(buf, buf_size, "0 Mbps");
        return buf;
    }
    const double mbps = (bytes_per_sec * 8.0) / 1000000.0;
    if (mbps >= 100.0) std::snprintf(buf, buf_size, "%.0f Mbps", mbps);
    else std::snprintf(buf, buf_size, "%.1f Mbps", mbps);
    return buf;
}

std::string FormatBytes(uint64_t bytes) {
    char buf[64]{};
    return std::string(FormatBytesBuf(bytes, buf, sizeof(buf)));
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

std::string FormatDiskMbPerSec(double bytes_per_sec) {
    char buf[32]{};
    return std::string(FormatDiskMbPerSecBuf(bytes_per_sec, buf, sizeof(buf)));
}

std::string FormatNetworkMbps(double bytes_per_sec) {
    char buf[32]{};
    return std::string(FormatNetworkMbpsBuf(bytes_per_sec, buf, sizeof(buf)));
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

int32_t DeciKelvinToCelsius(uint32_t deci_kelvin) {
    if (deci_kelvin < 2732u || deci_kelvin > 4000u) return -1;
    return KelvinToCelsius(static_cast<double>(deci_kelvin) / 10.0);
}

int32_t KelvinToCelsius(double kelvin) {
    if (!std::isfinite(kelvin) || kelvin < 200.0 || kelvin > 420.0) return -1;
    const double c = kelvin - 273.15;
    if (c < 0.0 || c > 130.0) return -1;
    return static_cast<int32_t>(std::lround(c));
}

bool ParsePdhInstancePid(std::wstring_view instance_name, uint32_t& out_pid) {
    const size_t pos = instance_name.find(L"pid_");
    if (pos == std::wstring_view::npos) return false;
    size_t i = pos + 4;
    if (i >= instance_name.size() || instance_name[i] < L'0' || instance_name[i] > L'9') return false;

    uint64_t val = 0;
    while (i < instance_name.size() && instance_name[i] >= L'0' && instance_name[i] <= L'9') {
        val = val * 10u + static_cast<uint64_t>(instance_name[i] - L'0');
        if (val > 0xFFFFFFFFULL) return false;
        ++i;
    }
    if (i < instance_name.size() && instance_name[i] != L'_') return false;
    out_pid = static_cast<uint32_t>(val);
    return true;
}

}  // namespace taskbai
