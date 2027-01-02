#include "nt_snapshot.hpp"

#include "hardware_info.hpp"
#include "metrics.hpp"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <ws2ipdef.h>
#include <windows.h>
#include <iphlpapi.h>
#include <netioapi.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <unordered_map>

namespace taskbai {
namespace {

using NTSTATUS = LONG;
constexpr NTSTATUS kStatusSuccess = 0x00000000L;
constexpr NTSTATUS kStatusInfoLengthMismatch = static_cast<NTSTATUS>(0xC0000004L);
constexpr ULONG kSystemProcessInformation = 5;
constexpr ULONG kSystemProcessorPerformanceInformation = 8;
constexpr size_t kInitialProcBufferBytes = 256 * 1024;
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
struct NtSystemProcessorPerformanceInformation {
    LARGE_INTEGER IdleTime; LARGE_INTEGER KernelTime; LARGE_INTEGER UserTime;
    LARGE_INTEGER DpcTime; LARGE_INTEGER InterruptTime; ULONG InterruptCount;
};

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
    const int len = GetWindowTextLengthW(hwnd);
    if (len <= 0) return TRUE;

    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == 0) return TRUE;

    auto* map = reinterpret_cast<std::unordered_map<uint32_t, std::string>*>(lparam);
    if (map->find(static_cast<uint32_t>(pid)) == map->end()) {
        std::wstring title(static_cast<size_t>(len) + 1, L'\0');
        const int copied = GetWindowTextW(hwnd, title.data(), len + 1);
        if (copied > 0) {
            map->emplace(static_cast<uint32_t>(pid), WideToUtf8(title.data(), static_cast<size_t>(copied)));
        }
    }
    return TRUE;
}

std::string QueryExeFileDescription(const wchar_t* exe_path, std::vector<uint8_t>& buf) {
    DWORD handle = 0;
    const DWORD size = GetFileVersionInfoSizeW(exe_path, &handle);
    if (size == 0 || size > 2 * 1024 * 1024) return {};

    if (buf.size() < size) buf.resize(size);
    if (!GetFileVersionInfoW(exe_path, 0, size, buf.data())) return {};

    struct LangCodePage { WORD lang; WORD code_page; };
    LangCodePage* trans = nullptr;
    UINT trans_len = 0;
    if (!VerQueryValueW(buf.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void**>(&trans), &trans_len) ||
        trans == nullptr || trans_len < sizeof(LangCodePage)) {
        return {};
    }

    wchar_t subblock[128]{};
    swprintf_s(subblock, L"\\StringFileInfo\\%04x%04x\\FileDescription", trans[0].lang, trans[0].code_page);
    wchar_t* desc = nullptr;
    UINT desc_len = 0;
    if (!VerQueryValueW(buf.data(), subblock, reinterpret_cast<void**>(&desc), &desc_len) ||
        desc == nullptr || desc_len <= 1) {
        return {};
    }

    size_t actual_len = desc_len;
    while (actual_len > 0 && desc[actual_len - 1] == L'\0') --actual_len;
    std::string utf8 = WideToUtf8(desc, actual_len);
    while (!utf8.empty() && (utf8.front() == ' ' || utf8.front() == '\t')) utf8.erase(utf8.begin());
    while (!utf8.empty() && (utf8.back() == ' ' || utf8.back() == '\t')) utf8.pop_back();
    return utf8;
}

struct RawAdapterSample {
    uint64_t luid = 0;
    std::string name;
    uint64_t in_octets = 0;
    uint64_t out_octets = 0;
    uint64_t link_speed = 0;
};

