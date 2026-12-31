#pragma once
#include <string>
#include <string_view>
#include <vector>
namespace taskbai {
struct LaunchOptions {
    bool launched_via_ifeo = false;
    bool start_minimized = false;
    std::vector<std::wstring> ignored_ifeo_args;
};
std::vector<std::wstring> TokenizeCommandLine(std::wstring_view cmdline);
bool IsTaskMgrExecutableToken(std::wstring_view token);
LaunchOptions ParseLaunchArgs(const std::vector<std::wstring>& args);
}  // namespace taskbai
