#include "privileges.hpp"
#include <windows.h>
namespace taskbai {
PrivilegeStatus InitializeProcessPrivileges() {
    PrivilegeStatus status{};
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) return status;
    TOKEN_ELEVATION elevation{}; DWORD ret_len = 0;
    if (GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &ret_len)) status.is_elevated = elevation.TokenIsElevated != 0;
    LUID luid{};
    if (LookupPrivilegeValueW(nullptr, SE_DEBUG_NAME, &luid)) {
        TOKEN_PRIVILEGES tp{}; tp.PrivilegeCount = 1; tp.Privileges[0].Luid = luid; tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        if (AdjustTokenPrivileges(token, FALSE, &tp, sizeof(tp), nullptr, nullptr) && GetLastError() == ERROR_SUCCESS) status.has_debug_privilege = true;
    }
    CloseHandle(token);
    return status;
}
}  // namespace taskbai