bool SampleNetworkTotals(
    uint64_t& out_in_bytes,
    uint64_t& out_out_bytes,
    uint32_t& out_active_count,
    std::vector<RawAdapterSample>& out_adapters
) {
    PMIB_IF_TABLE2 table = nullptr;
    if (GetIfTable2(&table) != NO_ERROR || table == nullptr) {
        return false;
    }

    uint64_t total_in = 0;
    uint64_t total_out = 0;
    uint32_t active = 0;
    out_adapters.clear();

    for (ULONG i = 0; i < table->NumEntries; ++i) {
        const MIB_IF_ROW2& row = table->Table[i];
        if (row.OperStatus != IfOperStatusUp) continue;
        if (row.Type == IF_TYPE_SOFTWARE_LOOPBACK || row.Type == IF_TYPE_TUNNEL) continue;
        if (!row.InterfaceAndOperStatusFlags.HardwareInterface) continue;
        total_in += row.InOctets;
        total_out += row.OutOctets;
        ++active;

        RawAdapterSample a{};
        a.luid = row.InterfaceLuid.Value;
        const wchar_t* label = row.Alias[0] != L'\0' ? row.Alias : row.Description;
        a.name = WideToUtf8(label, std::wcslen(label));
        if (a.name.empty()) a.name = "Adapter " + std::to_string(active);
        a.in_octets = row.InOctets;
        a.out_octets = row.OutOctets;
        a.link_speed = row.ReceiveLinkSpeed;
        out_adapters.push_back(std::move(a));
    }

    FreeMibTable(table);
    out_in_bytes = total_in;
    out_out_bytes = total_out;
    out_active_count = active;
    return true;
}

void PushHistorySample(std::array<float, kHistoryLength>& history, float value) {
    std::memmove(history.data(), history.data() + 1, (kHistoryLength - 1) * sizeof(float));
    history.back() = value;
}

}  // namespace

SnapshotEngine::SnapshotEngine() {
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (ntdll != nullptr) {
        nt_query_system_info_ = reinterpret_cast<NtQuerySystemInformationFn>(GetProcAddress(ntdll, "NtQuerySystemInformation"));
    }
    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    logical_cpu_count_ = si.dwNumberOfProcessors > 0 ? si.dwNumberOfProcessors : 1;
    LARGE_INTEGER freq{};
    if (QueryPerformanceFrequency(&freq) && freq.QuadPart > 0) qpc_freq_ = static_cast<uint64_t>(freq.QuadPart);

    proc_buffer_.resize(kInitialProcBufferBytes);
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
    net_etw_.Stop();
}

void SnapshotEngine::SetIntervalMs(uint32_t interval_ms) { interval_ms_.store(std::clamp(interval_ms, 250u, 10000u)); wake_cv_.notify_all(); }
void SnapshotEngine::SetPaused(bool paused) { paused_.store(paused); if (!paused) RequestImmediateRefresh(); }
void SnapshotEngine::SetWindowMinimized(bool minimized) { const bool prev = minimized_.exchange(minimized); if (prev && !minimized) RequestImmediateRefresh(); }
void SnapshotEngine::SetTrayOnlyMode(bool tray_only) { const bool prev = tray_only_.exchange(tray_only); if (prev && !tray_only) RequestImmediateRefresh(); }
void SnapshotEngine::SetNetEtwCaptureEnabled(bool enabled) {
    net_etw_.SetCaptureEnabled(enabled);
    const bool prev = want_etw_.exchange(enabled);
    if (prev != enabled) RequestImmediateRefresh();
}
void SnapshotEngine::SetGpuPollingScope(bool poll_gpu, bool poll_sensors) {
    const bool wg = poll_gpu_.exchange(poll_gpu), ws = poll_sensors_.exchange(poll_sensors);
    if ((!wg && poll_gpu) || (!ws && poll_sensors)) RequestImmediateRefresh();
}
void SnapshotEngine::RequestImmediateRefresh() { { std::lock_guard<std::mutex> lock(wake_mutex_); refresh_requested_ = true; } wake_cv_.notify_all(); }
std::shared_ptr<const SystemSnapshot> SnapshotEngine::LatestSnapshot() const { std::lock_guard<std::mutex> lock(snapshot_mutex_); return latest_snapshot_; }

