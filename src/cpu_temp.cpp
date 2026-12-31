#include "cpu_temp.hpp"

#include "metrics.hpp"

#include <windows.h>
#include <comdef.h>
#include <wbemidl.h>
#include <wrl/client.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <cwctype>
#include <string>

namespace taskbai {
namespace {

// Official Core Temp Shared Memory layout ("CoreTempMappingObject")
struct CoreTempSharedData {
    unsigned int uiLoad[256];
    unsigned int uiTjMax[128];
    unsigned int uiCoreCnt;
    unsigned int uiCPUCnt;
    float fTemp[256];
    float fVID;
    float fCPUSpeed;
    float fFSBSpeed;
    float fMultipier;
    char sCPUName[100];
    unsigned char ucFahrenheit;
    unsigned char ucDeltaToTjMax;
};

#pragma pack(push, 1)
struct HWiNFOSharedMemHeader {
    DWORD dwSignature;      // 'HWiS' (0x53695748)
    DWORD dwVersion;
    DWORD dwRevision;
    int64_t poll_time;
    DWORD dwOffsetOfSensorSection;
    DWORD dwSizeOfSensorElement;
    DWORD dwNumSensorElements;
    DWORD dwOffsetOfReadingSection;
    DWORD dwSizeOfReadingElement;
    DWORD dwNumReadingElements;
};

struct HWiNFOReadingElementPrefix {
    DWORD tReading;         // 1 = Temperature
    DWORD dwSensorIndex;
    DWORD dwReadingID;
    char szLabelOrig[128];
    char szLabelUser[128];
    char szUnit[16];
    double Value;
};
#pragma pack(pop)

bool ContainsIAscii(std::string_view haystack, std::string_view needle) {
    if (needle.empty() || needle.size() > haystack.size()) return false;
    for (size_t i = 0; i <= haystack.size() - needle.size(); ++i) {
        bool ok = true;
        for (size_t j = 0; j < needle.size(); ++j) {
            if (std::tolower(static_cast<unsigned char>(haystack[i + j])) !=
                std::tolower(static_cast<unsigned char>(needle[j]))) {
                ok = false;
                break;
            }
        }
        if (ok) return true;
    }
    return false;
}

bool ContainsIWide(std::wstring_view haystack, std::wstring_view needle) {
    if (needle.empty() || needle.size() > haystack.size()) return false;
    for (size_t i = 0; i <= haystack.size() - needle.size(); ++i) {
        bool ok = true;
        for (size_t j = 0; j < needle.size(); ++j) {
            if (std::towlower(haystack[i + j]) != std::towlower(needle[j])) {
                ok = false;
                break;
            }
        }
        if (ok) return true;
    }
    return false;
}

bool QueryCoreTempSharedMemory(CpuTempReading& out) {
    HANDLE mapping = OpenFileMappingW(FILE_MAP_READ, FALSE, L"CoreTempMappingObject");
    if (mapping == nullptr) return false;

    const auto* data = static_cast<const CoreTempSharedData*>(
        MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, sizeof(CoreTempSharedData))
    );
    if (data == nullptr) {
        CloseHandle(mapping);
        return false;
    }

    const unsigned int core_cnt = std::min<unsigned int>(data->uiCoreCnt, 64u);
    const bool is_f = (data->ucFahrenheit != 0);
    const bool is_delta = (data->ucDeltaToTjMax != 0);
    const int32_t tjmax = (data->uiTjMax[0] >= 50u && data->uiTjMax[0] <= 130u)
        ? static_cast<int32_t>(data->uiTjMax[0])
        : -1;

    int32_t max_c = -1;
    std::vector<int32_t> cores;
    cores.reserve(core_cnt);

    for (unsigned int i = 0; i < core_cnt; ++i) {
        float t = data->fTemp[i];
        if (!std::isfinite(t)) continue;
        if (is_delta && tjmax > 0) {
            t = static_cast<float>(tjmax) - t;
        } else if (is_f) {
            t = (t - 32.0f) * (5.0f / 9.0f);
        }
        if (t >= 5.0f && t <= 125.0f) {
            const int32_t c = static_cast<int32_t>(std::lround(t));
            cores.push_back(c);
            if (c > max_c) max_c = c;
        }
    }

