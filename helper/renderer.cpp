// ============================================================================
// renderer.cpp — DirectX 11 renderer implementation
// ============================================================================
// Opens the D3D11 textures OBS renders into (shared across processes),
// copies the newest one to a local texture and draws it with a
// screen-filling triangle. Pixel data never touches the CPU.
// ============================================================================

#include "renderer.h"
#include "log.h"
#include <d3dcompiler.h>
#include <cstring>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d3dcompiler.lib")

namespace helper {

// Minimal vertex + pixel shaders for a fullscreen triangle
// The vertex shader generates a fullscreen triangle from vertex ID alone (no vertex buffer).
static const char* g_shader_source = R"(
Texture2D    texFrame : register(t0);
SamplerState samLinear : register(s0);

struct VSOut {
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

// Fullscreen triangle from 3 vertices — no vertex buffer needed
VSOut VSMain(uint id : SV_VertexID) {
    VSOut o;
    // Generate triangle covering [-1,1] screen space
    o.uv  = float2((id << 1) & 2, id & 2);
    o.pos = float4(o.uv * float2(2, -2) + float2(-1, 1), 0, 1);
    return o;
}

float4 PSMain(VSOut input) : SV_TARGET {
    return texFrame.Sample(samLinear, input.uv);
}
)";

Renderer::Renderer()
{
}

Renderer::~Renderer()
{
    shutdown();
}

// ---------------------------------------------------------------------------
// Pick the adapter matching OBS's LUID (null if not found)
// ---------------------------------------------------------------------------
static ComPtr<IDXGIAdapter1> findAdapter(const LUID* luid)
{
    if (!luid) return nullptr;

    ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))))
        return nullptr;

    ComPtr<IDXGIAdapter1> adapter;
    for (UINT i = 0; factory->EnumAdapters1(i, adapter.ReleaseAndGetAddressOf()) != DXGI_ERROR_NOT_FOUND; i++) {
        DXGI_ADAPTER_DESC1 desc = {};
        if (SUCCEEDED(adapter->GetDesc1(&desc)) &&
            desc.AdapterLuid.LowPart == luid->LowPart &&
            desc.AdapterLuid.HighPart == luid->HighPart) {
            HLOG_INFO("Using OBS adapter: %ls", desc.Description);
            return adapter;
        }
    }
    HLOG_WARNING("OBS adapter LUID %08X:%08X not found, using default adapter",
                 (uint32_t)luid->HighPart, (uint32_t)luid->LowPart);
    return nullptr;
}

// ---------------------------------------------------------------------------
// Initialize DX11
// ---------------------------------------------------------------------------
bool Renderer::init(HWND hwnd, uint32_t width, uint32_t height, const LUID* adapter_luid)
{
    if (initialized_) return true;

    HLOG_INFO("Initializing DX11 renderer: %ux%u", width, height);

    UINT flags = 0;
#ifdef _DEBUG
    flags |= D3D11_CREATE_DEVICE_DEBUG;
#endif

    ComPtr<IDXGIAdapter1> adapter = findAdapter(adapter_luid);

    D3D_FEATURE_LEVEL feature_level;
    HRESULT hr = D3D11CreateDevice(
        adapter.Get(),
        adapter ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE,
        nullptr, flags, nullptr, 0, D3D11_SDK_VERSION,
        device_.GetAddressOf(), &feature_level, context_.GetAddressOf());
    if (FAILED(hr)) {
        HLOG_ERROR("D3D11CreateDevice failed: 0x%08X", hr);
        return false;
    }
    HLOG_INFO("DX11 device created (feature level: 0x%X)", feature_level);

    // Swap chain from the device's own factory
    ComPtr<IDXGIDevice1> dxgi_device;
    ComPtr<IDXGIAdapter> dev_adapter;
    ComPtr<IDXGIFactory> factory;
    if (FAILED(device_.As(&dxgi_device)) ||
        FAILED(dxgi_device->GetAdapter(dev_adapter.GetAddressOf())) ||
        FAILED(dev_adapter->GetParent(IID_PPV_ARGS(&factory)))) {
        HLOG_ERROR("Failed to get DXGI factory from device");
        return false;
    }

    // Don't queue frames behind a busy GPU — show the newest one.
    dxgi_device->SetMaximumFrameLatency(1);

    DXGI_SWAP_CHAIN_DESC scd = {};
    scd.BufferCount       = 2;
    scd.BufferDesc.Width  = width;
    scd.BufferDesc.Height = height;
    scd.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    scd.BufferUsage       = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scd.OutputWindow      = hwnd;
    scd.SampleDesc.Count  = 1;
    scd.Windowed          = TRUE;
    scd.SwapEffect        = DXGI_SWAP_EFFECT_FLIP_DISCARD;

    hr = factory->CreateSwapChain(device_.Get(), &scd, swap_chain_.GetAddressOf());
    if (FAILED(hr)) {
        HLOG_ERROR("CreateSwapChain failed: 0x%08X", hr);
        return false;
    }
    factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);

    back_width_  = width;
    back_height_ = height;
    if (!createRenderTarget()) return false;

    // Compile shaders
    ComPtr<ID3DBlob> vs_blob, ps_blob, error_blob;

    hr = D3DCompile(g_shader_source, strlen(g_shader_source), "shader",
                    nullptr, nullptr, "VSMain", "vs_4_0", 0, 0,
                    vs_blob.GetAddressOf(), error_blob.GetAddressOf());
    if (FAILED(hr)) {
        HLOG_ERROR("Vertex shader compile failed: %s",
                   error_blob ? (const char*)error_blob->GetBufferPointer() : "unknown");
        return false;
    }

    hr = D3DCompile(g_shader_source, strlen(g_shader_source), "shader",
                    nullptr, nullptr, "PSMain", "ps_4_0", 0, 0,
                    ps_blob.GetAddressOf(), error_blob.ReleaseAndGetAddressOf());
    if (FAILED(hr)) {
        HLOG_ERROR("Pixel shader compile failed: %s",
                   error_blob ? (const char*)error_blob->GetBufferPointer() : "unknown");
        return false;
    }

    hr = device_->CreateVertexShader(vs_blob->GetBufferPointer(),
                                     vs_blob->GetBufferSize(), nullptr,
                                     vertex_shader_.GetAddressOf());
    if (FAILED(hr)) return false;

    hr = device_->CreatePixelShader(ps_blob->GetBufferPointer(),
                                    ps_blob->GetBufferSize(), nullptr,
                                    pixel_shader_.GetAddressOf());
    if (FAILED(hr)) return false;

    // Sampler (bilinear filtering for window scaling)
    D3D11_SAMPLER_DESC sd = {};
    sd.Filter   = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    hr = device_->CreateSamplerState(&sd, sampler_.GetAddressOf());
    if (FAILED(hr)) return false;

    initialized_ = true;
    HLOG_INFO("DX11 renderer initialized");
    return true;
}

