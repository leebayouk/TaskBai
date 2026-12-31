#include "cpu_temp.hpp"

#include "metrics.hpp"

#include <windows.h>
#include <comdef.h>
#include <wbemidl.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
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
    bool initialized = false;
    Microsoft::WRL::ComPtr<IWbemLocator> locator;
    Microsoft::WRL::ComPtr<IWbemServices> lhm_svc;
    Microsoft::WRL::ComPtr<IWbemServices> ohm_svc;
    Microsoft::WRL::ComPtr<IWbemServices> acpi_svc;

    void EnsureInit() {
        if (initialized) return;
        initialized = true;
        if (SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) com_initialized = true;
        if (FAILED(CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(locator.GetAddressOf()))) || !locator) return;
        lhm_svc = ConnectWmiNamespace(locator.Get(), L"ROOT\\LibreHardwareMonitor");
        if (!lhm_svc) ohm_svc = ConnectWmiNamespace(locator.Get(), L"ROOT\\OpenHardwareMonitor");
        acpi_svc = ConnectWmiNamespace(locator.Get(), L"ROOT\\WMI");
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

    // Tier 1: Core Temp native Shared Memory (exact Core Temp per-core + TjMax, zero driver in TaskBai)
    if (QueryCoreTempSharedMemory(out)) {
        return out;
    }

    if (impl_ == nullptr) return out;
    impl_->EnsureInit();

    // Tier 2: LibreHardwareMonitor WMI
    if (impl_->lhm_svc) {
        const int32_t c = QueryHardwareMonitorWmi(impl_->lhm_svc.Get(), out.core_temps_c);
        if (c >= 0) {
            out.temp_c = c;
            out.source = "LibreHardwareMonitor";
            return out;
        }
    }
    // Tier 3: OpenHardwareMonitor WMI
    if (impl_->ohm_svc) {
        const int32_t c = QueryHardwareMonitorWmi(impl_->ohm_svc.Get(), out.core_temps_c);
        if (c >= 0) {
            out.temp_c = c;
            out.source = "OpenHardwareMonitor";
            return out;
        }
    }
    // Tier 4: ACPI WMI
    if (impl_->acpi_svc) {
        const int32_t c = QueryAcpiWmi(impl_->acpi_svc.Get());
        if (c >= 0) {
            out.temp_c = c;
            out.source = "ACPI WMI";
            return out;
        }
    }
    // Tier 5: PDH Thermal Zone
    if (pdh_fallback_c >= 10 && pdh_fallback_c <= 125) {
        out.temp_c = pdh_fallback_c;
        out.source = "ACPI Thermal Zone";
    }
    return out;
}

}  // namespace taskbai
