#include "gpu_monitor.hpp"
#include "metrics.hpp"
#include <windows.h>
#include <dxgi1_4.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace taskbai {
namespace {
std::string WideToUtf8Z(const wchar_t* s) {
    if (s == nullptr || s[0] == L'\0') return {};
    const int len = static_cast<int>(std::wcslen(s));
    const int needed = WideCharToMultiByte(CP_UTF8, 0, s, len, nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, s, len, out.data(), needed, nullptr, nullptr);
    return out;
}

using AdlMallocFn = void*(__stdcall*)(int);
using AdlMainControlCreateFn = int(__cdecl*)(AdlMallocFn, int);
using AdlMainControlDestroyFn = int(__cdecl*)();
using AdlAdapterNumFn = int(__cdecl*)(int*);
struct AdlTemperature { int iSize; int iTemperature; };
struct AdlPmActivity { int iSize; int iEngineClock; int iMemoryClock; int iVddc; int iActivityPercent; int iCurrentPerformanceLevel; int iCurrentBusSpeed; int iCurrentBusLanes; int iMaximumBusLanes; int iReserved; };
struct AdlFanSpeedValue { int iSize; int iSpeedType; int iFanSpeed; int iFlags; };
using AdlOverdrive5TempGetFn = int(__cdecl*)(int, int, AdlTemperature*);
using AdlOverdrive5ActivityGetFn = int(__cdecl*)(int, AdlPmActivity*);
using AdlOverdrive5FanGetFn = int(__cdecl*)(int, int, AdlFanSpeedValue*);
void* __stdcall AdlAlloc(int size) { return std::malloc(static_cast<size_t>(size > 0 ? size : 1)); }

using NvQueryInterfaceFn = void*(__cdecl*)(unsigned int);
using NvInitializeFn = int(__cdecl*)();
using NvUnloadFn = int(__cdecl*)();
using NvEnumPhysicalGPUsFn = int(__cdecl*)(void* handles[64], unsigned int* count);
struct NvThermalSensor { int controller; int defaultMinTemp; int defaultMaxTemp; int currentTemp; int target; };
struct NvThermalSettingsV2 { unsigned int version; unsigned int count; NvThermalSensor sensor[3]; };
struct NvClockEntry { unsigned int bIsPresent : 1; unsigned int reserved : 31; unsigned int frequency; };
struct NvClockFreqsV2 { unsigned int version; unsigned int clockType : 2; unsigned int reserved : 22; unsigned int reserved1 : 8; NvClockEntry domain[32]; };
using NvGetThermalFn = int(__cdecl*)(void*, unsigned int, NvThermalSettingsV2*);
using NvGetClocksFn = int(__cdecl*)(void*, NvClockFreqsV2*);
using NvGetTachFn = int(__cdecl*)(void*, unsigned int*);
}  // namespace

struct GpuMonitor::Impl {
    Microsoft::WRL::ComPtr<IDXGIAdapter3> adapter;
    std::string adapter_name;
    uint32_t vendor_id = 0;
    uint64_t dedicated_vram = 0;
    uint64_t shared_vram = 0;

    PDH_HQUERY pdh_query = nullptr;
    PDH_HCOUNTER gpu_counter = nullptr;
    PDH_HCOUNTER vram_proc_counter = nullptr;
    PDH_HCOUNTER disk_read_counter = nullptr;
    PDH_HCOUNTER disk_write_counter = nullptr;
    bool pdh_primed = false;
    uint32_t pdh_fail_count = 0;
    uint32_t sample_count = 0;

    // Reusable PDH scratch buffers (avoid per-second heap churn)
    std::vector<uint8_t> gpu_buf;
    std::vector<uint8_t> vram_buf;
    std::vector<uint8_t> disk_read_buf;
    std::vector<uint8_t> disk_write_buf;

    HMODULE adl_dll = nullptr;
    bool adl_created = false;
    bool adl_ready = false;
    int adl_adapter_index = 0;
    AdlMainControlDestroyFn adl_destroy = nullptr;
    AdlOverdrive5TempGetFn adl_temp = nullptr;
    AdlOverdrive5ActivityGetFn adl_activity = nullptr;
    AdlOverdrive5FanGetFn adl_fan = nullptr;

