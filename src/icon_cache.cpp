#include "icon_cache.hpp"

#include "resource.h"

#include <objbase.h>
#include <shellapi.h>

#include <cstring>
#include <unordered_set>

namespace taskbai {
namespace {

std::wstring ToLowerWide(std::wstring_view in) {
    std::wstring out;
    out.reserve(in.size());
    for (wchar_t ch : in) {
        out.push_back((ch >= L'A' && ch <= L'Z') ? static_cast<wchar_t>(ch - L'A' + L'a') : ch);
    }
    return out;
}

}  // namespace

IconCache::~IconCache() {
    Shutdown();
}

void IconCache::Initialize(ID3D11Device* device, ID3D11DeviceContext* context, HINSTANCE instance, void* wake_event_handle) {
    Shutdown();
    device_ = device;
    context_ = context;
    wake_event_ = wake_event_handle;
    if (device_ == nullptr || context_ == nullptr) return;

    // 1. Embedded TaskBai logo (24x24 standalone SRV)
    HICON logo = static_cast<HICON>(LoadImageW(
        instance, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON, 24, 24, LR_DEFAULTCOLOR
    ));
    if (logo != nullptr) {
        std::vector<uint8_t> rgba;
        if (RenderHiconToRgba(logo, 24, rgba)) {
            app_logo_srv_ = CreateStandaloneSrv(rgba, 24);
        }
        DestroyIcon(logo);
    }

    // 2. Single 256x256 RGBA texture atlas for all process icons (1 GPU draw call, ~256 KB VRAM)
    D3D11_TEXTURE2D_DESC td{};
    td.Width = static_cast<UINT>(kAtlasSize);
    td.Height = static_cast<UINT>(kAtlasSize);
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    std::vector<uint8_t> zero_init(static_cast<size_t>(kAtlasSize) * static_cast<size_t>(kAtlasSize) * 4u, 0u);
    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem = zero_init.data();
    init.SysMemPitch = static_cast<UINT>(kAtlasSize * 4);

    if (SUCCEEDED(device_->CreateTexture2D(&td, &init, atlas_tex_.GetAddressOf())) && atlas_tex_) {
        device_->CreateShaderResourceView(atlas_tex_.Get(), nullptr, atlas_srv_.GetAddressOf());
    }

    // 3. Populate slot 0 with the default generic .exe icon
    SHFILEINFOW sfi{};
    if (SHGetFileInfoW(L".exe", FILE_ATTRIBUTE_NORMAL, &sfi, sizeof(sfi),
                       SHGFI_ICON | SHGFI_SMALLICON | SHGFI_USEFILEATTRIBUTES) != 0 &&
        sfi.hIcon != nullptr) {
        std::vector<uint8_t> rgba;
        if (RenderHiconToRgba(sfi.hIcon, kTilePx, rgba)) {
            UploadTileToAtlas(0, rgba);
            slots_[0].occupied = true;
            slots_[0].last_used = UINT64_MAX;
        }
        DestroyIcon(sfi.hIcon);
    }

    running_.store(true);
    worker_ = std::thread(&IconCache::WorkerLoop, this);
}

void IconCache::Shutdown() {
    if (running_.exchange(false)) {
        req_cv_.notify_all();
        if (worker_.joinable()) {
            worker_.join();
        }
    }
    {
        std::lock_guard<std::mutex> lock(req_mutex_);
        req_queue_.clear();
    }
    {
        std::lock_guard<std::mutex> lock(ready_mutex_);
        ready_queue_.clear();
    }
    pid_cache_.clear();
    path_to_slot_.clear();
    for (int i = 0; i < kMaxSlots; ++i) {
        slots_[i] = SlotInfo{};
    }
    use_tick_ = 1;
    atlas_srv_.Reset();
    atlas_tex_.Reset();
    app_logo_srv_.Reset();
    context_ = nullptr;
    device_ = nullptr;
    wake_event_ = nullptr;
}

bool IconCache::RenderHiconToRgba(HICON icon, int size_px, std::vector<uint8_t>& out_rgba) {
    if (icon == nullptr || size_px <= 0) return false;

    HDC screen_dc = GetDC(nullptr);
    HDC mem_dc = CreateCompatibleDC(screen_dc);
    if (mem_dc == nullptr) {
        if (screen_dc != nullptr) ReleaseDC(nullptr, screen_dc);
        return false;
    }

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = size_px;
    bmi.bmiHeader.biHeight = -size_px;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(mem_dc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (dib == nullptr || bits == nullptr) {
        DeleteDC(mem_dc);
        if (screen_dc != nullptr) ReleaseDC(nullptr, screen_dc);
        return false;
    }

    HGDIOBJ old_bmp = SelectObject(mem_dc, dib);
    const size_t pixel_count = static_cast<size_t>(size_px) * static_cast<size_t>(size_px);
    std::memset(bits, 0, pixel_count * 4);
    DrawIconEx(mem_dc, 0, 0, icon, size_px, size_px, 0, nullptr, DI_NORMAL);

    out_rgba.resize(pixel_count * 4);
    const auto* src = static_cast<const uint8_t*>(bits);
    bool any_alpha = false;
    for (size_t i = 0; i < pixel_count; ++i) {
        const uint8_t b = src[i * 4 + 0];
        const uint8_t g = src[i * 4 + 1];
        const uint8_t r = src[i * 4 + 2];
        const uint8_t a = src[i * 4 + 3];
        if (a != 0) any_alpha = true;
        out_rgba[i * 4 + 0] = r;
        out_rgba[i * 4 + 1] = g;
        out_rgba[i * 4 + 2] = b;
        out_rgba[i * 4 + 3] = a;
    }
    if (!any_alpha) {
        for (size_t i = 0; i < pixel_count; ++i) {
            if (out_rgba[i * 4 + 0] != 0 || out_rgba[i * 4 + 1] != 0 || out_rgba[i * 4 + 2] != 0) {
                out_rgba[i * 4 + 3] = 255;
            }
        }
    }

    SelectObject(mem_dc, old_bmp);
    DeleteObject(dib);
    DeleteDC(mem_dc);
    if (screen_dc != nullptr) ReleaseDC(nullptr, screen_dc);
    return true;
}

Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> IconCache::CreateStandaloneSrv(const std::vector<uint8_t>& rgba, int size_px) {
    if (device_ == nullptr || rgba.size() != static_cast<size_t>(size_px) * static_cast<size_t>(size_px) * 4u) {
        return {};
    }

    D3D11_TEXTURE2D_DESC td{};
    td.Width = static_cast<UINT>(size_px);
    td.Height = static_cast<UINT>(size_px);
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem = rgba.data();
    init.SysMemPitch = static_cast<UINT>(size_px * 4);

    Microsoft::WRL::ComPtr<ID3D11Texture2D> tex;
    if (FAILED(device_->CreateTexture2D(&td, &init, tex.GetAddressOf()))) return {};
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
    if (FAILED(device_->CreateShaderResourceView(tex.Get(), nullptr, srv.GetAddressOf()))) return {};
    return srv;
}

void IconCache::UploadTileToAtlas(int slot, const std::vector<uint8_t>& rgba) {
    if (!atlas_tex_ || context_ == nullptr || slot < 0 || slot >= kMaxSlots) return;
    if (rgba.size() != static_cast<size_t>(kTilePx) * static_cast<size_t>(kTilePx) * 4u) return;

    const UINT col = static_cast<UINT>(slot % kAtlasCols);
    const UINT row = static_cast<UINT>(slot / kAtlasCols);
    D3D11_BOX box{};
    box.left = col * kTilePx;
    box.top = row * kTilePx;
    box.front = 0;
    box.right = box.left + kTilePx;
    box.bottom = box.top + kTilePx;
    box.back = 1;

    context_->UpdateSubresource(atlas_tex_.Get(), 0, &box, rgba.data(), static_cast<UINT>(kTilePx * 4), 0);
}

int IconCache::AllocateOrEvictSlot(const std::wstring& path_key) {
    if (auto it = path_to_slot_.find(path_key); it != path_to_slot_.end()) {
        slots_[it->second].last_used = ++use_tick_;
        return it->second;
    }

    int victim = 1;
    uint64_t oldest = UINT64_MAX;
    for (int i = 1; i < kMaxSlots; ++i) {
        if (!slots_[i].occupied) {
            victim = i;
            break;
        }
        if (slots_[i].last_used < oldest) {
            oldest = slots_[i].last_used;
            victim = i;
        }
    }

    if (slots_[victim].occupied && !slots_[victim].path_key.empty()) {
        path_to_slot_.erase(slots_[victim].path_key);
        cache_gen_.fetch_add(1, std::memory_order_relaxed);
    }

    slots_[victim].occupied = true;
    slots_[victim].path_key = path_key;
    slots_[victim].last_used = ++use_tick_;
    path_to_slot_[path_key] = victim;
    return victim;
}

IconRef IconCache::MakeSlotRef(int slot) const noexcept {
    if (!atlas_srv_ || slot < 0 || slot >= kMaxSlots) return {};
    constexpr float kStep = 1.0f / static_cast<float>(kAtlasCols);
    const int col = slot % kAtlasCols;
    const int row = slot / kAtlasCols;
    return IconRef{
        atlas_srv_.Get(),
        static_cast<float>(col) * kStep,
        static_cast<float>(row) * kStep,
        static_cast<float>(col + 1) * kStep,
        static_cast<float>(row + 1) * kStep
    };
}

void IconCache::WorkerLoop() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    const HRESULT com_hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    std::unordered_set<std::wstring> extracted_paths;
    uint32_t local_gen = cache_gen_.load(std::memory_order_relaxed);

    while (running_.load()) {
        PendingRequest req{};
        {
            std::unique_lock<std::mutex> lock(req_mutex_);
            req_cv_.wait(lock, [this]() { return !running_.load() || !req_queue_.empty(); });
            if (!running_.load()) break;
            req = req_queue_.front();
            req_queue_.pop_front();
        }

        const uint32_t cur_gen = cache_gen_.load(std::memory_order_relaxed);
        if (cur_gen != local_gen) {
            extracted_paths.clear();
            local_gen = cur_gen;
        }

        ReadyIcon ready{};
        ready.pid = req.pid;
        ready.create_time = req.create_time;

        HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, req.pid);
        if (proc != nullptr) {
            wchar_t path_buf[1024]{};
            DWORD len = static_cast<DWORD>(std::size(path_buf));
            if (QueryFullProcessImageNameW(proc, 0, path_buf, &len) && len > 0) {
                const std::wstring_view path_sv(path_buf, len);
                ready.path_key = ToLowerWide(path_sv);

                if (extracted_paths.find(ready.path_key) == extracted_paths.end()) {
                    if (extracted_paths.size() >= static_cast<size_t>(kMaxSlots - 1)) {
                        extracted_paths.clear();
                    }
                    extracted_paths.insert(ready.path_key);

                    SHFILEINFOW sfi{};
                    if (SHGetFileInfoW(path_buf, 0, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_SMALLICON) != 0 &&
                        sfi.hIcon != nullptr) {
                        RenderHiconToRgba(sfi.hIcon, kTilePx, ready.rgba);
                        DestroyIcon(sfi.hIcon);
                    }
                }
            }
            CloseHandle(proc);
        }

        {
            std::lock_guard<std::mutex> lock(ready_mutex_);
            ready_queue_.push_back(std::move(ready));
        }
        if (wake_event_ != nullptr) {
            SetEvent(static_cast<HANDLE>(wake_event_));
        }
    }

