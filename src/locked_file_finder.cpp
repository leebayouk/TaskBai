#include "locked_file_finder.hpp"

#include <windows.h>
#include <commdlg.h>
#include <restartmanager.h>

#include <cstdio>
#include <cwchar>
#include <vector>

namespace taskbai {
namespace {

std::wstring Utf8ToWide(std::string_view s) {
    if (s.empty()) return {};
    const int needed = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), needed);
    return out;
}

std::string WideToUtf8(const wchar_t* s) {
    if (s == nullptr || s[0] == L'\0') return {};
    const int len = static_cast<int>(std::wcslen(s));
    const int needed = WideCharToMultiByte(CP_UTF8, 0, s, len, nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, s, len, out.data(), needed, nullptr, nullptr);
    return out;
}

const char* RmAppTypeLabel(RM_APP_TYPE t) {
    switch (t) {
        case RmMainWindow:   return "Desktop App";
        case RmOtherWindow:  return "Window App";
        case RmService:      return "Service";
        case RmExplorer:     return "Explorer";
        case RmConsole:      return "Console";
        case RmCritical:     return "System Critical";
        default:             return "Process";
    }
}

std::string TrimQuotesAndSpaces(std::string s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '"')) s.erase(s.begin());
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '"')) s.pop_back();
    return s;
}

}  // namespace

LockQueryResult FindLockingProcessesUtf8(const std::string& file_path_utf8) {
    LockQueryResult res{};
    const std::string clean = TrimQuotesAndSpaces(file_path_utf8);
    if (clean.empty()) {
        res.message = "Enter or browse to a file path first.";
        return res;
    }

    const std::wstring wpath = Utf8ToWide(clean);
    if (wpath.empty()) {
        res.message = "Invalid file path.";
        return res;
    }

    const DWORD attrs = GetFileAttributesW(wpath.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        res.message = "File not found or inaccessible.";
        return res;
    }
    if ((attrs & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        res.message = "Restart Manager checks individual files. Pick a file inside that folder.";
        return res;
    }

    DWORD session = 0;
    WCHAR session_key[CCH_RM_SESSION_KEY + 1]{};
    DWORD err = RmStartSession(&session, 0, session_key);
    if (err != ERROR_SUCCESS) {
        char buf[96]{};
        std::snprintf(buf, sizeof(buf), "RmStartSession failed (error %lu).", static_cast<unsigned long>(err));
        res.message = buf;
        return res;
    }

    PCWSTR path_arr[1] = {wpath.c_str()};
    err = RmRegisterResources(session, 1, path_arr, 0, nullptr, 0, nullptr);
    if (err != ERROR_SUCCESS) {
        RmEndSession(session);
        char buf[96]{};
        std::snprintf(buf, sizeof(buf), "RmRegisterResources failed (error %lu).", static_cast<unsigned long>(err));
        res.message = buf;
        return res;
    }

    UINT needed = 0;
    UINT count = 0;
    DWORD reason = 0;
    std::vector<RM_PROCESS_INFO> info;

    for (int attempt = 0; attempt < 4; ++attempt) {
        count = static_cast<UINT>(info.size());
        err = RmGetList(session, &needed, &count, info.empty() ? nullptr : info.data(), &reason);
        if (err == ERROR_MORE_DATA) {
            info.resize(needed + 4);
            continue;
        }
        break;
    }

    RmEndSession(session);

    if (err != ERROR_SUCCESS) {
        char buf[96]{};
        std::snprintf(buf, sizeof(buf), "RmGetList failed (error %lu).", static_cast<unsigned long>(err));
        res.message = buf;
        return res;
    }

    res.ok = true;
    res.processes.reserve(count);
    for (UINT i = 0; i < count; ++i) {
        LockingProcess lp{};
        lp.pid = info[i].Process.dwProcessId;
        lp.app_name = WideToUtf8(info[i].strAppName);
        lp.service_short_name = WideToUtf8(info[i].strServiceShortName);
        lp.app_type = RmAppTypeLabel(info[i].ApplicationType);
        lp.restartable = (info[i].bRestartable != FALSE);
        if (lp.app_name.empty()) lp.app_name = "PID " + std::to_string(lp.pid);
        res.processes.push_back(std::move(lp));
    }

    if (res.processes.empty()) {
        res.message = "No processes are currently locking this file.";
    } else {
        char buf[96]{};
        std::snprintf(buf, sizeof(buf), "Found %zu process%s locking this file.",
                      res.processes.size(), res.processes.size() == 1 ? "" : "es");
        res.message = buf;
    }
    return res;
}

std::string BrowseForLockedFileUtf8(void* owner_hwnd) {
    wchar_t file_buf[4096]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = static_cast<HWND>(owner_hwnd);
    ofn.lpstrFile = file_buf;
    ofn.nMaxFile = static_cast<DWORD>(std::size(file_buf));
    ofn.lpstrFilter = L"All Files (*.*)\0*.*\0";
    ofn.lpstrTitle = L"Select File to Check Locks";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

    if (!GetOpenFileNameW(&ofn)) return {};
    return WideToUtf8(file_buf);
}

}  // namespace taskbai
