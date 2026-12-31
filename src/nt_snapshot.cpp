#include "nt_snapshot.hpp"
#include "hardware_info.hpp"
#include "metrics.hpp"
#include <windows.h>
#include <algorithm>
#include <chrono>
#include <cstring>
#include <unordered_set>
namespace taskbai {
namespace {
using NTSTATUS = LONG;
constexpr NTSTATUS kStatusSuccess = 0x00000000L;
constexpr NTSTATUS kStatusInfoLengthMismatch = static_cast<NTSTATUS>(0xC0000004L);
constexpr ULONG kSystemProcessInformation = 5;
constexpr ULONG kSystemProcessorPerformanceInformation = 8;
constexpr size_t kInitialProcBufferBytes = 512 * 1024;
constexpr size_t kMaxProcBufferBytes = 64 * 1024 * 1024;
struct NtUnicodeString { USHORT Length; USHORT MaximumLength; PWSTR Buffer; };
struct NtSystemProcessInformation {
    ULONG NextEntryOffset; ULONG NumberOfThreads; LARGE_INTEGER WorkingSetPrivateSize; ULONG HardFaultCount;
    ULONG NumberOfThreadsHighWatermark; ULONGLONG CycleTime; LARGE_INTEGER CreateTime; LARGE_INTEGER UserTime;
    LARGE_INTEGER KernelTime; NtUnicodeString ImageName; LONG BasePriority; HANDLE UniqueProcessId;
    HANDLE InheritedFromUniqueProcessId; ULONG HandleCount; ULONG SessionId; ULONG_PTR UniqueProcessKey;
    SIZE_T PeakVirtualSize; SIZE_T VirtualSize; ULONG PageFaultCount; SIZE_T PeakWorkingSetSize; SIZE_T WorkingSetSize;
    SIZE_T QuotaPeakPagedPoolUsage; SIZE_T QuotaPagedPoolUsage; SIZE_T QuotaPeakNonPagedPoolUsage; SIZE_T QuotaNonPagedPoolUsage;
    SIZE_T PagefileUsage; SIZE_T PeakPagefileUsage; SIZE_T PrivatePageCount;
    LARGE_INTEGER ReadOperationCount; LARGE_INTEGER WriteOperationCount; LARGE_INTEGER OtherOperationCount;
    LARGE_INTEGER ReadTransferCount; LARGE_INTEGER WriteTransferCount; LARGE_INTEGER OtherTransferCount;
};
struct NtSystemProcessorPerformanceInformation { LARGE_INTEGER IdleTime; LARGE_INTEGER KernelTime; LARGE_INTEGER UserTime; LARGE_INTEGER DpcTime; LARGE_INTEGER InterruptTime; ULONG InterruptCount; };
std::string WideToUtf8(const wchar_t* data, size_t n) {
    if (data == nullptr || n == 0) return {};
    const int needed = WideCharToMultiByte(CP_UTF8, 0, data, static_cast<int>(n), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, data, static_cast<int>(n), out.data(), needed, nullptr, nullptr);
    return out;
}
BOOL CALLBACK EnumAppWindowsProc(HWND hwnd, LPARAM lparam) {
    if (!IsWindowVisible(hwnd)) return TRUE;
    if (GetWindow(hwnd, GW_OWNER) != nullptr) return TRUE;
    const LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if ((ex & WS_EX_TOOLWINDOW) != 0) return TRUE;
    if (GetWindowTextLengthW(hwnd) <= 0) return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != 0) {
        auto* pids = reinterpret_cast<std::unordered_set<uint32_t>*>(lparam);
        pids->insert(static_cast<uint32_t>(pid));
    }
    return TRUE;
}

void PushHistorySample(std::vector<float>& history, float value) {
    if (history.size() < kHistoryLength) history.resize(kHistoryLength, 0.0f);
    std::rotate(history.begin(), history.begin() + 1, history.end());
    history.back() = value;
}
}  // namespace

