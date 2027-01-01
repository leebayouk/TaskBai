#pragma once

#include <d3d11.h>
#include <dxgi1_4.h>
#include <windows.h>
#include <wrl/client.h>

#include <cstdint>

namespace taskbai {

enum class PresentStatus {
    Ok,
    Occluded,
    DeviceLost,
    Error
};

class Dx11Context {
public:
    Dx11Context() = default;
    ~Dx11Context();

    Dx11Context(const Dx11Context&) = delete;
    Dx11Context& operator=(const Dx11Context&) = delete;

    bool Initialize(HWND hwnd, uint32_t width, uint32_t height);
    void Shutdown();

    bool Resize(uint32_t width, uint32_t height);
    void BeginFrame(const float clear_color[4]);
    PresentStatus Present(bool vsync);
    void Trim();

    ID3D11Device* Device() const noexcept { return device_.Get(); }
    ID3D11DeviceContext* Context() const noexcept { return context_.Get(); }
    bool IsFlipModel() const noexcept { return flip_model_; }

private:
    bool CreateRenderTarget();
    void CleanupRenderTarget();

    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
    Microsoft::WRL::ComPtr<IDXGISwapChain1> swap_chain_;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtv_;
    HANDLE latency_waitable_ = nullptr;
    UINT swap_chain_flags_ = 0;
    bool flip_model_ = false;
};

}  // namespace taskbai
