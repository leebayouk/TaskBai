#include "metrics.hpp"
#include <cmath>
#include <cstdlib>
#include <iostream>
int main() {
    if (std::fabs(taskbai::ComputeProcessCpuPercent(250, 1000) - 25.0) > 1e-3) return EXIT_FAILURE;
    if (std::fabs(taskbai::ComputeCoreCpuPercent(500, 700, 300) - 50.0) > 1e-3) return EXIT_FAILURE;
    if (taskbai::FormatBytes(1536) != "1.50 KB") return EXIT_FAILURE;
    if (!taskbai::ContainsIgnoreCaseAscii("TaskBai.exe", "bai")) return EXIT_FAILURE;
    if (taskbai::KelvinToCelsius(323.15) != 50) return EXIT_FAILURE;
    if (taskbai::KelvinToCelsius(0.0) != -1) return EXIT_FAILURE;
    std::cout << "All metrics tests passed.\n";
    return EXIT_SUCCESS;
}