SnapshotEngine::SnapshotEngine() {
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (ntdll != nullptr) nt_query_system_info_ = reinterpret_cast<NtQuerySystemInformationFn>(GetProcAddress(ntdll, "NtQuerySystemInformation"));
    SYSTEM_INFO si{}; GetSystemInfo(&si);
    logical_cpu_count_ = si.dwNumberOfProcessors > 0 ? si.dwNumberOfProcessors : 1;
    LARGE_INTEGER freq{};
    if (QueryPerformanceFrequency(&freq) && freq.QuadPart > 0) qpc_freq_ = static_cast<uint64_t>(freq.QuadPart);
    proc_buffer_.resize(kInitialProcBufferBytes);
    cpu_history_.assign(kHistoryLength, 0.0f); ram_history_.assign(kHistoryLength, 0.0f);
    gpu_history_.assign(kHistoryLength, 0.0f); vram_history_.assign(kHistoryLength, 0.0f);
}
SnapshotEngine::~SnapshotEngine() { Stop(); }
bool SnapshotEngine::Start(uint32_t interval_ms, void* notify_event_handle) {
    if (nt_query_system_info_ == nullptr) return false;
    if (running_.exchange(true)) return true;
    notify_event_ = notify_event_handle;
    interval_ms_.store(std::clamp(interval_ms, 250u, 10000u));
    worker_ = std::thread(&SnapshotEngine::WorkerLoop, this);
    return true;
}
void SnapshotEngine::Stop() {
    if (!running_.exchange(false)) return;
    { std::lock_guard<std::mutex> lock(wake_mutex_); refresh_requested_ = true; }
    wake_cv_.notify_all();
    if (worker_.joinable()) worker_.join();
    gpu_monitor_.reset();
}
void SnapshotEngine::SetIntervalMs(uint32_t interval_ms) { interval_ms_.store(std::clamp(interval_ms, 250u, 10000u)); wake_cv_.notify_all(); }
void SnapshotEngine::SetPaused(bool paused) { paused_.store(paused); if (!paused) RequestImmediateRefresh(); }
void SnapshotEngine::SetWindowMinimized(bool minimized) { const bool prev = minimized_.exchange(minimized); if (prev && !minimized) RequestImmediateRefresh(); }
void SnapshotEngine::SetGpuPollingScope(bool poll_gpu, bool poll_sensors) {
    const bool wg = poll_gpu_.exchange(poll_gpu), ws = poll_sensors_.exchange(poll_sensors);
    if ((!wg && poll_gpu) || (!ws && poll_sensors)) RequestImmediateRefresh();
}
void SnapshotEngine::RequestImmediateRefresh() { { std::lock_guard<std::mutex> lock(wake_mutex_); refresh_requested_ = true; } wake_cv_.notify_all(); }
std::shared_ptr<const SystemSnapshot> SnapshotEngine::LatestSnapshot() const { std::lock_guard<std::mutex> lock(snapshot_mutex_); return latest_snapshot_; }

void SnapshotEngine::WorkerLoop() {
    CollectOnce();
    while (running_.load()) {
        std::unique_lock<std::mutex> lock(wake_mutex_);
        wake_cv_.wait_for(lock, std::chrono::milliseconds(interval_ms_.load()), [this]() { return !running_.load() || refresh_requested_; });
        refresh_requested_ = false;
        lock.unlock();
        if (!running_.load()) break;
        if (!paused_.load() && !minimized_.load()) CollectOnce();
    }
}

