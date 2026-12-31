#pragma once

#include "process_control.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace taskbai {

struct ServiceEntry {
    std::string name;
    std::string display_name;
    std::wstring raw_name;
    uint32_t state = 0;       // SERVICE_RUNNING, SERVICE_STOPPED, etc.
    uint32_t pid = 0;
};

const char* ServiceStateLabel(uint32_t state);
std::vector<ServiceEntry> EnumerateServices();
ActionResult StartTargetService(const std::wstring& service_name);
ActionResult StopTargetService(const std::wstring& service_name);
ActionResult RestartTargetService(const std::wstring& service_name);

}  // namespace taskbai
