#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace taskbai {

double ComputeProcessCpuPercent(uint64_t proc_time_delta_100ns, uint64_t total_system_time_delta_100ns);
double ComputeCoreCpuPercent(uint64_t idle_delta, uint64_t kernel_delta, uint64_t user_delta);
double ComputeBytesPerSec(uint64_t bytes_delta, double elapsed_seconds);

const char* FormatBytesBuf(uint64_t bytes, char* buf, size_t buf_size);
const char* FormatDiskMbPerSecBuf(double bytes_per_sec, char* buf, size_t buf_size);
const char* FormatNetworkMbpsBuf(double bytes_per_sec, char* buf, size_t buf_size);

std::string FormatBytes(uint64_t bytes);
std::string FormatBytesPerSec(double bytes_per_sec);
std::string FormatDiskMbPerSec(double bytes_per_sec);
std::string FormatNetworkMbps(double bytes_per_sec);
bool ContainsIgnoreCaseAscii(std::string_view haystack, std::string_view needle);
int32_t KelvinToCelsius(double kelvin);
int32_t DeciKelvinToCelsius(uint32_t deci_kelvin);
bool ParsePdhInstancePid(std::wstring_view instance_name, uint32_t& out_pid);

}  // namespace taskbai
