#pragma once

#include <d3d11.h>
#include <windows.h>
#include <wrl/client.h>

#include <cstdint>
#include <string>
#include <unordered_map>

namespace taskbai {

class IconCache {
public:
    IconCache() = default;
    ~IconCache();

    IconCache(const IconCache&) = delete;
    IconCache& operator=(const IconCache&) = delete;

    void Initialize(ID3D11Device* device, HINSTANCE instance);
    void Shutdown();
    void BeginFrame();

    ID3D11ShaderResourceView* AppLogoSrv() const noexcept { return app_logo_srv_.Get(); }
    ID3D11ShaderResourceView* DefaultProcessSrv() const noexcept { return default_proc_srv_.Get(); }
    ID3D11ShaderResourceView* GetProcessIcon(uint32_t pid, int64_t create_time);

private:
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> CreateSrvFromHicon(HICON icon, int size_px);

    ID3D11Device* device_ = nullptr;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> app_logo_srv_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> default_proc_srv_;

    struct PidEntry {
        int64_t create_time = 0;
        std::wstring path_key;
        bool resolved = false;
    };

    std::unordered_map<uint32_t, PidEntry> pid_cache_;
    std::unordered_map<std::wstring, Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>> path_icons_;
    int frame_extractions_ = 0;
};

}  // namespace taskbai