    if (SUCCEEDED(com_hr)) CoUninitialize();
}

bool IconCache::PumpUploads() {
    int budget = 16;
    bool uploaded_any = false;
    while (budget-- > 0) {
        ReadyIcon item{};
        {
            std::lock_guard<std::mutex> lock(ready_mutex_);
            if (ready_queue_.empty()) break;
            item = std::move(ready_queue_.front());
            ready_queue_.pop_front();
        }

        if (auto it = pid_cache_.find(item.pid); it != pid_cache_.end() && it->second.create_time == item.create_time) {
            it->second.path_key = item.path_key;
        }

        if (!item.path_key.empty() && !item.rgba.empty()) {
            const int slot = AllocateOrEvictSlot(item.path_key);
            UploadTileToAtlas(slot, item.rgba);
            uploaded_any = true;
        }
    }
    std::lock_guard<std::mutex> lock(ready_mutex_);
    return uploaded_any || !ready_queue_.empty();
}

IconRef IconCache::GetProcessIcon(uint32_t pid, int64_t create_time) {
    if (pid == 0 || pid == 4) return MakeSlotRef(0);

    auto it = pid_cache_.find(pid);
    if (it != pid_cache_.end() && it->second.create_time == create_time) {
        if (!it->second.path_key.empty()) {
            auto pit = path_to_slot_.find(it->second.path_key);
            if (pit != path_to_slot_.end()) {
                slots_[pit->second].last_used = ++use_tick_;
                return MakeSlotRef(pit->second);
            }
        }
        return MakeSlotRef(0);
    }

    if (pid_cache_.size() > 512) pid_cache_.clear();
    pid_cache_[pid] = PidEntry{create_time, {}};

    {
        std::lock_guard<std::mutex> lock(req_mutex_);
        if (req_queue_.size() < 256) {
            req_queue_.push_back(PendingRequest{pid, create_time});
        }
    }
    req_cv_.notify_one();
    return MakeSlotRef(0);
}

}  // namespace taskbai
