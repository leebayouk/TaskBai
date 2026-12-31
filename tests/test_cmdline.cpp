#include "cmdline.hpp"
#include <cstdlib>
#include <iostream>
int main() {
    auto tokens = taskbai::TokenizeCommandLine(L"\"C:\\Windows\\System32\\Taskmgr.exe\" /7");
    auto opts = taskbai::ParseLaunchArgs(tokens);
    if (tokens.size() != 2 || !opts.launched_via_ifeo || opts.ignored_ifeo_args.size() != 2) return EXIT_FAILURE;
    std::cout << "All cmdline tests passed.\n";
    return EXIT_SUCCESS;
}