    UnmapViewOfFile(data);
    CloseHandle(mapping);

    if (max_c < 0) return false;
    out.temp_c = max_c;
    out.tjmax_c = tjmax;
    out.core_temps_c = std::move(cores);
    out.source = "Core Temp";
    return true;
}

bool QueryHWiNFOSharedMemory(CpuTempReading& out) {
    HANDLE mapping = OpenFileMappingW(FILE_MAP_READ, FALSE, L"Global\\HWiNFO_SENS_SM2");
    if (mapping == nullptr) return false;

    const auto* hdr = static_cast<const HWiNFOSharedMemHeader*>(
        MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, sizeof(HWiNFOSharedMemHeader))
    );
    if (hdr == nullptr) {
        CloseHandle(mapping);
        return false;
    }

    const DWORD sig = hdr->dwSignature;
    const DWORD read_off = hdr->dwOffsetOfReadingSection;
    const DWORD read_sz = hdr->dwSizeOfReadingElement;
    const DWORD read_cnt = std::min<DWORD>(hdr->dwNumReadingElements, 4096u);
    UnmapViewOfFile(hdr);

    if (sig != 0x53695748u ||
        read_off < sizeof(HWiNFOSharedMemHeader) ||
        read_sz < sizeof(HWiNFOReadingElementPrefix) ||
        read_sz > 65536u ||
        read_cnt == 0) {
        CloseHandle(mapping);
        return false;
    }
    const uint64_t total_map_u64 = static_cast<uint64_t>(read_off) + static_cast<uint64_t>(read_sz) * static_cast<uint64_t>(read_cnt);
    const size_t total_map = static_cast<size_t>(total_map_u64);
    if (total_map_u64 > 16u * 1024u * 1024u) {
        CloseHandle(mapping);
        return false;
    }

    const auto* base = static_cast<const uint8_t*>(MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, total_map));
    if (base == nullptr) {
        CloseHandle(mapping);
        return false;
    }

    int32_t pkg_temp = -1;
    int32_t max_core = -1;
    std::vector<int32_t> cores;

    for (DWORD i = 0; i < read_cnt; ++i) {
        const auto* elem = reinterpret_cast<const HWiNFOReadingElementPrefix*>(base + read_off + static_cast<size_t>(i) * read_sz);
        if (elem->tReading != 1) continue;  // 1 == SENSOR_TYPE_TEMP
        if (!std::isfinite(elem->Value) || elem->Value < 10.0 || elem->Value > 125.0) continue;

        const size_t label_len = strnlen(elem->szLabelOrig, sizeof(elem->szLabelOrig));
        const std::string_view label(elem->szLabelOrig, label_len);
        const int32_t c = static_cast<int32_t>(std::lround(elem->Value));

        if (ContainsIAscii(label, "CPU Package") ||
            ContainsIAscii(label, "CPU (Tctl/Tdie)") ||
            ContainsIAscii(label, "CPU Die") ||
            ContainsIAscii(label, "Core Max") ||
            ContainsIAscii(label, "Core Temperatures")) {
            pkg_temp = c;
        } else if (ContainsIAscii(label, "Core #") && !ContainsIAscii(label, "Distance")) {
            if (cores.size() < 16) cores.push_back(c);
            if (c > max_core) max_core = c;
        }
    }

    UnmapViewOfFile(base);
    CloseHandle(mapping);

    const int32_t best = pkg_temp >= 0 ? pkg_temp : max_core;
    if (best < 0) return false;
    out.temp_c = best;
    out.core_temps_c = std::move(cores);
    out.source = "HWiNFO";
    return true;
}

Microsoft::WRL::ComPtr<IWbemServices> ConnectWmiNamespace(IWbemLocator* loc, const wchar_t* ns) {
    if (loc == nullptr || ns == nullptr) return {};
    Microsoft::WRL::ComPtr<IWbemServices> svc;
    BSTR bns = SysAllocString(ns);
    if (bns == nullptr) return {};
    const HRESULT hr = loc->ConnectServer(bns, nullptr, nullptr, nullptr, 0, nullptr, nullptr, svc.GetAddressOf());
    SysFreeString(bns);
    if (FAILED(hr) || !svc) return {};

    CoSetProxyBlanket(
        svc.Get(), RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr,
        RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE
    );
    return svc;
}

