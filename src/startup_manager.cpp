#include "startup_manager.hpp"
#include <windows.h>
#include <shlobj.h>
#include <cstring>
#include <vector>
namespace taskbai {
namespace {
constexpr const wchar_t* kRunSubkey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr const wchar_t* kApprovedRunSubkey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";
constexpr const wchar_t* kApprovedFolderSubkey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\StartupFolder";
std::string WideToUtf8(std::wstring_view ws) {
    if (ws.empty()) return {};
    const int needed = WideCharToMultiByte(CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), out.data(), needed, nullptr, nullptr);
    return out;
}
bool QueryStartupApprovedEnabled(HKEY root, const wchar_t* subkey, const std::wstring& value_name) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, subkey, 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &key) != ERROR_SUCCESS) return true;
    BYTE data[16]{}; DWORD type = 0, len = sizeof(data);
    const LONG res = RegQueryValueExW(key, value_name.c_str(), nullptr, &type, data, &len);
    RegCloseKey(key);
    return (res != ERROR_SUCCESS || type != REG_BINARY || len < 1) ? true : ((data[0] & 0x01u) == 0);
}
void EnumRunKey(HKEY root, StartupSource src, std::vector<StartupItem>& out) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, kRunSubkey, 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &key) != ERROR_SUCCESS) return;
    DWORD index = 0; std::vector<wchar_t> name_buf(512); std::vector<uint8_t> data_buf(4096);
    for (;;) {
        DWORD name_len = static_cast<DWORD>(name_buf.size()), data_len = static_cast<DWORD>(data_buf.size()), type = 0;
        const LONG res = RegEnumValueW(key, index++, name_buf.data(), &name_len, nullptr, &type, data_buf.data(), &data_len);
        if (res == ERROR_NO_MORE_ITEMS) break;
        if (res != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ)) continue;
        StartupItem item{};
        item.raw_name.assign(name_buf.data(), name_len);
        item.name = WideToUtf8(item.raw_name);
        const wchar_t* wcmd = reinterpret_cast<const wchar_t*>(data_buf.data());
        size_t actual_len = 0, wchars = data_len / sizeof(wchar_t);
        while (actual_len < wchars && wcmd[actual_len] != L'\0') ++actual_len;
        item.command = WideToUtf8(std::wstring_view(wcmd, actual_len));
        item.source = src;
        item.enabled = QueryStartupApprovedEnabled(root, kApprovedRunSubkey, item.raw_name);
        out.push_back(std::move(item));
    }
    RegCloseKey(key);
}
void EnumStartupFolder(REFKNOWNFOLDERID folder_id, HKEY approved_root, StartupSource src, std::vector<StartupItem>& out) {
    PWSTR path_ptr = nullptr;
    if (FAILED(SHGetKnownFolderPath(folder_id, 0, nullptr, &path_ptr)) || path_ptr == nullptr) return;
    const std::wstring dir(path_ptr); CoTaskMemFree(path_ptr);
    WIN32_FIND_DATAW fd{};
    HANDLE find = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (find == INVALID_HANDLE_VALUE) return;
    do {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) continue;
        const std::wstring fname(fd.cFileName);
        if (fname == L"desktop.ini") continue;
        StartupItem item{};
        item.raw_name = fname; item.name = WideToUtf8(fname); item.command = WideToUtf8(dir + L"\\" + fname);
        item.source = src; item.enabled = QueryStartupApprovedEnabled(approved_root, kApprovedFolderSubkey, fname);
        out.push_back(std::move(item));
    } while (FindNextFileW(find, &fd));
    FindClose(find);
}
}  // namespace

const char* StartupSourceLabel(StartupSource src) {
    switch (src) {
        case StartupSource::HkcuRun: return "HKCU Run";
        case StartupSource::HklmRun: return "HKLM Run";
        case StartupSource::UserFolder: return "User Folder";
        case StartupSource::CommonFolder: return "Common Folder";
        default: return "Unknown";
    }
}
std::vector<StartupItem> EnumerateStartupItems() {
    std::vector<StartupItem> items;
    EnumRunKey(HKEY_CURRENT_USER, StartupSource::HkcuRun, items);
    EnumRunKey(HKEY_LOCAL_MACHINE, StartupSource::HklmRun, items);
    EnumStartupFolder(FOLDERID_Startup, HKEY_CURRENT_USER, StartupSource::UserFolder, items);
    EnumStartupFolder(FOLDERID_CommonStartup, HKEY_LOCAL_MACHINE, StartupSource::CommonFolder, items);
    return items;
}
ActionResult SetStartupItemEnabled(const StartupItem& item, bool enable) {
    const HKEY root = (item.source == StartupSource::HkcuRun || item.source == StartupSource::UserFolder) ? HKEY_CURRENT_USER : HKEY_LOCAL_MACHINE;
    const wchar_t* subkey = (item.source == StartupSource::HkcuRun || item.source == StartupSource::HklmRun) ? kApprovedRunSubkey : kApprovedFolderSubkey;
    HKEY key = nullptr;
    const LONG open_res = RegCreateKeyExW(root, subkey, 0, nullptr, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE | KEY_WOW64_64KEY, nullptr, &key, nullptr);
    if (open_res != ERROR_SUCCESS) {
        return {false, open_res == ERROR_ACCESS_DENIED ? "Access denied: Run TaskBai as Admin to toggle HKLM startup items." : "Failed to open StartupApproved registry key."};
    }
    BYTE blob[12]{}; blob[0] = enable ? 0x02 : 0x03;
    if (!enable) { FILETIME ft{}; GetSystemTimeAsFileTime(&ft); std::memcpy(blob + 4, &ft, sizeof(ft)); }
    const LONG set_res = RegSetValueExW(key, item.raw_name.c_str(), 0, REG_BINARY, blob, sizeof(blob));
    RegCloseKey(key);
    if (set_res != ERROR_SUCCESS) return {false, "Failed to update StartupApproved registry entry."};
    return {true, std::string(enable ? "Enabled" : "Disabled") + " startup item: " + item.name};
}
}  // namespace taskbai
