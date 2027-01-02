#include "net_etw.hpp"

#include <windows.h>
#include <wmistr.h>
#include <evntrace.h>
#include <evntcons.h>

#include <cstring>
#include <vector>

namespace taskbai {
namespace {

constexpr const wchar_t* kSessionName = L"TaskBaiNetTraceSession";

#ifndef EVENT_TRACE_SYSTEM_LOGGER_MODE
constexpr ULONG kSystemLoggerMode = 0x02000000u;
#else
constexpr ULONG kSystemLoggerMode = EVENT_TRACE_SYSTEM_LOGGER_MODE;
#endif

// Microsoft-Windows-Kernel-Network TcpIp & UdpIp provider GUIDs
constexpr GUID kTcpIpGuid = {0x9a280ac0, 0xc8e0, 0x11d1, {0x84, 0xe2, 0x00, 0xc0, 0x4f, 0xb9, 0x98, 0xa2}};
constexpr GUID kUdpIpGuid = {0xbf3a50c5, 0xa9c9, 0x4988, {0xa0, 0x05, 0x2d, 0xf0, 0xb7, 0xc8, 0x0f, 0x80}};

std::atomic<NetworkEtwTracker*> g_active_tracker{nullptr};

bool IsEqualGuidBytes(const GUID& a, const GUID& b) {
    return std::memcmp(&a, &b, sizeof(GUID)) == 0;
}

std::vector<uint8_t> BuildTracePropertiesBuffer() {
    const size_t name_bytes = (std::wcslen(kSessionName) + 1) * sizeof(wchar_t);
    const size_t total = sizeof(EVENT_TRACE_PROPERTIES) + name_bytes;
    std::vector<uint8_t> buf(total, 0);
    auto* props = reinterpret_cast<EVENT_TRACE_PROPERTIES*>(buf.data());
    props->Wnode.BufferSize = static_cast<ULONG>(total);
    props->Wnode.Flags = WNODE_FLAG_TRACED_GUID;
    props->Wnode.ClientContext = 1;  // QPC clock
    props->BufferSize = 32;          // 32 KB buffers (ultra-light)
    props->MinimumBuffers = 2;
    props->MaximumBuffers = 8;
    props->FlushTimer = 1;
    props->LogFileMode = EVENT_TRACE_REAL_TIME_MODE | kSystemLoggerMode;
    props->EnableFlags = EVENT_TRACE_FLAG_NETWORK_TCPIP;
    props->LoggerNameOffset = sizeof(EVENT_TRACE_PROPERTIES);
    std::memcpy(buf.data() + props->LoggerNameOffset, kSessionName, name_bytes);
    return buf;
}

}  // namespace

NetworkEtwTracker::~NetworkEtwTracker() {
    Stop();
}

void __stdcall NetworkEtwTracker::StaticEventCallback(void* event_record_ptr) {
    NetworkEtwTracker* tracker = g_active_tracker.load(std::memory_order_acquire);
    if (tracker != nullptr && event_record_ptr != nullptr) {
        tracker->OnEventRecord(event_record_ptr);
    }
}

void NetworkEtwTracker::OnEventRecord(void* event_record_ptr) {
    if (stopping_.load(std::memory_order_relaxed) || !capture_enabled_.load(std::memory_order_relaxed)) return;
    const auto* rec = static_cast<const EVENT_RECORD*>(event_record_ptr);
    const GUID& prov = rec->EventHeader.ProviderId;
    if (!IsEqualGuidBytes(prov, kTcpIpGuid) && !IsEqualGuidBytes(prov, kUdpIpGuid)) {
        return;
    }

    const UCHAR op = rec->EventHeader.EventDescriptor.Opcode;
    // Standard TCPIP / UDPIP Send & Recv opcodes (IPv4: 10/11, IPv6: 26/27)
    if (op != 10 && op != 11 && op != 26 && op != 27) {
        return;
    }
    if (rec->UserData == nullptr || rec->UserDataLength < 8) {
        return;
    }

    uint32_t pid = 0;
    uint32_t byte_len = 0;
    std::memcpy(&pid, static_cast<const uint8_t*>(rec->UserData) + 0, sizeof(uint32_t));
    std::memcpy(&byte_len, static_cast<const uint8_t*>(rec->UserData) + 4, sizeof(uint32_t));

    if (pid == 0) pid = rec->EventHeader.ProcessId;
    if (pid == 0 || byte_len == 0 || byte_len > 16u * 1024u * 1024u) {
        return;
    }

    std::lock_guard<std::mutex> lock(map_mutex_);
    pid_bytes_[pid] += static_cast<uint64_t>(byte_len);
}

bool NetworkEtwTracker::Start() {
    if (active_.load()) return true;
    stopping_.store(false);

    // Stop any orphaned session from a previous hard crash
    {
        auto stop_buf = BuildTracePropertiesBuffer();
        ControlTraceW(0, kSessionName, reinterpret_cast<PEVENT_TRACE_PROPERTIES>(stop_buf.data()), EVENT_TRACE_CONTROL_STOP);
    }

    auto props_buf = BuildTracePropertiesBuffer();
    TRACEHANDLE sess = 0;
    const ULONG st = StartTraceW(&sess, kSessionName, reinterpret_cast<PEVENT_TRACE_PROPERTIES>(props_buf.data()));
    if (st != ERROR_SUCCESS) {
        return false;
    }
    session_handle_ = static_cast<uint64_t>(sess);

    EVENT_TRACE_LOGFILEW log{};
    log.LoggerName = const_cast<LPWSTR>(kSessionName);
    log.ProcessTraceMode = PROCESS_TRACE_MODE_REAL_TIME | PROCESS_TRACE_MODE_EVENT_RECORD;
    log.EventRecordCallback = reinterpret_cast<PEVENT_RECORD_CALLBACK>(&NetworkEtwTracker::StaticEventCallback);

    g_active_tracker.store(this, std::memory_order_release);
    TRACEHANDLE trace = OpenTraceW(&log);
    if (trace == INVALID_PROCESSTRACE_HANDLE) {
        g_active_tracker.store(nullptr, std::memory_order_release);
        auto stop_buf = BuildTracePropertiesBuffer();
        ControlTraceW(sess, kSessionName, reinterpret_cast<PEVENT_TRACE_PROPERTIES>(stop_buf.data()), EVENT_TRACE_CONTROL_STOP);
        session_handle_ = 0;
        return false;
    }

    trace_handle_ = static_cast<uint64_t>(trace);
    active_.store(true);

    worker_ = std::thread([this, trace]() {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        TRACEHANDLE handles[1] = {trace};
        ProcessTrace(handles, 1, nullptr, nullptr);
    });
    return true;
}

void NetworkEtwTracker::Stop() {
    if (!active_.exchange(false)) return;
    stopping_.store(true);

    if (session_handle_ != 0) {
        auto stop_buf = BuildTracePropertiesBuffer();
        ControlTraceW(
            static_cast<TRACEHANDLE>(session_handle_),
            kSessionName,
            reinterpret_cast<PEVENT_TRACE_PROPERTIES>(stop_buf.data()),
            EVENT_TRACE_CONTROL_STOP
        );
        session_handle_ = 0;
    }
    if (trace_handle_ != 0) {
        CloseTrace(static_cast<TRACEHANDLE>(trace_handle_));
        trace_handle_ = 0;
    }
    if (worker_.joinable()) {
        worker_.join();
    }
    g_active_tracker.store(nullptr, std::memory_order_release);
}

std::unordered_map<uint32_t, uint64_t> NetworkEtwTracker::DrainBytes() {
    std::unordered_map<uint32_t, uint64_t> out;
    std::lock_guard<std::mutex> lock(map_mutex_);
    out.swap(pid_bytes_);
    return out;
}

}  // namespace taskbai
