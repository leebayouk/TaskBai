#include "icon_cache.hpp"

#include "resource.h"

#include <shellapi.h>

#include <algorithm>
#include <vector>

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

void IconCache::Initialize(ID3D11Device* device, HINSTANCE instance) {
    Shutdown();
    device_ = device;
    if (device_ == nullptr) return;

    // 1. Load embedded TaskBai logo icon for title bar
    HICON logo = static_cast<HICON>(LoadImageW(
        instance, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON, 24, 24, LR_DEFAULTCOLOR
    ));
    if (logo != nullptr) {
        app_logo_srv_ = CreateSrvFromHicon(logo, 24);
        DestroyIcon(logo);
    }

    // 2. Load standard generic executable small icon as fallback
    SHFILEINFOW sfi{};
    if (SHGetFileInfoW(L".exe", FILE_ATTRIBUTE_NORMAL, &sfi, sizeof(sfi),
                       SHGFI_ICON | SHGFI_SMALLICON | SHGFI_USEFILEATTRIBUTES) != 0 &&
        sfi.hIcon != nullptr) {
        default_proc_srv_ = CreateSrvFromHicon(sfi.hIcon, 16);
        DestroyIcon(sfi.hIcon);
    }
}

void IconCache::Shutdown() {
    pid_cache_.clear();
    path_icons_.clear();
    app_logo_srv_.Reset();
    default_proc_srv_.Reset();
    device_ = nullptr;
}

void IconCache::BeginFrame() {
    frame_extractions_ = 0;
}

Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> IconCache::CreateSrvFromHicon(HICON icon, int size_px) {
    if (device_ == nullptr || icon == nullptr || size_px <= 0) return {};

    HDC screen_dc = GetDC(nullptr);
    HDC mem_dc = CreateCompatibleDC(screen_dc);
    if (mem_dc == nullptr) {
        if (screen_dc != nullptr) ReleaseDC(nullptr, screen_dc);
        return {};
    }

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = size_px;
    bmi.bmiHeader.biHeight = -size_px;  // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(mem_dc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (dib == nullptr || bits == nullptr) {
        DeleteDC(mem_dc);
        if (screen_dc != nullptr) ReleaseDC(nullptr, screen_dc);
        return {};
    }

    HGDIOBJ old_bmp = SelectObject(mem_dc, dib);
    const size_t pixel_count = static_cast<size_t>(size_px) * static_cast<size_t>(size_px);
    std::memset(bits, 0, pixel_count * 4);
    DrawIconEx(mem_dc, 0, 0, icon, size_px, size_px, 0, nullptr, DI_NORMAL);

    // Convert BGRA (DIB) -> RGBA (DXGI_FORMAT_R8G8B8A8_UNORM)
    std::vector<uint8_t> rgba(pixel_count * 4);
    const auto* src = static_cast<const uint8_t*>(bits);
    bool any_alpha = false;
    for (size_t i = 0; i < pixel_count; ++i) {
        const uint8_t b = src[i * 4 + 0];
        const uint8_t g = src[i * 4 + 1];
        const uint8_t r = src[i * 4 + 2];
        const uint8_t a = src[i * 4 + 3];
        if (a != 0) any_alpha = true;
        rgba[i * 4 + 0] = r;
        rgba[i * 4 + 1] = g;
        rgba[i * 4 + 2] = b;
        rgba[i * 4 + 3] = a;
    }

    // Legacy icons without an alpha channel leave alpha=0; restore opaque alpha on non-black pixels
    if (!any_alpha) {
        for (size_t i = 0; i < pixel_count; ++i) {
            if (rgba[i * 4 + 0] != 0 || rgba[i * 4 + 1] != 0 || rgba[i * 4 + 2] != 0) {
                rgba[i * 4 + 3] = 255;
            }
        }
    }

    SelectObject(mem_dc, old_bmp);
    DeleteObject(dib);
    DeleteDC(mem_dc);
    if (screen_dc != nullptr) ReleaseDC(nullptr, screen_dc);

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
    if (FAILED(device_->CreateTexture2D(&td, &init, tex.GetAddressOf()))) {
        return {};
    }

    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
    if (FAILED(device_->CreateShaderResourceView(tex.Get(), nullptr, srv.GetAddressOf()))) {
        return {};
    }
    return srv;
}

ID3D11ShaderResourceView* IconCache::GetProcessIcon(uint32_t pid, int64_t create_time) {
    if (pid == 0 || pid == 4) {
        return default_proc_srv_.Get();
    }

    auto it = pid_cache_.find(pid);
    if (it != pid_cache_.end() && it->second.create_time == create_time && it->second.resolved) {
        if (it->second.path_key.empty()) {
            return default_proc_srv_.Get();
        }
        auto pit = path_icons_.find(it->second.path_key);
        if (pit != path_icons_.end() && pit->second) {
            return pit->second.Get();
        }
        return default_proc_srv_.Get();
    }

    // Limit icon extractions per frame so scrolling stays locked at 60fps
    if (frame_extractions_ >= 4) {
        return default_proc_srv_.Get();
    }
    ++frame_extractions_;

    if (pid_cache_.size() > 1024) {
        pid_cache_.clear();
    }

    PidEntry entry{};
    entry.create_time = create_time;
    entry.resolved = true;

    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (proc != nullptr) {
        std::wstring path_buf(1024, L'\0');
        DWORD len = static_cast<DWORD>(path_buf.size());
        if (QueryFullProcessImageNameW(proc, 0, path_buf.data(), &len) && len > 0) {
            path_buf.resize(len);
            entry.path_key = ToLowerWide(path_buf);

            if (path_icons_.find(entry.path_key) == path_icons_.end()) {
                if (path_icons_.size() > 256) {
                    path_icons_.clear();
                }
                SHFILEINFOW sfi{};
                Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
                if (SHGetFileInfoW(path_buf.c_str(), 0, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_SMALLICON) != 0 &&
                    sfi.hIcon != nullptr) {
                    srv = CreateSrvFromHicon(sfi.hIcon, 16);
                    DestroyIcon(sfi.hIcon);
                }
                path_icons_.emplace(entry.path_key, std::move(srv));
            }
        }
        CloseHandle(proc);
    }

    const std::wstring key = entry.path_key;
    pid_cache_[pid] = std::move(entry);

    if (!key.empty()) {
        auto pit = path_icons_.find(key);
        if (pit != path_icons_.end() && pit->second) {
            return pit->second.Get();
        }
    }
    return default_proc_srv_.Get();
}

}  // namespace taskbai
