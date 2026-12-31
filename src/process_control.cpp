#include "process_control.hpp"
#include <windows.h>
#include <shellapi.h>
#include <algorithm>
#include <cstdio>
#include <vector>
namespace taskbai {
namespace {
using NTSTATUS = LONG;
using NtProcessOpFn = NTSTATUS(__stdcall*)(HANDLE);
using NtQueryInformationProcessFn = NTSTATUS(__stdcall*)(HANDLE, ULONG, PVOID, ULONG, PULONG);
struct NtUnicodeString { USHORT Length; USHORT MaximumLength; PWSTR Buffer; };
struct NtProcessBasicInformation { PVOID Reserved1; PVOID PebBaseAddress; PVOID Reserved2[2]; ULONG_PTR UniqueProcessId; PVOID Reserved3; };
struct ScopedHandle {
    HANDLE h = nullptr;
    ~ScopedHandle() { if (h != nullptr && h != INVALID_HANDLE_VALUE) CloseHandle(h); }
    explicit operator bool() const noexcept { return h != nullptr && h != INVALID_HANDLE_VALUE; }
};
std::string WideToUtf8(const wchar_t* data, size_t n) {
    if (data == nullptr || n == 0) return {};
    const int needed = WideCharToMultiByte(CP_UTF8, 0, data, static_cast<int>(n), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, data, static_cast<int>(n), out.data(), needed, nullptr, nullptr);
    return out;
}
std::string FormatWin32Error(const char* action, DWORD err) {
    char buf[160]{};
    if (err == ERROR_ACCESS_DENIED) std::snprintf(buf, sizeof(buf), "%s failed: Access denied (elevated or PPL process).", action);
    else if (err == ERROR_INVALID_PARAMETER) std::snprintf(buf, sizeof(buf), "%s failed: Process no longer exists.", action);
    else std::snprintf(buf, sizeof(buf), "%s failed (Win32 error %lu).", action, static_cast<unsigned long>(err));
    return std::string(buf);
}
NtProcessOpFn ResolveNtProcOp(const char* name) {
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    return ntdll ? reinterpret_cast<NtProcessOpFn>(GetProcAddress(ntdll, name)) : nullptr;
}
bool QueryTargetImagePathWide(uint32_t pid, std::wstring& out_path) {
    ScopedHandle proc{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)};
    if (!proc) return false;
    std::wstring buf(1024, L'\0'); DWORD len = static_cast<DWORD>(buf.size());
    if (!QueryFullProcessImageNameW(proc.h, 0, buf.data(), &len) || len == 0) return false;
    buf.resize(len); out_path = std::move(buf); return true;
}
bool QueryTargetCommandLineWide(uint32_t pid, std::wstring& out_cmdline) {
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    auto nt_qip = ntdll ? reinterpret_cast<NtQueryInformationProcessFn>(GetProcAddress(ntdll, "NtQueryInformationProcess")) : nullptr;
    if (nt_qip == nullptr) return false;
    ScopedHandle proc{OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, pid)};
    if (!proc) return false;
    NtProcessBasicInformation pbi{}; ULONG ret_len = 0;
    if (nt_qip(proc.h, 0, &pbi, sizeof(pbi), &ret_len) != 0 || pbi.PebBaseAddress == nullptr) return false;
    uintptr_t proc_params_addr = 0; SIZE_T bytes_read = 0;
    if (!ReadProcessMemory(proc.h, reinterpret_cast<LPCVOID>(reinterpret_cast<uintptr_t>(pbi.PebBaseAddress) + 0x20), &proc_params_addr, sizeof(proc_params_addr), &bytes_read) ||
        bytes_read != sizeof(proc_params_addr) || proc_params_addr < 0x10000) return false;
    NtUnicodeString cmd_us{};
    if (!ReadProcessMemory(proc.h, reinterpret_cast<LPCVOID>(proc_params_addr + 0x70), &cmd_us, sizeof(cmd_us), &bytes_read) ||
        bytes_read != sizeof(cmd_us) || cmd_us.Buffer == nullptr || cmd_us.Length == 0) return false;
    const size_t chars = std::min<size_t>(cmd_us.Length / sizeof(wchar_t), 16384);
    std::wstring buf(chars, L'\0');
    if (!ReadProcessMemory(proc.h, cmd_us.Buffer, buf.data(), chars * sizeof(wchar_t), &bytes_read) || bytes_read == 0) return false;
    buf.resize(bytes_read / sizeof(wchar_t)); out_cmdline = std::move(buf); return true;
}
}  // namespace

