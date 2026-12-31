#pragma once
namespace taskbai {
struct PrivilegeStatus { bool is_elevated = false; bool has_debug_privilege = false; };
PrivilegeStatus InitializeProcessPrivileges();
}