std::string SnapshotEngine::ResolveFileDescription(uint32_t pid, int64_t create_time, int& budget) {
    if (pid == 0 || pid == 4) return {};
    auto it = desc_cache_.find(pid);
    if (it != desc_cache_.end() && it->second.create_time == create_time) {
        return it->second.description;
    }
    if (budget <= 0) return {};
    --budget;



    std::string desc;
    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (proc != nullptr) {
        wchar_t path_buf[1024]{};
        DWORD len = static_cast<DWORD>(std::size(path_buf));
        if (QueryFullProcessImageNameW(proc, 0, path_buf, &len) && len > 0) {
            std::wstring key(path_buf, len);
            for (wchar_t& ch : key) {
                if (ch >= L'A' && ch <= L'Z') ch = static_cast<wchar_t>(ch - L'A' + L'a');
            }
            if (auto pit = path_desc_cache_.find(key); pit != path_desc_cache_.end()) {
                desc = pit->second;
            } else {
                desc = QueryExeFileDescription(path_buf, ver_info_buf_);
                if (path_desc_cache_.size() > 384u) path_desc_cache_.clear();
                path_desc_cache_.emplace(std::move(key), desc);
            }
        }
        CloseHandle(proc);
    }

    desc_cache_[pid] = CachedDesc{create_time, desc};
    return desc;
}

void SnapshotEngine::WorkerLoop() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    CollectOnce(tray_only_.load());
    while (running_.load()) {
        std::unique_lock<std::mutex> lock(wake_mutex_);
        wake_cv_.wait_for(lock, std::chrono::milliseconds(interval_ms_.load()), [this]() {
            return !running_.load() || refresh_requested_;
        });
        refresh_requested_ = false;
        lock.unlock();
        if (!running_.load()) break;
        const bool should_etw = want_etw_.load() && !minimized_.load() && !tray_only_.load() && !paused_.load();
        if (should_etw && !net_etw_.IsActive()) {
            net_etw_.Start();
            net_etw_.SetCaptureEnabled(true);
        } else if (!should_etw && net_etw_.IsActive()) {
            net_etw_.Stop();
        }
        if (!paused_.load() && !minimized_.load()) {
            CollectOnce(tray_only_.load());
        }
    }
    // Destroy COM/WMI and PDH monitors on the same worker thread that created them
    cpu_temp_monitor_.reset();
    gpu_monitor_.reset();
}

