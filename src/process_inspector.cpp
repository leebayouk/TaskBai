#include "process_inspector.hpp"
#include "process_control.hpp"
#include "process_utils.hpp"
#include <windows.h>
#include <tlhelp32.h>
#include <algorithm>
#include <chrono>
#include <cstring>

namespace taskbai {
namespace {
using NTSTATUS = LONG;
constexpr NTSTATUS kStatusSuccess = 0x00000000L;
constexpr NTSTATUS kStatusInfoLengthMismatch = static_cast<NTSTATUS>(0xC0000004L);
constexpr ULONG kSystemExtendedHandleInformation = 64;
constexpr ULONG kObjectNameInformation = 1;
constexpr ULONG kObjectTypeInformation = 2;
constexpr size_t kMaxHandlesToResolve = 512;

struct NtUnicodeString { USHORT Length; USHORT MaximumLength; PWSTR Buffer; };
struct NtSystemHandleTableEntryInfoEx {
    PVOID Object; ULONG_PTR UniqueProcessId; ULONG_PTR HandleValue;
    ULONG GrantedAccess; USHORT CreatorBackTraceIndex; USHORT ObjectTypeIndex;
    ULONG HandleAttributes; ULONG Reserved;
};
struct NtSystemHandleInformationEx {
    ULONG_PTR NumberOfHandles; ULONG_PTR Reserved;
    NtSystemHandleTableEntryInfoEx Handles[1];
};
struct NtObjectTypeInformation { NtUnicodeString TypeName; ULONG Reserved[22]; };

using NtQuerySystemInformationFn = NTSTATUS(__stdcall*)(ULONG, PVOID, ULONG, PULONG);
using NtQueryObjectFn = NTSTATUS(__stdcall*)(HANDLE, ULONG, PVOID, ULONG, PULONG);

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
std::string WideToUtf8Z(const wchar_t* s) {
    return (s == nullptr || s[0] == L'\0') ? std::string{} : WideToUtf8(s, std::wcslen(s));
}

// Helper state owns its own duplicated handle and synchronization primitives so
// a timed-out NtQueryObject call never races with CloseHandle on the caller thread.
struct ObjectNameQueryState {
    NtQueryObjectFn fn = nullptr;
    HANDLE owned_handle = nullptr;
    std::mutex mtx;
    std::condition_variable cv;
    bool done = false;
    std::string result;
};

std::string QueryObjectNameWithTimeout(NtQueryObjectFn nt_qo, HANDLE owned_dup_handle, uint32_t timeout_ms) {
    if (nt_qo == nullptr || owned_dup_handle == nullptr) {
        if (owned_dup_handle != nullptr) CloseHandle(owned_dup_handle);
        return {};
    }

    auto state = std::make_shared<ObjectNameQueryState>();
    state->fn = nt_qo;
    state->owned_handle = owned_dup_handle;

    std::thread([state]() {
        std::vector<uint8_t> buf(2048);
        ULONG ret_len = 0;
        NTSTATUS st = state->fn(state->owned_handle, kObjectNameInformation, buf.data(), static_cast<ULONG>(buf.size()), &ret_len);
        if (st == kStatusInfoLengthMismatch && ret_len > buf.size() && ret_len <= 65536) {
            buf.resize(ret_len);
            st = state->fn(state->owned_handle, kObjectNameInformation, buf.data(), static_cast<ULONG>(buf.size()), &ret_len);
        }
        std::string resolved;
        if (st == kStatusSuccess && buf.size() >= sizeof(NtUnicodeString)) {
            const auto* us = reinterpret_cast<const NtUnicodeString*>(buf.data());
            if (us->Buffer != nullptr && us->Length > 0) {
                resolved = WideToUtf8(us->Buffer, us->Length / sizeof(wchar_t));
            }
        }
        CloseHandle(state->owned_handle);
        state->owned_handle = nullptr;
        {
            std::lock_guard<std::mutex> lock(state->mtx);
            state->result = std::move(resolved);
            state->done = true;
        }
        state->cv.notify_one();
    }).detach();

    std::unique_lock<std::mutex> lock(state->mtx);
    if (state->cv.wait_for(lock, std::chrono::milliseconds(timeout_ms), [&state]() { return state->done; })) {
        return state->result;
    }
    return "<timed out>";
}

std::string QueryObjectTypeName(NtQueryObjectFn nt_qo, HANDLE dup_handle) {
    if (nt_qo == nullptr || dup_handle == nullptr) return {};
    std::vector<uint8_t> buf(512);
    ULONG ret_len = 0;
    NTSTATUS st = nt_qo(dup_handle, kObjectTypeInformation, buf.data(), static_cast<ULONG>(buf.size()), &ret_len);
    if (st == kStatusInfoLengthMismatch && ret_len > buf.size() && ret_len <= 16384) {
        buf.resize(ret_len);
        st = nt_qo(dup_handle, kObjectTypeInformation, buf.data(), static_cast<ULONG>(buf.size()), &ret_len);
    }
    if (st == kStatusSuccess && buf.size() >= sizeof(NtObjectTypeInformation)) {
        const auto* oti = reinterpret_cast<const NtObjectTypeInformation*>(buf.data());
        if (oti->TypeName.Buffer != nullptr && oti->TypeName.Length > 0) {
            return WideToUtf8(oti->TypeName.Buffer, oti->TypeName.Length / sizeof(wchar_t));
        }
    }
    return {};
}
}  // namespace

ProcessInspector::ProcessInspector() = default;
ProcessInspector::~ProcessInspector() { Stop(); }

void ProcessInspector::Start(void* notify_event_handle) {
    notify_event_ = notify_event_handle;
    if (running_.exchange(true)) return;
    worker_ = std::thread(&ProcessInspector::WorkerLoop, this);
}

void ProcessInspector::Stop() {
    if (!running_.exchange(false)) return;
    { std::lock_guard<std::mutex> lock(req_mutex_); has_request_ = true; }
    req_cv_.notify_all();
    if (worker_.joinable()) worker_.join();
}

void ProcessInspector::RequestInspect(uint32_t pid) {
    { std::lock_guard<std::mutex> lock(req_mutex_); requested_pid_ = pid; has_request_ = true; }
    req_cv_.notify_all();
}

std::shared_ptr<const ProcessInspection> ProcessInspector::LatestInspection() const {
    std::lock_guard<std::mutex> lock(result_mutex_);
    return latest_;
}

void ProcessInspector::WorkerLoop() {
    while (running_.load()) {
        uint32_t pid = 0;
        {
            std::unique_lock<std::mutex> lock(req_mutex_);
            req_cv_.wait(lock, [this]() { return !running_.load() || has_request_; });
            if (!running_.load()) break;
            pid = requested_pid_;
            has_request_ = false;
        }
        if (pid == 0) continue;
        busy_.store(true);
        auto result = InspectPid(pid, ++revision_);
        { std::lock_guard<std::mutex> lock(result_mutex_); latest_ = std::move(result); }
        busy_.store(false);
        if (notify_event_ != nullptr) SetEvent(static_cast<HANDLE>(notify_event_));
    }
}

std::shared_ptr<ProcessInspection> ProcessInspector::InspectPid(uint32_t pid, uint64_t revision) {
    auto info = std::make_shared<ProcessInspection>();
    info->pid = pid;
    info->revision = revision;

    uint32_t pri = 0;
    info->priority_name = QueryTargetPriority(pid, pri) ? PriorityClassName(pri) : "Unavailable";
    QueryTargetImagePath(pid, info->image_path);
    if (!QueryTargetCommandLine(pid, info->command_line)) {
        info->access_note = "Limited access (elevated or Protected Process Light target).";
        info->command_line = "<access denied or unavailable>";
    }

    {
        ScopedHandle snap{CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid)};
        if (snap) {
            MODULEENTRY32W me{};
            me.dwSize = sizeof(me);
            if (Module32FirstW(snap.h, &me)) {
                do {
                    ModuleInfoEntry mod{};
                    mod.name = WideToUtf8Z(me.szModule);
                    mod.path = WideToUtf8Z(me.szExePath);
                    mod.base_address = reinterpret_cast<uint64_t>(me.modBaseAddr);
                    mod.size_bytes = static_cast<uint32_t>(me.modBaseSize);
                    info->modules.push_back(std::move(mod));
                } while (Module32NextW(snap.h, &me) && info->modules.size() < 4096);
            }
        }
    }

    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    auto nt_qsi = ntdll ? reinterpret_cast<NtQuerySystemInformationFn>(GetProcAddress(ntdll, "NtQuerySystemInformation")) : nullptr;
    auto nt_qo = ntdll ? reinterpret_cast<NtQueryObjectFn>(GetProcAddress(ntdll, "NtQueryObject")) : nullptr;

