#pragma once

#include <d3d11.h>
#include <windows.h>
#include <wrl/client.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace taskbai {

class IconCache {
public:
    IconCache() = default;
    ~IconCache();

    IconCache(const IconCache&) = delete;
    IconCache& operator=(const IconCache&) = delete;

    void Initialize(ID3D11Device* device, HINSTANCE instance, void* wake_event_handle = nullptr);
    void Shutdown();

    // Uploads finished background RGBA icon bitmaps to DX11 textures (microseconds, zero disk I/O).
    bool PumpUploads();

    ID3D11ShaderResourceView* AppLogoSrv() const noexcept { return app_logo_srv_.Get(); }
    ID3D11ShaderResourceView* DefaultProcessSrv() const noexcept { return default_proc_srv_.Get(); }
    ID3D11ShaderResourceView* GetProcessIcon(uint32_t pid, int64_t create_time);

private:
    struct PendingRequest {
        uint32_t pid = 0;
        int64_t create_time = 0;
    };

    struct ReadyIcon {
        uint32_t pid = 0;
        int64_t create_time = 0;
        std::wstring path_key;
        int size_px = 16;
        std::vector<uint8_t> rgba;
    };

    struct PidEntry {
        int64_t create_time = 0;
        std::wstring path_key;
        bool queued_or_done = false;
    };

    void WorkerLoop();
    static bool RenderHiconToRgba(HICON icon, int size_px, std::vector<uint8_t>& out_rgba);
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> CreateSrvFromRgba(const std::vector<uint8_t>& rgba, int size_px);

    ID3D11Device* device_ = nullptr;
    void* wake_event_ = nullptr;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> app_logo_srv_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> default_proc_srv_;

    std::unordered_map<uint32_t, PidEntry> pid_cache_;
    std::unordered_map<std::wstring, Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>> path_icons_;

    std::atomic<bool> running_{false};
    std::atomic<uint32_t> cache_gen_{0};
    std::mutex req_mutex_;
    std::condition_variable req_cv_;
    std::deque<PendingRequest> req_queue_;
    std::thread worker_;

    std::mutex ready_mutex_;
    std::deque<ReadyIcon> ready_queue_;
};

}  // namespace taskbai