int32_t QueryHardwareMonitorWmi(IWbemServices* svc, std::vector<int32_t>& out_cores) {
    if (svc == nullptr) return -1;
    BSTR lang = SysAllocString(L"WQL");
    BSTR query = SysAllocString(L"SELECT Name, Value FROM Sensor WHERE SensorType='Temperature'");
    if (lang == nullptr || query == nullptr) {
        if (lang) SysFreeString(lang);
        if (query) SysFreeString(query);
        return -1;
    }

    Microsoft::WRL::ComPtr<IEnumWbemClassObject> enumerator;
    const HRESULT hr = svc->ExecQuery(
        lang, query, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, enumerator.GetAddressOf()
    );
    SysFreeString(lang);
    SysFreeString(query);
    if (FAILED(hr) || !enumerator) return -1;

    int32_t preferred_pkg = -1;
    int32_t max_core = -1;
    out_cores.clear();

    for (;;) {
        Microsoft::WRL::ComPtr<IWbemClassObject> obj;
        ULONG returned = 0;
        if (FAILED(enumerator->Next(250, 1, obj.GetAddressOf(), &returned)) || returned == 0 || !obj) break;

        VARIANT v_name{}, v_val{};
        VariantInit(&v_name);
        VariantInit(&v_val);

        if (SUCCEEDED(obj->Get(L"Name", 0, &v_name, nullptr, nullptr)) &&
            SUCCEEDED(obj->Get(L"Value", 0, &v_val, nullptr, nullptr)) &&
            v_name.vt == VT_BSTR && v_name.bstrVal != nullptr) {
            double temp = -1.0;
            if (v_val.vt == VT_R4) temp = static_cast<double>(v_val.fltVal);
            else if (v_val.vt == VT_R8) temp = v_val.dblVal;
            else if (v_val.vt == VT_I4) temp = static_cast<double>(v_val.lVal);

            if (std::isfinite(temp) && temp >= 10.0 && temp <= 125.0) {
                const std::wstring_view name(v_name.bstrVal);
                const int32_t c = static_cast<int32_t>(std::lround(temp));
                if (ContainsIWide(name, L"CPU Package") ||
                    ContainsIWide(name, L"Core (Tctl/Tdie)") ||
                    ContainsIWide(name, L"Tctl") ||
                    ContainsIWide(name, L"Tdie") ||
                    ContainsIWide(name, L"Core Average") ||
                    ContainsIWide(name, L"Core Max")) {
                    preferred_pkg = c;
                } else if (ContainsIWide(name, L"CPU Core") || ContainsIWide(name, L"Core #")) {
                    out_cores.push_back(c);
                    if (c > max_core) max_core = c;
                }
            }
        }
        VariantClear(&v_name);
        VariantClear(&v_val);
    }

    return preferred_pkg >= 0 ? preferred_pkg : max_core;
}

int32_t QueryAcpiWmi(IWbemServices* svc) {
    if (svc == nullptr) return -1;
    BSTR lang = SysAllocString(L"WQL");
    BSTR query = SysAllocString(L"SELECT CurrentTemperature FROM MSAcpi_ThermalZoneTemperature");
    if (lang == nullptr || query == nullptr) {
        if (lang) SysFreeString(lang);
        if (query) SysFreeString(query);
        return -1;
    }

    Microsoft::WRL::ComPtr<IEnumWbemClassObject> enumerator;
    const HRESULT hr = svc->ExecQuery(
        lang, query, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, enumerator.GetAddressOf()
    );
    SysFreeString(lang);
    SysFreeString(query);
    if (FAILED(hr) || !enumerator) return -1;

    int32_t best_c = -1;
    for (;;) {
        Microsoft::WRL::ComPtr<IWbemClassObject> obj;
        ULONG returned = 0;
        if (FAILED(enumerator->Next(250, 1, obj.GetAddressOf(), &returned)) || returned == 0 || !obj) break;

        VARIANT v_temp{};
        VariantInit(&v_temp);
        if (SUCCEEDED(obj->Get(L"CurrentTemperature", 0, &v_temp, nullptr, nullptr))) {
            uint32_t raw = 0;
            if (v_temp.vt == VT_I4 && v_temp.lVal > 0) raw = static_cast<uint32_t>(v_temp.lVal);
            else if (v_temp.vt == VT_UI4) raw = v_temp.ulVal;
            const int32_t c = DeciKelvinToCelsius(raw);
            if (c >= 10 && c <= 125 && c > best_c) best_c = c;
        }
        VariantClear(&v_temp);
    }
    return best_c;
}

}  // namespace