// ---------------------------------------------------------------------------
// Resize
// ---------------------------------------------------------------------------
bool Renderer::resize(uint32_t width, uint32_t height)
{
    if (!initialized_ || width == 0 || height == 0)
        return false;

    releaseRenderTarget();

    HRESULT hr = swap_chain_->ResizeBuffers(0, width, height,
                                            DXGI_FORMAT_UNKNOWN, 0);
    if (FAILED(hr)) {
        HLOG_ERROR("ResizeBuffers failed: 0x%08X", hr);
        return false;
    }

    back_width_  = width;
    back_height_ = height;
    return createRenderTarget();
}

// ---------------------------------------------------------------------------
// Shared textures
// ---------------------------------------------------------------------------
void Renderer::closeSharedTextures()
{
    for (uint32_t i = 0; i < bridge::VIDEO_TEXTURE_COUNT; i++) {
        shared_mutex_[i].Reset();
        shared_tex_[i].Reset();
    }
    shared_count_ = 0;
}

bool Renderer::openSharedTextures(const uint32_t* handles, uint32_t count)
{
    if (!initialized_) return false;

    closeSharedTextures();
    if (count == 0 || count > bridge::VIDEO_TEXTURE_COUNT)
        return false;

    for (uint32_t i = 0; i < count; i++) {
        HANDLE h = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(handles[i]));
        HRESULT hr = device_->OpenSharedResource(h, IID_PPV_ARGS(&shared_tex_[i]));
        if (FAILED(hr)) {
            HLOG_ERROR("OpenSharedResource(%u) failed: 0x%08X", i, hr);
            closeSharedTextures();
            return false;
        }
        hr = shared_tex_[i].As(&shared_mutex_[i]);
        if (FAILED(hr)) {
            HLOG_ERROR("Shared texture %u has no keyed mutex: 0x%08X", i, hr);
            closeSharedTextures();
            return false;
        }
    }

    D3D11_TEXTURE2D_DESC desc = {};
    shared_tex_[0]->GetDesc(&desc);
    if (!createFrameTexture(desc.Width, desc.Height)) {
        closeSharedTextures();
        return false;
    }

    shared_count_ = count;
    HLOG_INFO("Opened %u shared textures (%ux%u, format %u)",
              count, desc.Width, desc.Height, desc.Format);
    return true;
}

bool Renderer::copySharedFrame(uint32_t index)
{
    if (!initialized_ || index >= shared_count_ || !frame_texture_)
        return false;

    // The plugin never writes the texture it last published, so this is
    // normally uncontended. Short timeout so a hiccup can't stall us.
    HRESULT hr = shared_mutex_[index]->AcquireSync(0, 10);
    if (hr != S_OK)
        return false;

    context_->CopyResource(frame_texture_.Get(), shared_tex_[index].Get());
    shared_mutex_[index]->ReleaseSync(0);

    has_frame_ = true;
    return true;
}

