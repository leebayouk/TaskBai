#include "dx11_context.hpp"

namespace taskbai {

Dx11Context::~Dx11Context() {
    Shutdown();
}

bool Dx11Context::Initialize(HWND hwnd, uint32_t width, uint32_t height) {
    Shutdown();
    if (width == 0) width = 1;
    if (height == 0) height = 1;

    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    D3D_FEATURE_LEVEL chosen = D3D_FEATURE_LEVEL_11_0;

    HRESULT hr = D3D11CreateDevice(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_SINGLETHREADED,
        levels, 2, D3D11_SDK_VERSION,
        device_.GetAddressOf(), &chosen, context_.GetAddressOf()
    );
    if (hr == DXGI_ERROR_UNSUPPORTED) {
        hr = D3D11CreateDevice(
            nullptr, D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_SINGLETHREADED,
            levels, 2, D3D11_SDK_VERSION,
            device_.GetAddressOf(), &chosen, context_.GetAddressOf()
        );
    }
    if (FAILED(hr) || !device_) {
        Shutdown();
        return false;
    }

    Microsoft::WRL::ComPtr<IDXGIDevice> dxgi_device;
    Microsoft::WRL::ComPtr<IDXGIAdapter> dxgi_adapter;
    Microsoft::WRL::ComPtr<IDXGIFactory2> dxgi_factory;
    if (FAILED(device_.As(&dxgi_device)) ||
        FAILED(dxgi_device->GetAdapter(dxgi_adapter.GetAddressOf())) ||
        FAILED(dxgi_adapter->GetParent(IID_PPV_ARGS(dxgi_factory.GetAddressOf())))) {
        Shutdown();
        return false;
    }

    // Prefer modern DXGI Flip-Model (FLIP_DISCARD + Frame Latency Waitable Object)
    DXGI_SWAP_CHAIN_DESC1 scd{};
    scd.Width = width;
    scd.Height = height;
    scd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    scd.SampleDesc.Count = 1;
    scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scd.BufferCount = 2;
    scd.Scaling = DXGI_SCALING_STRETCH;
    scd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    scd.AlphaMode = DXGI_ALPHA_MODE_UNSPECIFIED;
    scd.Flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;

    hr = dxgi_factory->CreateSwapChainForHwnd(device_.Get(), hwnd, &scd, nullptr, nullptr, swap_chain_.GetAddressOf());
    if (SUCCEEDED(hr) && swap_chain_) {
        flip_model_ = true;
        swap_chain_flags_ = scd.Flags;
        Microsoft::WRL::ComPtr<IDXGISwapChain2> sc2;
        if (SUCCEEDED(swap_chain_.As(&sc2))) {
            sc2->SetMaximumFrameLatency(1);
            latency_waitable_ = sc2->GetFrameLatencyWaitableObject();
        }
    } else {
        // Fallback to legacy DISCARD on older drivers
        scd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
        scd.Flags = 0;
        hr = dxgi_factory->CreateSwapChainForHwnd(device_.Get(), hwnd, &scd, nullptr, nullptr, swap_chain_.GetAddressOf());
        if (FAILED(hr) || !swap_chain_) {
            Shutdown();
            return false;
        }
        flip_model_ = false;
        swap_chain_flags_ = 0;
    }

    dxgi_factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);

    if (!CreateRenderTarget()) {
        Shutdown();
        return false;
    }
    return true;
}

void Dx11Context::Shutdown() {
    CleanupRenderTarget();
    if (latency_waitable_ != nullptr) {
        CloseHandle(latency_waitable_);
        latency_waitable_ = nullptr;
    }
    swap_chain_.Reset();
    context_.Reset();
    device_.Reset();
    flip_model_ = false;
    swap_chain_flags_ = 0;
}

bool Dx11Context::CreateRenderTarget() {
    Microsoft::WRL::ComPtr<ID3D11Texture2D> bb;
    if (FAILED(swap_chain_->GetBuffer(0, IID_PPV_ARGS(bb.GetAddressOf()))) || !bb) return false;
    return SUCCEEDED(device_->CreateRenderTargetView(bb.Get(), nullptr, rtv_.GetAddressOf()));
}

void Dx11Context::CleanupRenderTarget() {
    if (context_) context_->OMSetRenderTargets(0, nullptr, nullptr);
    rtv_.Reset();
}

bool Dx11Context::Resize(uint32_t width, uint32_t height) {
    if (!swap_chain_ || width == 0 || height == 0) return false;
    CleanupRenderTarget();
    const HRESULT hr = swap_chain_->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, swap_chain_flags_);
    return SUCCEEDED(hr) && CreateRenderTarget();
}

void Dx11Context::BeginFrame(const float clear_color[4]) {
    if (!context_ || !rtv_) return;
    if (latency_waitable_ != nullptr) {
        WaitForSingleObjectEx(latency_waitable_, 50, FALSE);
    }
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

void Dx11Context::Trim() {
    if (!device_) return;
    Microsoft::WRL::ComPtr<IDXGIDevice3> dxgi_dev3;
    if (SUCCEEDED(device_.As(&dxgi_dev3)) && dxgi_dev3) {
        dxgi_dev3->Trim();
    }
}

}  // namespace taskbai
