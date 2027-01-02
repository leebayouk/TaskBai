#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <thread>
#include <unordered_map>

namespace taskbai {

class NetworkEtwTracker {
public:
    NetworkEtwTracker() = default;
    ~NetworkEtwTracker();

    NetworkEtwTracker(const NetworkEtwTracker&) = delete;
    NetworkEtwTracker& operator=(const NetworkEtwTracker&) = delete;

    // Starts a dedicated real-time system logger session for TCPIP/UDPIP events.
    // Fails gracefully if not elevated or if ETW session slots are full.
    bool Start();
    void Stop();
    bool IsActive() const noexcept { return active_.load(); }
    void SetCaptureEnabled(bool enabled) noexcept { capture_enabled_.store(enabled, std::memory_order_relaxed); }

    // Atomically swaps and returns accumulated bytes per PID since the last drain.
    std::unordered_map<uint32_t, uint64_t> DrainBytes();

private:
    void OnEventRecord(void* event_record_ptr);
    static void __stdcall StaticEventCallback(void* event_record_ptr);

    std::atomic<bool> active_{false};
    std::atomic<bool> stopping_{false};
    std::atomic<bool> capture_enabled_{false};
    uint64_t session_handle_ = 0;
    uint64_t trace_handle_ = 0;
    std::thread worker_;

    std::mutex map_mutex_;
    std::unordered_map<uint32_t, uint64_t> pid_bytes_;
};

}  // namespace taskbai
