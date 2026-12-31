#include "dx11_context.hpp"
namespace taskbai {
Dx11Context::~Dx11Context() { Shutdown(); }
bool Dx11Context::Initialize(HWND hwnd, uint32_t width, uint32_t height) {
    Shutdown();
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2; sd.BufferDesc.Width = width; sd.BufferDesc.Height = height;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; sd.BufferDesc.RefreshRate.Numerator = 60; sd.BufferDesc.RefreshRate.Denominator = 1;
    sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH; sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hwnd; sd.SampleDesc.Count = 1; sd.Windowed = TRUE; sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    D3D_FEATURE_LEVEL chosen = D3D_FEATURE_LEVEL_11_0;
    HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels, 2, D3D11_SDK_VERSION, &sd, swap_chain_.GetAddressOf(), device_.GetAddressOf(), &chosen, context_.GetAddressOf());
    if (hr == DXGI_ERROR_UNSUPPORTED) {
        hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, levels, 2, D3D11_SDK_VERSION, &sd, swap_chain_.GetAddressOf(), device_.GetAddressOf(), &chosen, context_.GetAddressOf());
    }
    if (FAILED(hr) || !CreateRenderTarget()) { Shutdown(); return false; }
    return true;
}
void Dx11Context::Shutdown() { CleanupRenderTarget(); swap_chain_.Reset(); context_.Reset(); device_.Reset(); }
bool Dx11Context::CreateRenderTarget() {
    Microsoft::WRL::ComPtr<ID3D11Texture2D> bb;
    if (FAILED(swap_chain_->GetBuffer(0, IID_PPV_ARGS(bb.GetAddressOf()))) || !bb) return false;
    return SUCCEEDED(device_->CreateRenderTargetView(bb.Get(), nullptr, rtv_.GetAddressOf()));
}
void Dx11Context::CleanupRenderTarget() { if (context_) context_->OMSetRenderTargets(0, nullptr, nullptr); rtv_.Reset(); }
bool Dx11Context::Resize(uint32_t width, uint32_t height) {
    if (!swap_chain_ || width == 0 || height == 0) return false;
    CleanupRenderTarget();
    return SUCCEEDED(swap_chain_->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, 0)) && CreateRenderTarget();
}
void Dx11Context::BeginFrame(const float clear_color[4]) {
    if (!context_ || !rtv_) return;
    ID3D11RenderTargetView* views[] = {rtv_.Get()};
    context_->OMSetRenderTargets(1, views, nullptr);
    context_->ClearRenderTargetView(rtv_.Get(), clear_color);
}
PresentStatus Dx11Context::Present(bool vsync) {
    if (!swap_chain_) return PresentStatus::Error;
    const HRESULT hr = swap_chain_->Present(vsync ? 1 : 0, 0);
    if (hr == DXGI_STATUS_OCCLUDED) return PresentStatus::Occluded;
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) return PresentStatus::DeviceLost;
    return SUCCEEDED(hr) ? PresentStatus::Ok : PresentStatus::Error;
}
}  // namespace taskbai