// ---------------------------------------------------------------------------
// Draw
// ---------------------------------------------------------------------------
void Renderer::draw()
{
    if (!initialized_ || !rtv_) return;

    float clear_color[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    context_->ClearRenderTargetView(rtv_.Get(), clear_color);

    if (!has_frame_ || !frame_srv_)
        return;

    context_->OMSetRenderTargets(1, rtv_.GetAddressOf(), nullptr);

    D3D11_VIEWPORT vp = {};
    vp.Width    = (float)back_width_;
    vp.Height   = (float)back_height_;
    vp.MaxDepth = 1.0f;
    context_->RSSetViewports(1, &vp);

    context_->VSSetShader(vertex_shader_.Get(), nullptr, 0);
    context_->PSSetShader(pixel_shader_.Get(), nullptr, 0);
    context_->PSSetShaderResources(0, 1, frame_srv_.GetAddressOf());
    context_->PSSetSamplers(0, 1, sampler_.GetAddressOf());
    context_->IASetInputLayout(nullptr);
    context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    // Fullscreen triangle (3 vertices, generated in VS)
    context_->Draw(3, 0);

    // Unbind so CopyResource into frame_texture_ next frame isn't hazarded
    ID3D11ShaderResourceView* null_srv = nullptr;
    context_->PSSetShaderResources(0, 1, &null_srv);
}

// ---------------------------------------------------------------------------
// Present
// ---------------------------------------------------------------------------
void Renderer::present(bool vsync)
{
    if (!initialized_) return;
    swap_chain_->Present(vsync ? 1 : 0, 0);
}

// ---------------------------------------------------------------------------
// Shutdown
// ---------------------------------------------------------------------------
void Renderer::shutdown()
{
    releaseRenderTarget();
    closeSharedTextures();
    frame_srv_.Reset();
    frame_texture_.Reset();
    vertex_shader_.Reset();
    pixel_shader_.Reset();
    sampler_.Reset();
    swap_chain_.Reset();
    context_.Reset();
    device_.Reset();
    initialized_ = false;
    has_frame_ = false;
}

// ---------------------------------------------------------------------------
// Internal helpers
// ---------------------------------------------------------------------------
bool Renderer::createRenderTarget()
{
    ComPtr<ID3D11Texture2D> back_buffer;
    HRESULT hr = swap_chain_->GetBuffer(0, IID_PPV_ARGS(&back_buffer));
    if (FAILED(hr)) {
        HLOG_ERROR("GetBuffer failed: 0x%08X", hr);
        return false;
    }

    hr = device_->CreateRenderTargetView(back_buffer.Get(), nullptr, rtv_.GetAddressOf());
    if (FAILED(hr)) {
        HLOG_ERROR("CreateRenderTargetView failed: 0x%08X", hr);
        return false;
    }

    return true;
}

void Renderer::releaseRenderTarget()
{
    if (context_) context_->OMSetRenderTargets(0, nullptr, nullptr);
    rtv_.Reset();
}

bool Renderer::createFrameTexture(uint32_t width, uint32_t height)
{
    frame_srv_.Reset();
    frame_texture_.Reset();
    has_frame_ = false;

    // OBS's shared textures are B8G8R8A8_TYPELESS. Use the same resource
    // format so CopyResource is always valid, and view it as UNORM: the
    // values are already sRGB-encoded, matching the UNORM back buffer.
    D3D11_TEXTURE2D_DESC td = {};
    td.Width            = width;
    td.Height           = height;
    td.MipLevels        = 1;
    td.ArraySize        = 1;
    td.Format           = DXGI_FORMAT_B8G8R8A8_TYPELESS;
    td.SampleDesc.Count = 1;
    td.Usage            = D3D11_USAGE_DEFAULT;
    td.BindFlags        = D3D11_BIND_SHADER_RESOURCE;

    HRESULT hr = device_->CreateTexture2D(&td, nullptr, frame_texture_.GetAddressOf());
    if (FAILED(hr)) {
        HLOG_ERROR("CreateTexture2D for frame failed: 0x%08X", hr);
        return false;
    }

    D3D11_SHADER_RESOURCE_VIEW_DESC srvd = {};
    srvd.Format              = DXGI_FORMAT_B8G8R8A8_UNORM;
    srvd.ViewDimension       = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvd.Texture2D.MipLevels = 1;
    hr = device_->CreateShaderResourceView(frame_texture_.Get(), &srvd,
                                           frame_srv_.GetAddressOf());
    if (FAILED(hr)) {
        HLOG_ERROR("CreateSRV for frame failed: 0x%08X", hr);
        return false;
    }

    frame_width_  = width;
    frame_height_ = height;
    HLOG_INFO("Frame texture created: %ux%u", width, height);
    return true;
}

} // namespace helper