void SnapshotEngine::CollectOnce(bool tray_only) {
    LARGE_INTEGER now_qpc{};
    QueryPerformanceCounter(&now_qpc);
    const uint64_t current_qpc = static_cast<uint64_t>(now_qpc.QuadPart);
    double elapsed_sec = (prev_qpc_ != 0 && current_qpc > prev_qpc_ && qpc_freq_ > 0)
        ? (static_cast<double>(current_qpc - prev_qpc_) / static_cast<double>(qpc_freq_))
        : 0.0;
    prev_qpc_ = current_qpc;

    auto snap = std::make_shared<SystemSnapshot>();
    snap->sequence = ++sequence_;

    // 1. Memory
    MEMORYSTATUSEX mem{};
    mem.dwLength = sizeof(mem);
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

    // 2. Per-core CPU (always needed for both UI and tray live CPU bar)
    uint64_t total_system_time_delta = 0;
    NtSystemProcessorPerformanceInformation core_stack[64]{};
    std::vector<NtSystemProcessorPerformanceInformation> core_heap;
    NtSystemProcessorPerformanceInformation* core_info = core_stack;
    if (logical_cpu_count_ > 64) {
        core_heap.resize(logical_cpu_count_);
        core_info = core_heap.data();
    }
    ULONG core_ret_len = 0;
    if (nt_query_system_info_(kSystemProcessorPerformanceInformation, core_info,
            static_cast<ULONG>(logical_cpu_count_ * sizeof(NtSystemProcessorPerformanceInformation)), &core_ret_len) == kStatusSuccess &&
        core_ret_len >= sizeof(NtSystemProcessorPerformanceInformation)) {
        const size_t returned_cores = std::min<size_t>(logical_cpu_count_, core_ret_len / sizeof(NtSystemProcessorPerformanceInformation));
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
                snap->core_cpu_percent[i] = pct;
                sum_core_pct += pct;
            }
            prev_cores_[i] = PrevCoreSample{idle, kernel, user};
        }
        if (has_prev && returned_cores > 0) snap->total_cpu_percent = sum_core_pct / static_cast<double>(returned_cores);
    }

    // Ultra-light tray-only mode: skip process list, EnumWindows, PDH GPU, WMI, and network polling
    if (tray_only) {
        net_etw_.DrainBytes();
        PushHistorySample(cpu_history_, static_cast<float>(snap->total_cpu_percent));
        PushHistorySample(ram_history_, static_cast<float>(snap->memory.memory_load_percent));
        snap->cpu_history = cpu_history_;
        snap->ram_history = ram_history_;
        { std::lock_guard<std::mutex> lock(snapshot_mutex_); latest_snapshot_ = std::move(snap); }
        if (notify_event_ != nullptr) SetEvent(static_cast<HANDLE>(notify_event_));
        return;
    }

    // 3. Network throughput (total + per-adapter) via GetIfTable2
    uint64_t net_in = 0, net_out = 0;
    uint32_t net_adapters = 0;
    std::vector<RawAdapterSample> raw_adapters;
    if (SampleNetworkTotals(net_in, net_out, net_adapters, raw_adapters)) {
        snap->network.active_adapters = net_adapters;
        if (has_prev_net_ && elapsed_sec > 0.0) {
            const uint64_t in_d = net_in >= prev_net_in_ ? (net_in - prev_net_in_) : 0;
            const uint64_t out_d = net_out >= prev_net_out_ ? (net_out - prev_net_out_) : 0;
            snap->network.recv_bps = ComputeBytesPerSec(in_d, elapsed_sec);
            snap->network.sent_bps = ComputeBytesPerSec(out_d, elapsed_sec);
        }
        prev_net_in_ = net_in;
        prev_net_out_ = net_out;
        has_prev_net_ = true;

        next_adapters_.clear();
        snap->network_adapters.reserve(raw_adapters.size());
        for (const auto& a : raw_adapters) {
            NetworkAdapterSample ns{};
            ns.name = a.name;
            ns.link_speed_bps = a.link_speed;
            if (auto it = prev_adapters_.find(a.luid); it != prev_adapters_.end() && elapsed_sec > 0.0) {
                const uint64_t din = a.in_octets >= it->second.in_octets ? (a.in_octets - it->second.in_octets) : 0;
                const uint64_t dout = a.out_octets >= it->second.out_octets ? (a.out_octets - it->second.out_octets) : 0;
                ns.recv_bps = ComputeBytesPerSec(din, elapsed_sec);
                ns.sent_bps = ComputeBytesPerSec(dout, elapsed_sec);
            }
            next_adapters_.emplace(a.luid, PrevAdapterCounters{a.in_octets, a.out_octets});
            snap->network_adapters.push_back(std::move(ns));
        }
        prev_adapters_.swap(next_adapters_);
    }



    // 4. Tab-scoped GPU + Sensors + lightweight CPU clock (stack-buffered, ~0.01ms)
    snap->cpu_current_mhz = QueryCurrentCpuClockMhz();
    const bool want_gpu = poll_gpu_.load(), want_sensors = poll_sensors_.load();
    if (want_gpu || want_sensors) {
        if (!gpu_monitor_) gpu_monitor_ = std::make_unique<GpuMonitor>();
        last_gpu_ = gpu_monitor_->Sample(want_sensors);
        if (want_sensors) {
            if (!cpu_temp_monitor_) cpu_temp_monitor_ = std::make_unique<CpuTempMonitor>();
            last_cpu_temp_ = cpu_temp_monitor_->Sample(last_gpu_.cpu_temp_c);
        }
    }
    snap->gpu.available = last_gpu_.available;
    snap->gpu.adapter_name = last_gpu_.adapter_name;
    snap->gpu.utilization_percent = last_gpu_.utilization_percent;
    snap->gpu.vram_used_bytes = last_gpu_.vram_used_bytes;
    snap->gpu.vram_budget_bytes = last_gpu_.vram_budget_bytes;
    snap->gpu.vram_dedicated_bytes = last_gpu_.vram_dedicated_bytes;
    snap->gpu.shared_used_bytes = last_gpu_.shared_used_bytes;
    snap->gpu.shared_total_bytes = last_gpu_.shared_total_bytes;
    snap->gpu.has_sensors = last_gpu_.has_sensors;
    snap->gpu.temperature_c = last_gpu_.temperature_c;
    snap->gpu.core_clock_mhz = last_gpu_.core_clock_mhz;
    snap->gpu.mem_clock_mhz = last_gpu_.mem_clock_mhz;
    snap->gpu.fan_rpm = last_gpu_.fan_rpm;
    snap->gpu.fan_percent = last_gpu_.fan_percent;
    snap->gpu.sensor_source = last_gpu_.sensor_source;
    snap->disks = last_gpu_.per_disk;
    snap->cpu_temp_c = last_cpu_temp_.temp_c;
    snap->cpu_tjmax_c = last_cpu_temp_.tjmax_c;
    snap->cpu_core_temps_c = last_cpu_temp_.core_temps_c;
    snap->cpu_temp_source = last_cpu_temp_.source;

    // 5. Process list
    ULONG ret_len = 0;
    NTSTATUS proc_status = kStatusInfoLengthMismatch;
    for (int attempt = 0; attempt < 6; ++attempt) {
        proc_status = nt_query_system_info_(kSystemProcessInformation, proc_buffer_.data(), static_cast<ULONG>(proc_buffer_.size()), &ret_len);
        if (proc_status != kStatusInfoLengthMismatch) break;
        const size_t next_size = std::min<size_t>(kMaxProcBufferBytes, std::max<size_t>(proc_buffer_.size() * 2, static_cast<size_t>(ret_len) + 65536));
        if (next_size <= proc_buffer_.size()) break;
        proc_buffer_.resize(next_size);
    }

    app_windows_.clear();
    EnumWindows(&EnumAppWindowsProc, reinterpret_cast<LPARAM>(&app_windows_));

    const auto pid_net_bytes = net_etw_.DrainBytes();
    snap->etw_net_active = net_etw_.IsActive();
    next_prev_procs_.clear();
    int desc_budget = 16;  // Resolve up to 16 new FileDescriptions per snapshot so startup stays instant

    snap->processes.reserve(prev_procs_.size() + 16u);
    if (proc_status == kStatusSuccess && proc_buffer_.size() >= sizeof(NtSystemProcessInformation)) {
        size_t offset = 0, visited = 0;
        while (visited < 16384 && offset + sizeof(NtSystemProcessInformation) <= proc_buffer_.size()) {
            const auto* spi = reinterpret_cast<const NtSystemProcessInformation*>(proc_buffer_.data() + offset);
            ++visited;

            ProcessEntry entry{};
            entry.pid = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(spi->UniqueProcessId));
            entry.parent_pid = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(spi->InheritedFromUniqueProcessId));
            entry.session_id = spi->SessionId;
            entry.thread_count = spi->NumberOfThreads;
            entry.handle_count = spi->HandleCount;
            entry.base_priority = spi->BasePriority;
            entry.create_time = spi->CreateTime.QuadPart;

            if (entry.pid == 0) entry.name = "System Idle Process";
            else if (spi->ImageName.Buffer != nullptr && spi->ImageName.Length > 0) entry.name = WideToUtf8(spi->ImageName.Buffer, spi->ImageName.Length / sizeof(wchar_t));
            else entry.name = "System";

            auto win_it = app_windows_.find(entry.pid);
            if (entry.pid != 0 && win_it != app_windows_.end()) {
                entry.is_app = true;
                entry.display_name = win_it->second;
            } else {
                const std::string desc = ResolveFileDescription(entry.pid, entry.create_time, desc_budget);
                entry.display_name = !desc.empty() ? desc : entry.name;
            }

            entry.working_set_bytes = static_cast<uint64_t>(spi->WorkingSetSize);
            if (auto git = last_gpu_.per_pid_gpu_percent.find(entry.pid); git != last_gpu_.per_pid_gpu_percent.end()) {
                entry.gpu_percent = git->second;
            }
            if (auto vit = last_gpu_.per_pid_vram_bytes.find(entry.pid); vit != last_gpu_.per_pid_vram_bytes.end()) {
                entry.gpu_vram_bytes = vit->second;
            }
            if (auto nit = pid_net_bytes.find(entry.pid); nit != pid_net_bytes.end()) {
                entry.net_bps = ComputeBytesPerSec(nit->second, elapsed_sec);
            }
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
                snap->total_disk_read_bps += entry.io_read_bps;
                snap->total_disk_write_bps += entry.io_write_bps;
            }

            next_prev_procs_.emplace(entry.pid, PrevProcSample{entry.create_time, proc_cpu, rb, wb});
            snap->total_threads += entry.thread_count;
            snap->total_handles += entry.handle_count;
            snap->processes.push_back(std::move(entry));

            if (spi->NextEntryOffset == 0 || spi->NextEntryOffset > proc_buffer_.size() - offset) break;
            offset += spi->NextEntryOffset;
        }
    }

    prev_procs_.swap(next_prev_procs_);
    if ((sequence_ % 30u == 0u) && desc_cache_.size() > 128u) {
        for (auto it = desc_cache_.begin(); it != desc_cache_.end();) {
            auto pit = prev_procs_.find(it->first);
            if (pit == prev_procs_.end() || pit->second.create_time != it->second.create_time) {
                it = desc_cache_.erase(it);
            } else {
                ++it;
            }
        }
    }
    snap->total_processes = static_cast<uint32_t>(snap->processes.size());

    PushHistorySample(cpu_history_, static_cast<float>(snap->total_cpu_percent));
    PushHistorySample(ram_history_, static_cast<float>(snap->memory.memory_load_percent));
    PushHistorySample(gpu_history_, static_cast<float>(snap->gpu.utilization_percent));
    const float vram_pct = snap->gpu.vram_dedicated_bytes > 0
        ? static_cast<float>(std::clamp((static_cast<double>(snap->gpu.vram_used_bytes) / static_cast<double>(snap->gpu.vram_dedicated_bytes)) * 100.0, 0.0, 100.0))
        : 0.0f;
    PushHistorySample(vram_history_, vram_pct);
    const float net_mbps = static_cast<float>(((snap->network.recv_bps + snap->network.sent_bps) * 8.0) / 1000000.0);
    PushHistorySample(net_history_mbps_, net_mbps);
    const float disk_mbps = static_cast<float>((snap->total_disk_read_bps + snap->total_disk_write_bps) / (1024.0 * 1024.0));
    PushHistorySample(disk_history_mbps_, disk_mbps);

    snap->cpu_history = cpu_history_;
    snap->ram_history = ram_history_;
    snap->gpu_history = gpu_history_;
    snap->vram_history = vram_history_;
    snap->net_history_mbps = net_history_mbps_;
    snap->disk_history_mbps = disk_history_mbps_;

    { std::lock_guard<std::mutex> lock(snapshot_mutex_); latest_snapshot_ = std::move(snap); }
    if (notify_event_ != nullptr) SetEvent(static_cast<HANDLE>(notify_event_));
}

}  // namespace taskbai
