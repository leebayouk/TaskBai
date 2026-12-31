#include "ifeo.hpp"
#include "ifeo_utils.hpp"
#include <windows.h>
#include <cstdio>
#include <vector>
namespace taskbai {
namespace {
constexpr const wchar_t* kIfeoTaskMgrSubkey = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Image File Execution Options\\taskmgr.exe";
constexpr const wchar_t* kIfeoParentSubkey = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Image File Execution Options";
constexpr const wchar_t* kDebuggerValueName = L"Debugger";
std::wstring GetCurrentExePathWide() {
    std::wstring buf(1024, L'\0');
    const DWORD len = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
    if (len == 0 || len >= buf.size()) return {};
    buf.resize(len); return buf;
}
std::string WideToUtf8(std::wstring_view ws) {
    if (ws.empty()) return {};
    const int needed = WideCharToMultiByte(CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), out.data(), needed, nullptr, nullptr);
    return out;
}
bool ReadDebuggerValueWide(std::wstring& out_value) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kIfeoTaskMgrSubkey, 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &key) != ERROR_SUCCESS) return false;
    DWORD type = 0, byte_len = 0;
    LONG q = RegQueryValueExW(key, kDebuggerValueName, nullptr, &type, nullptr, &byte_len);
    if (q != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ) || byte_len == 0) { RegCloseKey(key); return false; }
    std::vector<wchar_t> buf((byte_len / sizeof(wchar_t)) + 2, L'\0');
    q = RegQueryValueExW(key, kDebuggerValueName, nullptr, &type, reinterpret_cast<LPBYTE>(buf.data()), &byte_len);
    RegCloseKey(key);
    if (q != ERROR_SUCCESS) return false;
    out_value = buf.data();
    return !out_value.empty();
}
std::string FormatRegError(const char* op, LONG err) {
    char buf[160]{};
    if (err == ERROR_ACCESS_DENIED) std::snprintf(buf, sizeof(buf), "%s failed: Administrator privileges are required.", op);
    else std::snprintf(buf, sizeof(buf), "%s failed (Registry error %ld).", op, err);
    return std::string(buf);
}
}  // namespace

IfeoStatus QueryIfeoStatus() {
    IfeoStatus st{};
    const std::wstring exe_w = GetCurrentExePathWide();
    st.current_exe_path = WideToUtf8(exe_w);
    st.volatile_location_warning = IsVolatileInstallLocation(exe_w);
    std::wstring dbg_w;
    if (!ReadDebuggerValueWide(dbg_w)) { st.state = IfeoRegistrationState::NotRegistered; return st; }
    st.registered_debugger = WideToUtf8(dbg_w);
    st.state = PathsEqualIgnoreCase(dbg_w, exe_w) ? IfeoRegistrationState::RegisteredToSelf : IfeoRegistrationState::RegisteredToOther;
    return st;
}
ActionResult RegisterTaskBaiAsDefault() {
    const std::wstring exe_w = GetCurrentExePathWide();
    if (exe_w.empty()) return {false, "Unable to resolve current TaskBai.exe path."};
    const std::wstring value_w = FormatIfeoDebuggerValue(exe_w);
    HKEY key = nullptr;
    const LONG cr = RegCreateKeyExW(HKEY_LOCAL_MACHINE, kIfeoTaskMgrSubkey, 0, nullptr, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE | KEY_QUERY_VALUE | KEY_WOW64_64KEY, nullptr, &key, nullptr);
    if (cr != ERROR_SUCCESS) return {false, FormatRegError("Register IFEO hook", cr)};
    const LONG sr = RegSetValueExW(key, kDebuggerValueName, 0, REG_SZ, reinterpret_cast<const BYTE*>(value_w.c_str()), static_cast<DWORD>((value_w.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(key);
    if (sr != ERROR_SUCCESS) return {false, FormatRegError("Write IFEO Debugger value", sr)};
    if (QueryIfeoStatus().state != IfeoRegistrationState::RegisteredToSelf) return {false, "Readback verification failed."};
    return {true, "TaskBai is now registered as the default Windows Task Manager."};
}
ActionResult RestoreWindowsTaskManager() {
    HKEY key = nullptr;
    const LONG op = RegOpenKeyExW(HKEY_LOCAL_MACHINE, kIfeoTaskMgrSubkey, 0, KEY_SET_VALUE | KEY_QUERY_VALUE | KEY_WOW64_64KEY, &key);
    if (op == ERROR_FILE_NOT_FOUND) return {true, "Stock Windows Task Manager is already active."};
    if (op != ERROR_SUCCESS) return {false, FormatRegError("Open IFEO key", op)};
    const LONG dr = RegDeleteValueW(key, kDebuggerValueName);
    DWORD rv = 0, rs = 0;
    RegQueryInfoKeyW(key, nullptr, nullptr, nullptr, &rs, nullptr, nullptr, &rv, nullptr, nullptr, nullptr, nullptr);
    RegCloseKey(key);
    if (dr != ERROR_SUCCESS && dr != ERROR_FILE_NOT_FOUND) return {false, FormatRegError("Remove IFEO Debugger", dr)};
    if (rv == 0 && rs == 0) {
        HKEY parent = nullptr;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kIfeoParentSubkey, 0, DELETE | KEY_WOW64_64KEY, &parent) == ERROR_SUCCESS) {
            RegDeleteKeyW(parent, L"taskmgr.exe"); RegCloseKey(parent);
        }
    }
    return {true, "Restored stock Windows Task Manager."};
}
}  // namespace taskbai