void SnapshotEngine::CollectOnce() {
    LARGE_INTEGER now_qpc{}; QueryPerformanceCounter(&now_qpc);
    const uint64_t current_qpc = static_cast<uint64_t>(now_qpc.QuadPart);
    double elapsed_sec = (prev_qpc_ != 0 && current_qpc > prev_qpc_ && qpc_freq_ > 0)
        ? (static_cast<double>(current_qpc - prev_qpc_) / static_cast<double>(qpc_freq_)) : 0.0;
    prev_qpc_ = current_qpc;

    auto snap = std::make_shared<SystemSnapshot>();
    snap->sequence = ++sequence_;

    MEMORYSTATUSEX mem{}; mem.dwLength = sizeof(mem);
    if (GlobalMemoryStatusEx(&mem)) {
        snap->memory.total_phys_bytes = mem.ullTotalPhys;
        snap->memory.avail_phys_bytes = mem.ullAvailPhys;
        snap->memory.used_phys_bytes = mem.ullTotalPhys >= mem.ullAvailPhys ? (mem.ullTotalPhys - mem.ullAvailPhys) : 0;
        snap->memory.total_commit_bytes = mem.ullTotalPageFile;
        snap->memory.used_commit_bytes = mem.ullTotalPageFile >= mem.ullAvailPageFile ? (mem.ullTotalPageFile - mem.ullAvailPageFile) : 0;
        snap->memory.memory_load_percent = mem.ullTotalPhys > 0
            ? (static_cast<double>(snap->memory.used_phys_bytes) / static_cast<double>(mem.ullTotalPhys)) * 100.0
            : static_cast<double>(mem.dwMemoryLoad);
    }

    uint64_t total_system_time_delta = 0;
    std::vector<NtSystemProcessorPerformanceInformation> core_info(logical_cpu_count_);
    ULONG core_ret_len = 0;
    if (nt_query_system_info_(kSystemProcessorPerformanceInformation, core_info.data(),
            static_cast<ULONG>(core_info.size() * sizeof(NtSystemProcessorPerformanceInformation)), &core_ret_len) == kStatusSuccess &&
        core_ret_len >= sizeof(NtSystemProcessorPerformanceInformation)) {
        const size_t returned_cores = std::min<size_t>(core_info.size(), core_ret_len / sizeof(NtSystemProcessorPerformanceInformation));
        snap->core_cpu_percent.resize(returned_cores, 0.0);
        const bool has_prev = (prev_cores_.size() == returned_cores);
        if (!has_prev) prev_cores_.resize(returned_cores);
        double sum_core_pct = 0.0;
        for (size_t i = 0; i < returned_cores; ++i) {
            const uint64_t idle = static_cast<uint64_t>(core_info[i].IdleTime.QuadPart);
            const uint64_t kernel = static_cast<uint64_t>(core_info[i].KernelTime.QuadPart);
            const uint64_t user = static_cast<uint64_t>(core_info[i].UserTime.QuadPart);
            if (has_prev) {
                const uint64_t id = idle >= prev_cores_[i].idle_time ? (idle - prev_cores_[i].idle_time) : 0;
                const uint64_t kd = kernel >= prev_cores_[i].kernel_time ? (kernel - prev_cores_[i].kernel_time) : 0;
                const uint64_t ud = user >= prev_cores_[i].user_time ? (user - prev_cores_[i].user_time) : 0;
                total_system_time_delta += (kd + ud);
                const double pct = ComputeCoreCpuPercent(id, kd, ud);
                snap->core_cpu_percent[i] = pct; sum_core_pct += pct;
            }
            prev_cores_[i] = PrevCoreSample{idle, kernel, user};
        }
        if (has_prev && returned_cores > 0) snap->total_cpu_percent = sum_core_pct / static_cast<double>(returned_cores);
    }

    const bool want_gpu = poll_gpu_.load(), want_sensors = poll_sensors_.load();
    if (want_gpu || want_sensors) {
        if (!gpu_monitor_) gpu_monitor_ = std::make_unique<GpuMonitor>();
        last_gpu_ = gpu_monitor_->Sample(want_sensors);
        snap->cpu_current_mhz = QueryCurrentCpuClockMhz();
    }
    snap->gpu = last_gpu_;
    snap->cpu_temp_c = last_gpu_.cpu_temp_c;

    ULONG ret_len = 0; NTSTATUS proc_status = kStatusInfoLengthMismatch;
    for (int attempt = 0; attempt < 6; ++attempt) {
        proc_status = nt_query_system_info_(kSystemProcessInformation, proc_buffer_.data(), static_cast<ULONG>(proc_buffer_.size()), &ret_len);
        if (proc_status != kStatusInfoLengthMismatch) break;
        const size_t next_size = std::min<size_t>(kMaxProcBufferBytes, std::max<size_t>(proc_buffer_.size() * 2, static_cast<size_t>(ret_len) + 65536));
        if (next_size <= proc_buffer_.size()) break;
        proc_buffer_.resize(next_size);
    }

    std::unordered_set<uint32_t> app_pids;
    EnumWindows(&EnumAppWindowsProc, reinterpret_cast<LPARAM>(&app_pids));
    std::unordered_map<uint32_t, PrevProcSample> next_prev_procs;
    if (proc_status == kStatusSuccess && proc_buffer_.size() >= sizeof(NtSystemProcessInformation)) {
        size_t offset = 0, visited = 0;
        while (visited < 16384 && offset + sizeof(NtSystemProcessInformation) <= proc_buffer_.size()) {
            const auto* spi = reinterpret_cast<const NtSystemProcessInformation*>(proc_buffer_.data() + offset);
            ++visited;
            ProcessEntry entry{};
            entry.pid = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(spi->UniqueProcessId));
            entry.is_app = (entry.pid != 0 && app_pids.count(entry.pid) > 0);
            entry.parent_pid = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(spi->InheritedFromUniqueProcessId));
            entry.session_id = spi->SessionId; entry.thread_count = spi->NumberOfThreads;
            entry.handle_count = spi->HandleCount; entry.base_priority = spi->BasePriority; entry.create_time = spi->CreateTime.QuadPart;
            if (entry.pid == 0) entry.name = "System Idle Process";
            else if (spi->ImageName.Buffer != nullptr && spi->ImageName.Length > 0) entry.name = WideToUtf8(spi->ImageName.Buffer, spi->ImageName.Length / sizeof(wchar_t));
            else entry.name = "System";
            entry.working_set_bytes = static_cast<uint64_t>(spi->WorkingSetSize);
            entry.private_bytes = static_cast<uint64_t>(spi->PrivatePageCount);
            entry.pagefile_bytes = static_cast<uint64_t>(spi->PagefileUsage);
            const uint64_t proc_cpu = static_cast<uint64_t>(spi->KernelTime.QuadPart) + static_cast<uint64_t>(spi->UserTime.QuadPart);
            const uint64_t rb = static_cast<uint64_t>(spi->ReadTransferCount.QuadPart);
            const uint64_t wb = static_cast<uint64_t>(spi->WriteTransferCount.QuadPart);
            auto it = prev_procs_.find(entry.pid);
            if (it != prev_procs_.end() && it->second.create_time == entry.create_time) {
                const uint64_t cd = proc_cpu >= it->second.cpu_time_100ns ? (proc_cpu - it->second.cpu_time_100ns) : 0;
                const uint64_t rd = rb >= it->second.read_bytes ? (rb - it->second.read_bytes) : 0;
                const uint64_t wd = wb >= it->second.write_bytes ? (wb - it->second.write_bytes) : 0;
                if (entry.pid != 0) entry.cpu_percent = ComputeProcessCpuPercent(cd, total_system_time_delta);
                entry.io_read_bps = ComputeBytesPerSec(rd, elapsed_sec);
                entry.io_write_bps = ComputeBytesPerSec(wd, elapsed_sec);
            }
            next_prev_procs.emplace(entry.pid, PrevProcSample{entry.create_time, proc_cpu, rb, wb});
            snap->total_threads += entry.thread_count; snap->total_handles += entry.handle_count;
            snap->processes.push_back(std::move(entry));
            if (spi->NextEntryOffset == 0 || spi->NextEntryOffset > proc_buffer_.size() - offset) break;
            offset += spi->NextEntryOffset;
        }
    }

    prev_procs_ = std::move(next_prev_procs);
    snap->total_processes = static_cast<uint32_t>(snap->processes.size());
    PushHistorySample(cpu_history_, static_cast<float>(snap->total_cpu_percent));
    PushHistorySample(ram_history_, static_cast<float>(snap->memory.memory_load_percent));
    PushHistorySample(gpu_history_, static_cast<float>(snap->gpu.utilization_percent));
    const float vram_pct = snap->gpu.vram_dedicated_bytes > 0
        ? static_cast<float>(std::clamp((static_cast<double>(snap->gpu.vram_used_bytes) / static_cast<double>(snap->gpu.vram_dedicated_bytes)) * 100.0, 0.0, 100.0))
        : 0.0f;
    PushHistorySample(vram_history_, vram_pct);
    snap->cpu_history = cpu_history_; snap->ram_history = ram_history_; snap->gpu_history = gpu_history_; snap->vram_history = vram_history_;
    { std::lock_guard<std::mutex> lock(snapshot_mutex_); latest_snapshot_ = std::move(snap); }
    if (notify_event_ != nullptr) SetEvent(static_cast<HANDLE>(notify_event_));
}
}  // namespace taskbai
