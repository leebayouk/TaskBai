#include "hardware_info.hpp"
#include <windows.h>
#include <dxgi1_4.h>
#include <intrin.h>
#include <powrprof.h>
#include <winioctl.h>
#include <wrl/client.h>
#include <cstdio>
#include <cstring>
#include <vector>

namespace taskbai {
namespace {
struct ProcessorPowerInfo { ULONG Number; ULONG MaxMhz; ULONG CurrentMhz; ULONG MhzLimit; ULONG MaxIdleState; ULONG CurrentIdleState; };
std::string WideToUtf8Z(const wchar_t* s) {
    if (s == nullptr || s[0] == L'\0') return {};
    const int len = static_cast<int>(std::wcslen(s));
    const int needed = WideCharToMultiByte(CP_UTF8, 0, s, len, nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, s, len, out.data(), needed, nullptr, nullptr);
    return out;
}
std::string TrimSpaces(std::string s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.erase(s.begin());
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.pop_back();
    return s;
}
void QueryCpuClocks(uint32_t& out_max_mhz, uint32_t& out_cur_mhz) {
    SYSTEM_INFO si{}; GetSystemInfo(&si);
    const DWORD count = si.dwNumberOfProcessors > 0 ? si.dwNumberOfProcessors : 1;
    ProcessorPowerInfo stack_buf[64]{};
    std::vector<ProcessorPowerInfo> heap_buf;
    ProcessorPowerInfo* ptr = stack_buf;
    if (count > 64) {
        heap_buf.resize(count);
        ptr = heap_buf.data();
    }
    if (CallNtPowerInformation(ProcessorInformation, nullptr, 0, ptr, static_cast<ULONG>(count * sizeof(ProcessorPowerInfo))) == 0) {
        uint32_t max_m = 0, cur_m = 0;
        for (DWORD i = 0; i < count; ++i) {
            if (ptr[i].MaxMhz > max_m) max_m = ptr[i].MaxMhz;
            if (ptr[i].CurrentMhz > cur_m) cur_m = ptr[i].CurrentMhz;
        }
        out_max_mhz = max_m; out_cur_mhz = cur_m;
    }
}
CpuStaticInfo CollectCpuInfo() {
    CpuStaticInfo cpu{};
    int regs[4]{};
    __cpuid(regs, 0);
    const int max_basic = regs[0];
    char vendor[13]{};
    std::memcpy(vendor + 0, &regs[1], 4); std::memcpy(vendor + 4, &regs[3], 4); std::memcpy(vendor + 8, &regs[2], 4);
    cpu.vendor = vendor;

    __cpuid(regs, static_cast<int>(0x80000000u));
    if (static_cast<unsigned int>(regs[0]) >= 0x80000004u) {
        char brand[49]{};
        for (unsigned int i = 0; i < 3; ++i) { __cpuid(regs, static_cast<int>(0x80000002u + i)); std::memcpy(brand + i * 16, regs, 16); }
        cpu.brand = TrimSpaces(brand);
    }

    std::vector<const char*> isa;
    if (max_basic >= 1) {
        __cpuid(regs, 1);
        if ((regs[2] & (1 << 20)) != 0) isa.push_back("SSE4.2");
        if ((regs[2] & (1 << 25)) != 0) isa.push_back("AES");
        if ((regs[2] & (1 << 28)) != 0) isa.push_back("AVX");
        if ((regs[2] & (1 << 12)) != 0) isa.push_back("FMA");
    }
    if (max_basic >= 7) {
        __cpuidex(regs, 7, 0);
        if ((regs[1] & (1 << 5)) != 0) isa.push_back("AVX2");
        if ((regs[1] & (1 << 16)) != 0) isa.push_back("AVX-512F");
    }
    for (size_t i = 0; i < isa.size(); ++i) { if (i > 0) cpu.instruction_sets += ", "; cpu.instruction_sets += isa[i]; }

    SYSTEM_INFO si{}; GetSystemInfo(&si);
    cpu.logical_threads = si.dwNumberOfProcessors;

    DWORD buf_len = 0;
    GetLogicalProcessorInformationEx(RelationAll, nullptr, &buf_len);
    if (buf_len > 0) {
        std::vector<uint8_t> buf(buf_len);
        if (GetLogicalProcessorInformationEx(RelationAll, reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buf.data()), &buf_len)) {
            size_t offset = 0;
            while (offset + sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX) <= buf_len) {
                const auto* item = reinterpret_cast<const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(buf.data() + offset);
                if (item->Size == 0) break;
                if (item->Relationship == RelationProcessorCore) ++cpu.physical_cores;
                else if (item->Relationship == RelationCache) {
                    const uint32_t kb = static_cast<uint32_t>(item->Cache.CacheSize / 1024u);
                    if (item->Cache.Level == 1) cpu.l1_cache_kb += kb;
                    else if (item->Cache.Level == 2) cpu.l2_cache_kb += kb;
                    else if (item->Cache.Level == 3) cpu.l3_cache_kb += kb;
                }
                offset += item->Size;
            }
        }
    }
    if (cpu.physical_cores == 0) cpu.physical_cores = cpu.logical_threads;
    QueryCpuClocks(cpu.max_clock_mhz, cpu.current_clock_mhz);
    return cpu;
}
std::vector<GpuStaticInfo> CollectGpuInfo() {
    std::vector<GpuStaticInfo> gpus;
    Microsoft::WRL::ComPtr<IDXGIFactory4> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(factory.GetAddressOf())))) return gpus;
    for (UINT i = 0;; ++i) {
        Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
        if (factory->EnumAdapters1(i, adapter.GetAddressOf()) == DXGI_ERROR_NOT_FOUND) break;
        DXGI_ADAPTER_DESC1 desc{};
        if (FAILED(adapter->GetDesc1(&desc)) || (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0) continue;
        GpuStaticInfo g{};
        g.name = WideToUtf8Z(desc.Description);
        g.vendor_id = desc.VendorId; g.device_id = desc.DeviceId; g.subsys_id = desc.SubSysId; g.revision = desc.Revision;
        g.dedicated_vram_bytes = desc.DedicatedVideoMemory; g.shared_vram_bytes = desc.SharedSystemMemory;
        LARGE_INTEGER umd_ver{};
        if (SUCCEEDED(adapter->CheckInterfaceSupport(__uuidof(IDXGIDevice), &umd_ver))) {
            char vbuf[64]{};
            std::snprintf(vbuf, sizeof(vbuf), "%u.%u.%u.%u",
                static_cast<unsigned>((umd_ver.QuadPart >> 48) & 0xFFFF),
                static_cast<unsigned>((umd_ver.QuadPart >> 32) & 0xFFFF),
                static_cast<unsigned>((umd_ver.QuadPart >> 16) & 0xFFFF),
                static_cast<unsigned>(umd_ver.QuadPart & 0xFFFF));
            g.driver_version = vbuf;
        } else { g.driver_version = "Unknown"; }
        gpus.push_back(std::move(g));
    }
    return gpus;
}
SmbiosData CollectSmbios() {
    const UINT size = GetSystemFirmwareTable('RSMB', 0, nullptr, 0);
    if (size <= 8 || size > 4 * 1024 * 1024) return {};
    std::vector<uint8_t> raw(size);
    if (GetSystemFirmwareTable('RSMB', 0, raw.data(), size) != size) return {};
    return ParseRawSmbiosTable(raw.data() + 8, size - 8);
}
const char* BusTypeName(STORAGE_BUS_TYPE bus) {
    switch (bus) {
        case BusTypeNvme: return "NVMe";
        case BusTypeSata: return "SATA";
        case BusTypeUsb:  return "USB";
        case BusTypeScsi: return "SCSI";
        case BusTypeSas:  return "SAS";
        case BusTypeRAID: return "RAID";
        case BusTypeSd:   return "SD";
        default:          return "Other";
    }
}
std::vector<StorageDriveInfo> CollectStorageDrives() {
    std::vector<StorageDriveInfo> drives;
    for (uint32_t idx = 0; idx < 16; ++idx) {
        wchar_t path[64]{};
        swprintf_s(path, L"\\\\.\\PhysicalDrive%u", idx);
        HANDLE h = CreateFileW(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) continue;
        StorageDriveInfo drv{}; drv.index = idx; drv.bus_type = "Unknown"; drv.media_type = "Unknown";
        STORAGE_PROPERTY_QUERY q{}; q.PropertyId = StorageDeviceProperty; q.QueryType = PropertyStandardQuery;
        std::vector<uint8_t> buf(4096); DWORD ret = 0;
        if (DeviceIoControl(h, IOCTL_STORAGE_QUERY_PROPERTY, &q, sizeof(q), buf.data(), static_cast<DWORD>(buf.size()), &ret, nullptr) &&
            ret >= sizeof(STORAGE_DEVICE_DESCRIPTOR)) {
            const auto* desc = reinterpret_cast<const STORAGE_DEVICE_DESCRIPTOR*>(buf.data());
            drv.bus_type = BusTypeName(desc->BusType);
            std::string vendor, product;
            if (desc->VendorIdOffset != 0 && desc->VendorIdOffset < ret) vendor = TrimSpaces(reinterpret_cast<const char*>(buf.data() + desc->VendorIdOffset));
            if (desc->ProductIdOffset != 0 && desc->ProductIdOffset < ret) product = TrimSpaces(reinterpret_cast<const char*>(buf.data() + desc->ProductIdOffset));
            drv.model = (!vendor.empty() && product.find(vendor) == std::string::npos) ? (vendor + " " + product) : product;
            if (drv.model.empty()) drv.model = "PhysicalDrive" + std::to_string(idx);
        }
        STORAGE_PROPERTY_QUERY seek_q{}; seek_q.PropertyId = StorageDeviceSeekPenaltyProperty; seek_q.QueryType = PropertyStandardQuery;
        DEVICE_SEEK_PENALTY_DESCRIPTOR seek_desc{};
        if (DeviceIoControl(h, IOCTL_STORAGE_QUERY_PROPERTY, &seek_q, sizeof(seek_q), &seek_desc, sizeof(seek_desc), &ret, nullptr)) {
            drv.media_type = seek_desc.IncursSeekPenalty ? "HDD" : "SSD";
        } else if (drv.bus_type == "NVMe") drv.media_type = "SSD";
        GET_LENGTH_INFORMATION len_info{};
        if (DeviceIoControl(h, IOCTL_DISK_GET_LENGTH_INFO, nullptr, 0, &len_info, sizeof(len_info), &ret, nullptr)) {
            drv.capacity_bytes = static_cast<uint64_t>(len_info.Length.QuadPart);
        }
        CloseHandle(h);
        drives.push_back(std::move(drv));
    }
    return drives;
}
}  // namespace

HardwareProfile CollectHardwareProfile() {
    HardwareProfile prof{};
    prof.cpu = CollectCpuInfo();
    prof.gpus = CollectGpuInfo();
    prof.smbios = CollectSmbios();
    prof.drives = CollectStorageDrives();
    return prof;
}
uint32_t QueryCurrentCpuClockMhz() { uint32_t m = 0, c = 0; QueryCpuClocks(m, c); return c; }
}  // namespace taskbai
