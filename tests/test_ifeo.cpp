#include "ifeo_utils.hpp"
#include <cstdlib>
#include <iostream>
int main() {
    if (taskbai::FormatIfeoDebuggerValue(L"C:\\Program Files\\TaskBai\\TaskBai.exe") != L"\"C:\\Program Files\\TaskBai\\TaskBai.exe\"") return EXIT_FAILURE;
    if (!taskbai::PathsEqualIgnoreCase(L"\"C:\\Program Files\\TaskBai\\TaskBai.exe\"", L"c:/program files/taskbai/taskbai.exe")) return EXIT_FAILURE;
    if (!taskbai::IsVolatileInstallLocation(L"C:\\Users\\u\\Downloads\\TaskBai.exe")) return EXIT_FAILURE;
    if (taskbai::IsVolatileInstallLocation(L"C:\\Program Files\\TaskBai\\TaskBai.exe")) return EXIT_FAILURE;
    std::cout << "All ifeo tests passed.\n";
    return EXIT_SUCCESS;
}
