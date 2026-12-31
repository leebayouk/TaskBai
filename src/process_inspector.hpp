#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
namespace taskbai {
struct ModuleInfoEntry { std::string name; std::string path; uint64_t base_address = 0; uint32_t size_bytes = 0; };
struct HandleInfoEntry { uint64_t handle_value = 0; uint32_t granted_access = 0; uint16_t object_type_index = 0; std::string type_name; std::string object_name; };
struct ProcessInspection {
    uint32_t pid = 0; uint64_t revision = 0; bool loading = false;
    std::string image_path; std::string command_line; std::string priority_name; std::string access_note;
    uint32_t total_handles_seen = 0; bool handles_truncated = false;
    std::vector<ModuleInfoEntry> modules; std::vector<HandleInfoEntry> handles;
};
class ProcessInspector {
public:
    ProcessInspector();
    ~ProcessInspector();
    ProcessInspector(const ProcessInspector&) = delete;
    ProcessInspector& operator=(const ProcessInspector&) = delete;
    void Start(void* notify_event_handle = nullptr);
    void Stop();
    void RequestInspect(uint32_t pid);
    std::shared_ptr<const ProcessInspection> LatestInspection() const;
    bool IsBusy() const noexcept { return busy_.load(); }
private:
    void WorkerLoop();
    std::shared_ptr<ProcessInspection> InspectPid(uint32_t pid, uint64_t revision);
    void* notify_event_ = nullptr;
    std::atomic<bool> running_{false};
    std::atomic<bool> busy_{false};
    uint32_t requested_pid_ = 0;
    bool has_request_ = false;
    uint64_t revision_ = 0;
    mutable std::mutex req_mutex_;
    std::condition_variable req_cv_;
    std::thread worker_;
    mutable std::mutex result_mutex_;
    std::shared_ptr<const ProcessInspection> latest_;
};
}  // namespace taskbai