struct CpuTempMonitor::Impl {
    bool com_initialized = false;
    bool locator_ready = false;
    uint32_t sample_ticks = 0;
    bool acpi_unavailable = false;
    Microsoft::WRL::ComPtr<IWbemLocator> locator;
    Microsoft::WRL::ComPtr<IWbemServices> lhm_svc;
    Microsoft::WRL::ComPtr<IWbemServices> ohm_svc;
    Microsoft::WRL::ComPtr<IWbemServices> acpi_svc;

    void EnsureInit() {
        ++sample_ticks;
        if (!locator_ready) {
            locator_ready = true;
            if (SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) com_initialized = true;
            CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(locator.GetAddressOf()));
        }
        if (!locator) return;

        // Connect immediately on first call, and retry LHM/OHM every 15 ticks in case user launches them later
        if (sample_ticks == 1 || (!lhm_svc && !ohm_svc && (sample_ticks % 15 == 0))) {
            if (!lhm_svc) lhm_svc = ConnectWmiNamespace(locator.Get(), L"ROOT\\LibreHardwareMonitor");
            if (!lhm_svc && !ohm_svc) ohm_svc = ConnectWmiNamespace(locator.Get(), L"ROOT\\OpenHardwareMonitor");
        }
        if (sample_ticks == 1 && !acpi_svc) {
            acpi_svc = ConnectWmiNamespace(locator.Get(), L"ROOT\\WMI");
        }
    }

    ~Impl() {
        lhm_svc.Reset();
        ohm_svc.Reset();
        acpi_svc.Reset();
        locator.Reset();
        if (com_initialized) CoUninitialize();
    }
};

CpuTempMonitor::CpuTempMonitor() : impl_(new Impl()) {}
CpuTempMonitor::~CpuTempMonitor() {
    delete impl_;
    impl_ = nullptr;
}

CpuTempReading CpuTempMonitor::Sample(int32_t pdh_fallback_c) {
    CpuTempReading out{};

    // Tier 1: Core Temp Shared Memory
    if (QueryCoreTempSharedMemory(out)) return out;

    // Tier 2: HWiNFO Shared Memory
    if (QueryHWiNFOSharedMemory(out)) return out;

    if (impl_ == nullptr) return out;
    impl_->EnsureInit();

    // Tier 3: LibreHardwareMonitor WMI
    if (impl_->lhm_svc) {
        const int32_t c = QueryHardwareMonitorWmi(impl_->lhm_svc.Get(), out.core_temps_c);
        if (c >= 0) {
            out.temp_c = c;
            out.source = "LibreHardwareMonitor";
            return out;
        }
    }
    // Tier 4: OpenHardwareMonitor WMI
    if (impl_->ohm_svc) {
        const int32_t c = QueryHardwareMonitorWmi(impl_->ohm_svc.Get(), out.core_temps_c);
        if (c >= 0) {
            out.temp_c = c;
            out.source = "OpenHardwareMonitor";
            return out;
        }
    }
    // Tier 5: ACPI WMI (stop hammering WmiPrvSE if motherboard exposes no ACPI thermal zone)
    if (impl_->acpi_svc && !impl_->acpi_unavailable) {
        const int32_t c = QueryAcpiWmi(impl_->acpi_svc.Get());
        if (c >= 0) {
            out.temp_c = c;
            out.source = "ACPI WMI";
            return out;
        }
        impl_->acpi_unavailable = true;
    }
    // Tier 6: PDH Thermal Zone
    if (pdh_fallback_c >= 10 && pdh_fallback_c <= 125) {
        out.temp_c = pdh_fallback_c;
        out.source = "ACPI Thermal Zone";
    }
    return out;
}

}  // namespace taskbai
