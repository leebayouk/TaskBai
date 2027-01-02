#pragma once

#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace taskbai {

struct IconRef {
    ID3D11ShaderResourceView* srv = nullptr;
    float u0 = 0.0f;
    float v0 = 0.0f;
    float u1 = 1.0f;
    float v1 = 1.0f;
};

class IconCache {
public:
    IconCache() = default;
    ~IconCache();

    IconCache(const IconCache&) = delete;
    IconCache& operator=(const IconCache&) = delete;

    void Initialize(ID3D11Device* device, ID3D11DeviceContext* context, HINSTANCE instance, void* wake_event_handle);
    void Shutdown();

    // Uploads up to a small budget of decoded icons into the single GPU atlas; returns true if more remain.
    bool PumpUploads();

    ID3D11ShaderResourceView* AppLogoSrv() const noexcept { return app_logo_srv_.Get(); }
    IconRef GetProcessIcon(uint32_t pid, int64_t create_time);

private:
    static constexpr int kTilePx = 16;
    static constexpr int kAtlasCols = 16;
    static constexpr int kAtlasSize = kTilePx * kAtlasCols;  // 256x256
    static constexpr int kMaxSlots = kAtlasCols * kAtlasCols;  // 256 slots (slot 0 = default .exe)

    struct PendingRequest {
        uint32_t pid = 0;
        int64_t create_time = 0;
    };

    struct ReadyIcon {
        uint32_t pid = 0;
        int64_t create_time = 0;
        std::wstring path_key;
        std::vector<uint8_t> rgba;
    };

    struct PidEntry {
        int64_t create_time = 0;
        std::wstring path_key;
    };

    struct SlotInfo {
        bool occupied = false;
        std::wstring path_key;
        uint64_t last_used = 0;
    };

    void WorkerLoop();
    static bool RenderHiconToRgba(HICON icon, int size_px, std::vector<uint8_t>& out_rgba);
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> CreateStandaloneSrv(const std::vector<uint8_t>& rgba, int size_px);
    void UploadTileToAtlas(int slot, const std::vector<uint8_t>& rgba);
    int AllocateOrEvictSlot(const std::wstring& path_key);
    IconRef MakeSlotRef(int slot) const noexcept;

    ID3D11Device* device_ = nullptr;
    ID3D11DeviceContext* context_ = nullptr;
    void* wake_event_ = nullptr;

    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> app_logo_srv_;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> atlas_tex_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> atlas_srv_;

    SlotInfo slots_[kMaxSlots]{};
    uint64_t use_tick_ = 1;
    std::unordered_map<std::wstring, int> path_to_slot_;
    std::unordered_map<uint32_t, PidEntry> pid_cache_;

    std::atomic<bool> running_{false};
    std::atomic<uint32_t> cache_gen_{0};
    std::thread worker_;

    std::mutex req_mutex_;
    std::condition_variable req_cv_;
    std::deque<PendingRequest> req_queue_;

    std::mutex ready_mutex_;
    std::deque<ReadyIcon> ready_queue_;
};

}  // namespace taskbai