    HMODULE nv_dll = nullptr;
    bool nv_initialized = false;
    bool nv_ready = false;
    void* nv_gpu = nullptr;
    NvUnloadFn nv_unload = nullptr;
    NvGetThermalFn nv_thermal = nullptr;
    NvGetClocksFn nv_clocks = nullptr;
    NvGetTachFn nv_tach = nullptr;

    void InitDxgi() {
        Microsoft::WRL::ComPtr<IDXGIFactory4> factory;
        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(factory.GetAddressOf())))) return;
        Microsoft::WRL::ComPtr<IDXGIAdapter1> best_adapter;
        DXGI_ADAPTER_DESC1 best_desc{};
        uint64_t best_vram = 0;
        for (UINT i = 0;; ++i) {
            Microsoft::WRL::ComPtr<IDXGIAdapter1> cand;
            if (factory->EnumAdapters1(i, cand.GetAddressOf()) == DXGI_ERROR_NOT_FOUND) break;
            DXGI_ADAPTER_DESC1 desc{};
            if (FAILED(cand->GetDesc1(&desc)) || (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0) continue;
            if (!best_adapter || desc.DedicatedVideoMemory > best_vram) {
                best_adapter = cand; best_desc = desc; best_vram = desc.DedicatedVideoMemory;
            }
        }
        if (best_adapter) {
            best_adapter.As(&adapter);
            adapter_name = WideToUtf8Z(best_desc.Description);
            vendor_id = best_desc.VendorId;
            dedicated_vram = best_desc.DedicatedVideoMemory;
            shared_vram = best_desc.SharedSystemMemory;
        }
    }

    void ResetPdh() {
        if (pdh_query != nullptr) {
            PdhCloseQuery(pdh_query);
            pdh_query = nullptr;
            gpu_counter = nullptr;
            vram_proc_counter = nullptr;
            disk_read_counter = nullptr;
            disk_write_counter = nullptr;
            pdh_primed = false;
        }
        InitPdh();
    }

    void InitPdh() {
        if (PdhOpenQueryW(nullptr, 0, &pdh_query) != ERROR_SUCCESS) { pdh_query = nullptr; return; }
        if (PdhAddEnglishCounterW(pdh_query, L"\\GPU Engine(*)\\Utilization Percentage", 0, &gpu_counter) != ERROR_SUCCESS) {
            gpu_counter = nullptr;
        }
        if (PdhAddEnglishCounterW(pdh_query, L"\\GPU Process Memory(*)\\Dedicated Usage", 0, &vram_proc_counter) != ERROR_SUCCESS) {
            vram_proc_counter = nullptr;
        }
        if (PdhAddEnglishCounterW(pdh_query, L"\\PhysicalDisk(*)\\Disk Read Bytes/sec", 0, &disk_read_counter) != ERROR_SUCCESS) {
            disk_read_counter = nullptr;
        }
        if (PdhAddEnglishCounterW(pdh_query, L"\\PhysicalDisk(*)\\Disk Write Bytes/sec", 0, &disk_write_counter) != ERROR_SUCCESS) {
            disk_write_counter = nullptr;
        }
        if (gpu_counter == nullptr && vram_proc_counter == nullptr && disk_read_counter == nullptr && disk_write_counter == nullptr) {
            PdhCloseQuery(pdh_query); pdh_query = nullptr; return;
        }
        PdhCollectQueryData(pdh_query);
        pdh_primed = true;
    }

    void InitVendorSensors() {
        if (vendor_id == 0x1002) {
            adl_dll = LoadLibraryW(L"atiadlxx.dll");
            if (adl_dll != nullptr) {
                auto create_fn = reinterpret_cast<AdlMainControlCreateFn>(GetProcAddress(adl_dll, "ADL_Main_Control_Create"));
                adl_destroy = reinterpret_cast<AdlMainControlDestroyFn>(GetProcAddress(adl_dll, "ADL_Main_Control_Destroy"));
                auto num_fn = reinterpret_cast<AdlAdapterNumFn>(GetProcAddress(adl_dll, "ADL_Adapter_NumberOfAdapters_Get"));
                adl_temp = reinterpret_cast<AdlOverdrive5TempGetFn>(GetProcAddress(adl_dll, "ADL_Overdrive5_Temperature_Get"));
                adl_activity = reinterpret_cast<AdlOverdrive5ActivityGetFn>(GetProcAddress(adl_dll, "ADL_Overdrive5_CurrentActivity_Get"));
                adl_fan = reinterpret_cast<AdlOverdrive5FanGetFn>(GetProcAddress(adl_dll, "ADL_Overdrive5_FanSpeed_Get"));
                if (create_fn != nullptr && create_fn(&AdlAlloc, 1) == 0) {
                    adl_created = true;
                    int count = 0;
                    if (num_fn != nullptr && num_fn(&count) == 0 && count > 0) {
                        adl_adapter_index = 0;
                        adl_ready = true;
                    }
                }
            }
        } else if (vendor_id == 0x10DE) {
            nv_dll = LoadLibraryW(L"nvapi64.dll");
            if (nv_dll != nullptr) {
                auto qi = reinterpret_cast<NvQueryInterfaceFn>(GetProcAddress(nv_dll, "nvapi_QueryInterface"));
                if (qi != nullptr) {
                    auto init_fn = reinterpret_cast<NvInitializeFn>(qi(0x0150E828u));
                    nv_unload = reinterpret_cast<NvUnloadFn>(qi(0xD22BDD7Eu));
                    auto enum_fn = reinterpret_cast<NvEnumPhysicalGPUsFn>(qi(0xE5AC921Fu));
                    nv_thermal = reinterpret_cast<NvGetThermalFn>(qi(0xE3640A56u));
                    nv_clocks = reinterpret_cast<NvGetClocksFn>(qi(0xDCB616C3u));
                    nv_tach = reinterpret_cast<NvGetTachFn>(qi(0x5F608315u));
                    if (init_fn != nullptr && init_fn() == 0) {
                        nv_initialized = true;
                        void* gpus[64]{};
                        unsigned int count = 0;
                        if (enum_fn != nullptr && enum_fn(gpus, &count) == 0 && count > 0) {
                            nv_gpu = gpus[0];
                            nv_ready = true;
                        }
                    }
                }
            }
        }
    }

    ~Impl() {
        if (pdh_query != nullptr) PdhCloseQuery(pdh_query);
        if (adl_created && adl_destroy != nullptr) adl_destroy();
        if (adl_dll != nullptr) FreeLibrary(adl_dll);
        if (nv_initialized && nv_unload != nullptr) nv_unload();
        if (nv_dll != nullptr) FreeLibrary(nv_dll);
    }
};

