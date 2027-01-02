#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace taskbai {

struct LockingProcess {
    uint32_t pid = 0;
    std::string app_name;
    std::string service_short_name;
    std::string app_type;
    bool restartable = false;
};

struct LockQueryResult {
    bool ok = false;
    std::string message;
    std::vector<LockingProcess> processes;
};

LockQueryResult FindLockingProcessesUtf8(const std::string& file_path_utf8);
std::string BrowseForLockedFileUtf8(void* owner_hwnd);

}  // namespace taskbai
