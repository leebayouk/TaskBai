#include "services_manager.hpp"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <vector>

namespace taskbai {
namespace {

struct ScopedScHandle {
    SC_HANDLE h = nullptr;
    ~ScopedScHandle() { if (h != nullptr) CloseServiceHandle(h); }
    explicit operator bool() const noexcept { return h != nullptr; }
};

std::string WideToUtf8Z(const wchar_t* s) {
    if (s == nullptr || s[0] == L'\0') return {};
    const int len = static_cast<int>(std::wcslen(s));
    const int needed = WideCharToMultiByte(CP_UTF8, 0, s, len, nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, s, len, out.data(), needed, nullptr, nullptr);
    return out;
}

std::string FormatScmError(const char* action, DWORD err) {
    char buf[160]{};
    if (err == ERROR_ACCESS_DENIED) {
        std::snprintf(buf, sizeof(buf), "%s failed: Administrator privileges required.", action);
    } else if (err == ERROR_SERVICE_ALREADY_RUNNING) {
        std::snprintf(buf, sizeof(buf), "Service is already running.");
    } else if (err == ERROR_SERVICE_NOT_ACTIVE) {
        std::snprintf(buf, sizeof(buf), "Service is already stopped.");
    } else {
        std::snprintf(buf, sizeof(buf), "%s failed (Win32 error %lu).", action, static_cast<unsigned long>(err));
    }
    return std::string(buf);
}

}  // namespace

const char* ServiceStateLabel(uint32_t state) {
    switch (state) {
        case SERVICE_RUNNING:          return "Running";
        case SERVICE_STOPPED:          return "Stopped";
        case SERVICE_PAUSED:           return "Paused";
        case SERVICE_START_PENDING:    return "Starting";
        case SERVICE_STOP_PENDING:     return "Stopping";
        case SERVICE_CONTINUE_PENDING: return "Resuming";
        case SERVICE_PAUSE_PENDING:    return "Pausing";
        default:                       return "Unknown";
    }
}

std::vector<ServiceEntry> EnumerateServices() {
    std::vector<ServiceEntry> out;
    ScopedScHandle scm{OpenSCManagerW(nullptr, nullptr, SC_MANAGER_ENUMERATE_SERVICE)};
    if (!scm) return out;

    DWORD bytes_needed = 0;
    DWORD services_returned = 0;
    DWORD resume_handle = 0;
    EnumServicesStatusExW(
        scm.h, SC_ENUM_PROCESS_INFO, SERVICE_WIN32, SERVICE_STATE_ALL,
        nullptr, 0, &bytes_needed, &services_returned, &resume_handle, nullptr
    );
    if (bytes_needed == 0 || bytes_needed > 32 * 1024 * 1024) return out;

    std::vector<uint8_t> buf(bytes_needed);
    if (!EnumServicesStatusExW(
            scm.h, SC_ENUM_PROCESS_INFO, SERVICE_WIN32, SERVICE_STATE_ALL,
            buf.data(), bytes_needed, &bytes_needed, &services_returned, &resume_handle, nullptr
        )) {
        return out;
    }

    const auto* arr = reinterpret_cast<const ENUM_SERVICE_STATUS_PROCESSW*>(buf.data());
    out.reserve(services_returned);
    for (DWORD i = 0; i < services_returned; ++i) {
        ServiceEntry e{};
        e.raw_name = arr[i].lpServiceName != nullptr ? arr[i].lpServiceName : L"";
        e.name = WideToUtf8Z(arr[i].lpServiceName);
        e.display_name = WideToUtf8Z(arr[i].lpDisplayName);
        e.state = arr[i].ServiceStatusProcess.dwCurrentState;
        e.pid = arr[i].ServiceStatusProcess.dwProcessId;
        out.push_back(std::move(e));
    }

    std::sort(out.begin(), out.end(), [](const ServiceEntry& a, const ServiceEntry& b) {
        if (a.state == SERVICE_RUNNING && b.state != SERVICE_RUNNING) return true;
        if (a.state != SERVICE_RUNNING && b.state == SERVICE_RUNNING) return false;
        return a.name < b.name;
    });
    return out;
}

ActionResult StartTargetService(const std::wstring& service_name) {
    ScopedScHandle scm{OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT)};
    if (!scm) return {false, FormatScmError("Open SCM", GetLastError())};
    ScopedScHandle svc{OpenServiceW(scm.h, service_name.c_str(), SERVICE_START | SERVICE_QUERY_STATUS)};
    if (!svc) return {false, FormatScmError("Open service", GetLastError())};
    if (!StartServiceW(svc.h, 0, nullptr)) return {false, FormatScmError("Start service", GetLastError())};
    return {true, "Started service " + WideToUtf8Z(service_name.c_str()) + "."};
}

ActionResult StopTargetService(const std::wstring& service_name) {
    ScopedScHandle scm{OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT)};
    if (!scm) return {false, FormatScmError("Open SCM", GetLastError())};
    ScopedScHandle svc{OpenServiceW(scm.h, service_name.c_str(), SERVICE_STOP | SERVICE_QUERY_STATUS)};
    if (!svc) return {false, FormatScmError("Open service", GetLastError())};
    SERVICE_STATUS st{};
    if (!ControlService(svc.h, SERVICE_CONTROL_STOP, &st)) return {false, FormatScmError("Stop service", GetLastError())};
    return {true, "Stopped service " + WideToUtf8Z(service_name.c_str()) + "."};
}

ActionResult RestartTargetService(const std::wstring& service_name) {
    ScopedScHandle scm{OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT)};
    if (!scm) return {false, FormatScmError("Open SCM", GetLastError())};
    ScopedScHandle svc{OpenServiceW(scm.h, service_name.c_str(), SERVICE_STOP | SERVICE_START | SERVICE_QUERY_STATUS)};
    if (!svc) return {false, FormatScmError("Open service", GetLastError())};

    SERVICE_STATUS st{};
    if (ControlService(svc.h, SERVICE_CONTROL_STOP, &st)) {
        for (int i = 0; i < 20; ++i) {
            Sleep(150);
            if (QueryServiceStatus(svc.h, &st) && st.dwCurrentState == SERVICE_STOPPED) break;
        }
    }
    if (!StartServiceW(svc.h, 0, nullptr)) return {false, FormatScmError("Restart service", GetLastError())};
    return {true, "Restarted service " + WideToUtf8Z(service_name.c_str()) + "."};
}

}  // namespace taskbai