GpuMonitor::GpuMonitor() : impl_(new Impl()) {
    impl_->InitDxgi();
    impl_->InitPdh();
    impl_->InitVendorSensors();
}
GpuMonitor::~GpuMonitor() { delete impl_; impl_ = nullptr; }

GpuLiveMetrics GpuMonitor::Sample(bool include_sensors) {
    GpuLiveMetrics out{};
    if (impl_ == nullptr || !impl_->adapter) return out;
    out.available = true;
    out.adapter_name = impl_->adapter_name;
    out.vram_dedicated_bytes = impl_->dedicated_vram;
    out.shared_total_bytes = impl_->shared_vram;

    DXGI_QUERY_VIDEO_MEMORY_INFO local_mem{};
    if (SUCCEEDED(impl_->adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &local_mem))) {
        out.vram_used_bytes = local_mem.CurrentUsage;
        out.vram_budget_bytes = local_mem.Budget > 0 ? local_mem.Budget : impl_->dedicated_vram;
    }
    DXGI_QUERY_VIDEO_MEMORY_INFO nonlocal_mem{};
    if (SUCCEEDED(impl_->adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &nonlocal_mem))) {
        out.shared_used_bytes = nonlocal_mem.CurrentUsage;
    }

    ++impl_->sample_count;
    if (impl_->pdh_query == nullptr && (impl_->sample_count % 15 == 0)) {
        impl_->InitPdh();
    }
    const PDH_STATUS collect_st = (impl_->pdh_query != nullptr) ? PdhCollectQueryData(impl_->pdh_query) : PDH_INVALID_HANDLE;
    if (collect_st != ERROR_SUCCESS) {
        if (++impl_->pdh_fail_count >= 3) {
            impl_->pdh_fail_count = 0;
            impl_->ResetPdh();
        }
    } else if (impl_->pdh_primed) {
        impl_->pdh_fail_count = 0;


        if (impl_->gpu_counter != nullptr) {
            DWORD buf_size = 0, item_count = 0;
            PDH_STATUS st = PdhGetFormattedCounterArrayW(impl_->gpu_counter, PDH_FMT_DOUBLE, &buf_size, &item_count, nullptr);
            if (st == static_cast<PDH_STATUS>(PDH_MORE_DATA) && buf_size > 0 && buf_size < 16 * 1024 * 1024) {
                if (impl_->gpu_buf.size() < buf_size) impl_->gpu_buf.resize(buf_size);
                auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(impl_->gpu_buf.data());
                if (PdhGetFormattedCounterArrayW(impl_->gpu_counter, PDH_FMT_DOUBLE, &buf_size, &item_count, items) == ERROR_SUCCESS) {
                    double eng_3d = 0.0, eng_max = 0.0;
                    for (DWORD i = 0; i < item_count; ++i) {
                        if (items[i].FmtValue.CStatus != ERROR_SUCCESS) continue;
                        const double val = items[i].FmtValue.doubleValue;
                        if (!std::isfinite(val) || val <= 0.0) continue;
                        if (items[i].szName != nullptr) {
                            if (wcsstr(items[i].szName, L"engtype_3D") != nullptr) eng_3d += val;
                            uint32_t pid = 0;
                            if (ParsePdhInstancePid(items[i].szName, pid) && pid != 0) {
                                double& acc = out.per_pid_gpu_percent[pid];
                                acc = std::min(100.0, acc + val);
                            }
                        }
                        if (val > eng_max) eng_max = val;
                    }
                    out.utilization_percent = std::clamp(std::max(eng_3d, eng_max), 0.0, 100.0);
                }
            }
        }

        if (impl_->vram_proc_counter != nullptr) {
            DWORD vbuf_size = 0, vitem_count = 0;
            PDH_STATUS vst = PdhGetFormattedCounterArrayW(impl_->vram_proc_counter, PDH_FMT_LARGE, &vbuf_size, &vitem_count, nullptr);
            if (vst == static_cast<PDH_STATUS>(PDH_MORE_DATA) && vbuf_size > 0 && vbuf_size < 16 * 1024 * 1024) {
                if (impl_->vram_buf.size() < vbuf_size) impl_->vram_buf.resize(vbuf_size);
                auto* vitems = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(impl_->vram_buf.data());
                if (PdhGetFormattedCounterArrayW(impl_->vram_proc_counter, PDH_FMT_LARGE, &vbuf_size, &vitem_count, vitems) == ERROR_SUCCESS) {
                    for (DWORD i = 0; i < vitem_count; ++i) {
                        if (vitems[i].FmtValue.CStatus != ERROR_SUCCESS || vitems[i].szName == nullptr) continue;
                        const LONGLONG bytes = vitems[i].FmtValue.largeValue;
                        if (bytes <= 0) continue;
                        uint32_t pid = 0;
                        if (ParsePdhInstancePid(vitems[i].szName, pid) && pid != 0) {
                            out.per_pid_vram_bytes[pid] += static_cast<uint64_t>(bytes);
                        }
                    }
                }
            }
        }

        if (include_sensors && (impl_->disk_read_counter != nullptr || impl_->disk_write_counter != nullptr)) {
            std::unordered_map<std::string, DiskDriveSample> disk_map;
            auto poll_disk = [&](PDH_HCOUNTER ctr, std::vector<uint8_t>& buf, bool is_read) {
                if (ctr == nullptr) return;
                DWORD bsz = 0, cnt = 0;
                if (PdhGetFormattedCounterArrayW(ctr, PDH_FMT_DOUBLE, &bsz, &cnt, nullptr) != static_cast<PDH_STATUS>(PDH_MORE_DATA) ||
                    bsz == 0 || bsz >= 4 * 1024 * 1024) {
                    return;
                }
                if (buf.size() < bsz) buf.resize(bsz);
                auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buf.data());
                if (PdhGetFormattedCounterArrayW(ctr, PDH_FMT_DOUBLE, &bsz, &cnt, items) != ERROR_SUCCESS) return;
                for (DWORD i = 0; i < cnt; ++i) {
                    if (items[i].FmtValue.CStatus != ERROR_SUCCESS || items[i].szName == nullptr) continue;
                    if (std::wcscmp(items[i].szName, L"_Total") == 0) continue;
                    const double v = items[i].FmtValue.doubleValue;
                    if (!std::isfinite(v) || v < 0.0) continue;
                    std::string name = WideToUtf8Z(items[i].szName);
                    if (name.empty()) continue;
                    auto& entry = disk_map[name];
                    entry.name = name;
                    if (is_read) entry.read_bps = v;
                    else entry.write_bps = v;
                }
            };
            poll_disk(impl_->disk_read_counter, impl_->disk_read_buf, true);
            poll_disk(impl_->disk_write_counter, impl_->disk_write_buf, false);

            out.per_disk.reserve(disk_map.size());
            for (auto& kv : disk_map) out.per_disk.push_back(std::move(kv.second));
            std::sort(out.per_disk.begin(), out.per_disk.end(), [](const DiskDriveSample& a, const DiskDriveSample& b) {
                return a.name < b.name;
            });
        }
    }

    if (include_sensors) {
        if (impl_->adl_ready) {
            out.sensor_source = "AMD ADL";
            if (impl_->adl_temp != nullptr) {
                AdlTemperature t{}; t.iSize = sizeof(t);
                if (impl_->adl_temp(impl_->adl_adapter_index, 0, &t) == 0 && t.iTemperature > 0) {
                    out.temperature_c = t.iTemperature / 1000; out.has_sensors = true;
                }
            }
            if (impl_->adl_activity != nullptr) {
                AdlPmActivity act{}; act.iSize = sizeof(act);
                if (impl_->adl_activity(impl_->adl_adapter_index, &act) == 0) {
                    if (act.iEngineClock > 0) out.core_clock_mhz = act.iEngineClock / 100;
                    if (act.iMemoryClock > 0) out.mem_clock_mhz = act.iMemoryClock / 100;
                    if (out.utilization_percent <= 0.01 && act.iActivityPercent >= 0 && act.iActivityPercent <= 100) {
                        out.utilization_percent = static_cast<double>(act.iActivityPercent);
                    }
                    out.has_sensors = true;
                }
            }
            if (impl_->adl_fan != nullptr) {
                AdlFanSpeedValue fan_rpm{}; fan_rpm.iSize = sizeof(fan_rpm); fan_rpm.iSpeedType = 2;
                if (impl_->adl_fan(impl_->adl_adapter_index, 0, &fan_rpm) == 0 && fan_rpm.iFanSpeed >= 0) {
                    out.fan_rpm = fan_rpm.iFanSpeed; out.has_sensors = true;
                }
                AdlFanSpeedValue fan_pct{}; fan_pct.iSize = sizeof(fan_pct); fan_pct.iSpeedType = 1;
                if (impl_->adl_fan(impl_->adl_adapter_index, 0, &fan_pct) == 0 && fan_pct.iFanSpeed >= 0) {
                    out.fan_percent = fan_pct.iFanSpeed; out.has_sensors = true;
                }
            }
        } else if (impl_->nv_ready && impl_->nv_gpu != nullptr) {
            out.sensor_source = "NVIDIA NVAPI";
            if (impl_->nv_thermal != nullptr) {
                NvThermalSettingsV2 ts{}; ts.version = sizeof(NvThermalSettingsV2) | (2u << 16);
                if (impl_->nv_thermal(impl_->nv_gpu, 0, &ts) == 0 && ts.count > 0) {
                    out.temperature_c = ts.sensor[0].currentTemp; out.has_sensors = true;
                }
            }
            if (impl_->nv_clocks != nullptr) {
                NvClockFreqsV2 clk{}; clk.version = sizeof(NvClockFreqsV2) | (2u << 16); clk.clockType = 0;
                if (impl_->nv_clocks(impl_->nv_gpu, &clk) == 0) {
                    if (clk.domain[0].bIsPresent) out.core_clock_mhz = static_cast<int32_t>(clk.domain[0].frequency / 1000u);
                    if (clk.domain[4].bIsPresent) out.mem_clock_mhz = static_cast<int32_t>(clk.domain[4].frequency / 1000u);
                    out.has_sensors = true;
                }
            }
            if (impl_->nv_tach != nullptr) {
                unsigned int rpm = 0;
                if (impl_->nv_tach(impl_->nv_gpu, &rpm) == 0) { out.fan_rpm = static_cast<int32_t>(rpm); out.has_sensors = true; }
            }
        }
    }
    return out;
}
}  // namespace taskbai