    if (nt_qsi != nullptr) {
        std::vector<uint8_t> buf(4 * 1024 * 1024);
        ULONG ret_len = 0;
        NTSTATUS st = kStatusInfoLengthMismatch;
        for (int attempt = 0; attempt < 6; ++attempt) {
            st = nt_qsi(kSystemExtendedHandleInformation, buf.data(), static_cast<ULONG>(buf.size()), &ret_len);
            if (st != kStatusInfoLengthMismatch) break;
            const size_t next_size = std::min<size_t>(
                128 * 1024 * 1024,
                std::max<size_t>(buf.size() * 2, static_cast<size_t>(ret_len) + 256 * 1024)
            );
            if (next_size <= buf.size()) break;
            buf.resize(next_size);
        }

        if (st == kStatusSuccess && buf.size() >= sizeof(NtSystemHandleInformationEx)) {
            const auto* hinfo = reinterpret_cast<const NtSystemHandleInformationEx*>(buf.data());
            const size_t max_entries = (buf.size() - offsetof(NtSystemHandleInformationEx, Handles)) / sizeof(NtSystemHandleTableEntryInfoEx);
            const size_t count = std::min<size_t>(static_cast<size_t>(hinfo->NumberOfHandles), max_entries);

            ScopedHandle dup_src{OpenProcess(PROCESS_DUP_HANDLE, FALSE, pid)};
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1500);

            for (size_t i = 0; i < count; ++i) {
                const NtSystemHandleTableEntryInfoEx& raw = hinfo->Handles[i];
                if (static_cast<uint32_t>(raw.UniqueProcessId) != pid) continue;
                ++info->total_handles_seen;
                if (info->handles.size() >= kMaxHandlesToResolve) {
                    info->handles_truncated = true;
                    continue;
                }

                HandleInfoEntry entry{};
                entry.handle_value = static_cast<uint64_t>(raw.HandleValue);
                entry.granted_access = raw.GrantedAccess;
                entry.object_type_index = raw.ObjectTypeIndex;

                if (dup_src && nt_qo != nullptr && std::chrono::steady_clock::now() < deadline) {
                    HANDLE dup = nullptr;
                    if (DuplicateHandle(dup_src.h, reinterpret_cast<HANDLE>(raw.HandleValue), GetCurrentProcess(), &dup, 0, FALSE, 0)) {
                        entry.type_name = QueryObjectTypeName(nt_qo, dup);
                        if (IsPotentiallyBlockingHandleAccess(raw.GrantedAccess)) {
                            entry.object_name = "<skipped pipe-risk handle>";
                            CloseHandle(dup);
                        } else {
                            // Ownership of dup transfers into QueryObjectNameWithTimeout
                            entry.object_name = QueryObjectNameWithTimeout(nt_qo, dup, 20);
                        }
                    }
                }
                if (entry.type_name.empty()) {
                    entry.type_name = "Type #" + std::to_string(entry.object_type_index);
                }
                info->handles.push_back(std::move(entry));
            }
        }
    }

    return info;
}
}  // namespace taskbai
