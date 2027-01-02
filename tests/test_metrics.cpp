#include "metrics.hpp"
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iostream>
int main() {
    if (std::fabs(taskbai::ComputeProcessCpuPercent(250, 1000) - 25.0) > 1e-3) return EXIT_FAILURE;
    if (std::fabs(taskbai::ComputeCoreCpuPercent(500, 700, 300) - 50.0) > 1e-3) return EXIT_FAILURE;
    if (taskbai::FormatBytes(1536) != "1.5 KB") return EXIT_FAILURE;
    if (taskbai::FormatDiskMbPerSec(0.0) != "0 MB/s") return EXIT_FAILURE;
    if (taskbai::FormatDiskMbPerSec(2.0 * 1024.0 * 1024.0) != "2.0 MB/s") return EXIT_FAILURE;
    if (taskbai::FormatNetworkMbps(0.0) != "0 Mbps") return EXIT_FAILURE;
    if (taskbai::FormatNetworkMbps(1250000.0) != "10.0 Mbps") return EXIT_FAILURE;

    char buf[32]{};
    if (std::strcmp(taskbai::FormatBytesBuf(2048, buf, sizeof(buf)), "2.0 KB") != 0) return EXIT_FAILURE;
    if (std::strcmp(taskbai::FormatDiskMbPerSecBuf(1024.0 * 1024.0, buf, sizeof(buf)), "1.0 MB/s") != 0) return EXIT_FAILURE;
    if (std::strcmp(taskbai::FormatNetworkMbpsBuf(12500000.0, buf, sizeof(buf)), "100 Mbps") != 0) return EXIT_FAILURE;

    if (!taskbai::ContainsIgnoreCaseAscii("TaskBai.exe", "bai")) return EXIT_FAILURE;
    if (taskbai::KelvinToCelsius(323.15) != 50) return EXIT_FAILURE;
    if (taskbai::KelvinToCelsius(0.0) != -1) return EXIT_FAILURE;
    if (taskbai::DeciKelvinToCelsius(3232) != 50) return EXIT_FAILURE;
    if (taskbai::DeciKelvinToCelsius(0) != -1) return EXIT_FAILURE;
    uint32_t parsed_pid = 0;
    if (!taskbai::ParsePdhInstancePid(L"pid_4820_luid_0x00000000_0x0000d123_phys_0_eng_0_engtype_3D", parsed_pid) || parsed_pid != 4820) return EXIT_FAILURE;
    if (taskbai::ParsePdhInstancePid(L"no_pid_here", parsed_pid)) return EXIT_FAILURE;
    std::cout << "All metrics tests passed.\n";
    return EXIT_SUCCESS;
}