ActionResult TerminateTargetProcess(uint32_t pid) {
    if (IsProtectedSystemPid(pid, GetCurrentProcessId())) return {false, "Refused to terminate protected system process or TaskBai."};
    ScopedHandle proc{OpenProcess(PROCESS_TERMINATE, FALSE, pid)};
    if (!proc) return {false, FormatWin32Error("Terminate", GetLastError())};
    if (!TerminateProcess(proc.h, 1)) return {false, FormatWin32Error("Terminate", GetLastError())};
    char msg[96]{}; std::snprintf(msg, sizeof(msg), "Terminated PID %u.", pid); return {true, msg};
}
ActionResult TerminateTargetProcessTree(const std::vector<ProcessNodeRef>& nodes, uint32_t root_pid) {
    const uint32_t self_pid = GetCurrentProcessId();
    if (IsProtectedSystemPid(root_pid, self_pid)) return {false, "Refused to terminate protected system process tree or TaskBai."};
    const std::vector<uint32_t> pids = CollectProcessTreePids(nodes, root_pid);
    if (pids.empty()) return TerminateTargetProcess(root_pid);
    uint32_t killed = 0, failed = 0;
    for (uint32_t pid : pids) {
        if (IsProtectedSystemPid(pid, self_pid)) continue;
        ScopedHandle proc{OpenProcess(PROCESS_TERMINATE, FALSE, pid)};
        if (proc && TerminateProcess(proc.h, 1)) ++killed; else ++failed;
    }
    char msg[128]{};
    if (killed > 0 && failed == 0) { std::snprintf(msg, sizeof(msg), "Terminated process tree (%u process%s).", killed, killed == 1 ? "" : "es"); return {true, msg}; }
    if (killed > 0) { std::snprintf(msg, sizeof(msg), "Terminated %u process(es); %u denied or already exited.", killed, failed); return {true, msg}; }
    return {false, "Failed to terminate process tree."};
}
ActionResult SuspendTargetProcess(uint32_t pid) {
    if (IsProtectedSystemPid(pid, GetCurrentProcessId())) return {false, "Refused to suspend protected process or TaskBai."};
    NtProcessOpFn fn = ResolveNtProcOp("NtSuspendProcess");
    if (fn == nullptr) return {false, "NtSuspendProcess unavailable."};
    ScopedHandle proc{OpenProcess(PROCESS_SUSPEND_RESUME, FALSE, pid)};
    if (!proc) return {false, FormatWin32Error("Suspend", GetLastError())};
    const NTSTATUS st = fn(proc.h);
    if (st < 0) { char m[96]{}; std::snprintf(m, sizeof(m), "Suspend failed (0x%08lX).", static_cast<unsigned long>(st)); return {false, m}; }
    char m[64]{}; std::snprintf(m, sizeof(m), "Suspended PID %u.", pid); return {true, m};
}
ActionResult ResumeTargetProcess(uint32_t pid) {
    if (pid == 0 || pid == 4) return {false, "Cannot resume kernel process."};
    NtProcessOpFn fn = ResolveNtProcOp("NtResumeProcess");
    if (fn == nullptr) return {false, "NtResumeProcess unavailable."};
    ScopedHandle proc{OpenProcess(PROCESS_SUSPEND_RESUME, FALSE, pid)};
    if (!proc) return {false, FormatWin32Error("Resume", GetLastError())};
    const NTSTATUS st = fn(proc.h);
    if (st < 0) { char m[96]{}; std::snprintf(m, sizeof(m), "Resume failed (0x%08lX).", static_cast<unsigned long>(st)); return {false, m}; }
    char m[64]{}; std::snprintf(m, sizeof(m), "Resumed PID %u.", pid); return {true, m};
}
ActionResult SetTargetEfficiencyMode(uint32_t pid, bool enable) {
    if (IsProtectedSystemPid(pid, GetCurrentProcessId())) return {false, "Refused to apply Efficiency Mode to protected process or TaskBai."};
    ScopedHandle proc{OpenProcess(PROCESS_SET_INFORMATION, FALSE, pid)};
    if (!proc) return {false, FormatWin32Error("Efficiency Mode", GetLastError())};
    PROCESS_POWER_THROTTLING_STATE state{};
    state.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
    state.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
    state.StateMask = enable ? PROCESS_POWER_THROTTLING_EXECUTION_SPEED : 0;
    const BOOL eco_ok = SetProcessInformation(proc.h, ProcessPowerThrottling, &state, sizeof(state));
    const BOOL pri_ok = SetPriorityClass(proc.h, enable ? IDLE_PRIORITY_CLASS : NORMAL_PRIORITY_CLASS);
    if (!eco_ok && !pri_ok) return {false, FormatWin32Error("Efficiency Mode", GetLastError())};
    char m[128]{}; std::snprintf(m, sizeof(m), "%s Efficiency Mode (EcoQoS) on PID %u.", enable ? "Enabled" : "Disabled", pid);
    return {true, m};
}
bool QueryTargetPriority(uint32_t pid, uint32_t& out_priority_class) {
    ScopedHandle proc{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)};
    if (!proc) return false;
    const DWORD cls = GetPriorityClass(proc.h);
    if (cls == 0) return false;
    out_priority_class = static_cast<uint32_t>(cls); return true;
}
ActionResult SetTargetPriority(uint32_t pid, uint32_t priority_class) {
    if (pid == 0 || pid == 4) return {false, "Cannot modify kernel priority."};
    ScopedHandle proc{OpenProcess(PROCESS_SET_INFORMATION, FALSE, pid)};
    if (!proc) return {false, FormatWin32Error("Set priority", GetLastError())};
    if (!SetPriorityClass(proc.h, static_cast<DWORD>(priority_class))) return {false, FormatWin32Error("Set priority", GetLastError())};
    char m[128]{}; std::snprintf(m, sizeof(m), "Set PID %u priority to %s.", pid, PriorityClassName(priority_class)); return {true, m};
}
bool QueryTargetAffinity(uint32_t pid, uint64_t& out_proc_mask, uint64_t& out_sys_mask) {
    ScopedHandle proc{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)};
    if (!proc) return false;
    DWORD_PTR pm = 0, sm = 0;
    if (!GetProcessAffinityMask(proc.h, &pm, &sm)) return false;
    out_proc_mask = static_cast<uint64_t>(pm); out_sys_mask = static_cast<uint64_t>(sm); return true;
}
ActionResult SetTargetAffinity(uint32_t pid, uint64_t affinity_mask) {
    if (pid == 0 || pid == 4) return {false, "Cannot modify kernel affinity."};
    uint64_t cur = 0, sys = 0;
    if (!QueryTargetAffinity(pid, cur, sys)) return {false, FormatWin32Error("Query affinity", GetLastError())};
    const uint64_t sanitized = SanitizeAffinityMask(affinity_mask, sys);
    if (sanitized == 0) return {false, "At least one CPU must remain enabled."};
    ScopedHandle proc{OpenProcess(PROCESS_SET_INFORMATION, FALSE, pid)};
    if (!proc) return {false, FormatWin32Error("Set affinity", GetLastError())};
    if (!SetProcessAffinityMask(proc.h, static_cast<DWORD_PTR>(sanitized))) return {false, FormatWin32Error("Set affinity", GetLastError())};
    char m[128]{}; std::snprintf(m, sizeof(m), "Updated PID %u affinity to %s.", pid, FormatAffinityMaskHex(sanitized).c_str()); return {true, m};
}
bool QueryTargetImagePath(uint32_t pid, std::string& out_utf8_path) {
    std::wstring pw; if (!QueryTargetImagePathWide(pid, pw)) return false;
    out_utf8_path = WideToUtf8(pw.data(), pw.size()); return !out_utf8_path.empty();
}
bool QueryTargetCommandLine(uint32_t pid, std::string& out_utf8_cmdline) {
    std::wstring cw; if (!QueryTargetCommandLineWide(pid, cw)) return false;
    out_utf8_cmdline = WideToUtf8(cw.data(), cw.size()); return !out_utf8_cmdline.empty();
}
ActionResult OpenTargetFileLocation(uint32_t pid) {
    std::wstring pw; if (!QueryTargetImagePathWide(pid, pw)) return {false, "Unable to resolve image path."};
    const std::wstring arg = L"/select,\"" + pw + L"\"";
    if (reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", L"explorer.exe", arg.c_str(), nullptr, SW_SHOWNORMAL)) <= 32) {
        return {false, "Failed to launch Explorer."};
    }
    return {true, "Opened file location in Explorer."};
}
ActionResult RestartTargetProcess(uint32_t pid) {
    if (IsProtectedSystemPid(pid, GetCurrentProcessId())) return {false, "Refused to restart protected process or TaskBai."};
    std::wstring pw, cw;
    if (!QueryTargetImagePathWide(pid, pw)) return {false, "Restart failed: Unable to resolve executable path."};
    QueryTargetCommandLineWide(pid, cw);
    if (cw.empty()) cw = L"\"" + pw + L"\"";
    const ActionResult term = TerminateTargetProcess(pid);
    if (!term.ok) return term;
    std::vector<wchar_t> mutable_cmd(cw.begin(), cw.end()); mutable_cmd.push_back(L'\0');
    STARTUPINFOW si{}; si.cb = sizeof(si); PROCESS_INFORMATION pi{};
    if (!CreateProcessW(pw.c_str(), mutable_cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        return {false, FormatWin32Error("Relaunch", GetLastError())};
    }
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    char m[128]{}; std::snprintf(m, sizeof(m), "Restarted process (new PID %lu).", static_cast<unsigned long>(pi.dwProcessId));
    return {true, m};
}
ActionResult RunNewTask(const std::string& command_utf8, bool run_as_admin) {
    if (command_utf8.empty()) return {false, "Enter an executable name or command."};
    const int needed = MultiByteToWideChar(CP_UTF8, 0, command_utf8.data(), static_cast<int>(command_utf8.size()), nullptr, 0);
    if (needed <= 0) return {false, "Invalid command string."};
    std::wstring cmd(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, command_utf8.data(), static_cast<int>(command_utf8.size()), cmd.data(), needed);

    // Split executable and arguments cleanly
    std::wstring file, params;
    size_t i = 0;
    while (i < cmd.size() && cmd[i] == L' ') ++i;
    if (i < cmd.size() && cmd[i] == L'"') {
        const size_t close = cmd.find(L'"', i + 1);
        if (close != std::wstring::npos) {
            file = cmd.substr(i + 1, close - i - 1);
            if (close + 1 < cmd.size()) params = cmd.substr(close + 1);
        } else {
            file = cmd.substr(i + 1);
        }
    } else {
        const size_t sp = cmd.find(L' ', i);
        if (sp != std::wstring::npos) {
            file = cmd.substr(i, sp - i);
            params = cmd.substr(sp + 1);
        } else {
            file = cmd.substr(i);
        }
    }

    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.lpVerb = run_as_admin ? L"runas" : L"open";
    sei.lpFile = file.c_str();
    sei.lpParameters = params.empty() ? nullptr : params.c_str();
    sei.nShow = SW_SHOWNORMAL;

    if (!ShellExecuteExW(&sei)) {
        return {false, FormatWin32Error("Run task", GetLastError())};
    }
    return {true, "Started task: " + command_utf8};
}

}  // namespace taskbai
