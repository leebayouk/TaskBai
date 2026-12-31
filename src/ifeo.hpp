#pragma once
#include "process_control.hpp"
#include <string>
namespace taskbai {
enum class IfeoRegistrationState { NotRegistered = 0, RegisteredToSelf, RegisteredToOther };
struct IfeoStatus {
    IfeoRegistrationState state = IfeoRegistrationState::NotRegistered;
    std::string current_exe_path;
    std::string registered_debugger;
    bool volatile_location_warning = false;
};
IfeoStatus QueryIfeoStatus();
ActionResult RegisterTaskBaiAsDefault();
ActionResult RestoreWindowsTaskManager();
}  // namespace taskbai
