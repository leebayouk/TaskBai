#pragma once
#include "process_control.hpp"
#include <string>
#include <vector>
namespace taskbai {
enum class StartupSource { HkcuRun = 0, HklmRun, UserFolder, CommonFolder };
struct StartupItem {
    std::string name;
    std::string command;
    std::wstring raw_name;
    StartupSource source = StartupSource::HkcuRun;
    bool enabled = true;
};
const char* StartupSourceLabel(StartupSource src);
std::vector<StartupItem> EnumerateStartupItems();
ActionResult SetStartupItemEnabled(const StartupItem& item, bool enable);
}  // namespace taskbai
