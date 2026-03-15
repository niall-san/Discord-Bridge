// ============================================================================
// renderer.cpp — DirectX 11 renderer implementation
// ============================================================================
// Renders BGRA frames received from the OBS plugin into the helper window.
// Uses a simple fullscreen quad approach: upload BGRA data to a texture,
// draw a screen-filling triangle with the texture sampled.
// ============================================================================

#include "renderer.h"
#include "log.h"
#include <d3dcompiler.h>
#include <cstring>
#include <vector>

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
// Initialize DX11
// ---------------------------------------------------------------------------
bool Renderer::init(HWND hwnd, uint32_t width, uint32_t height)
{
    if (initialized_) return true;

    HLOG_INFO("Initializing DX11 renderer: %ux%u", width, height);

    // Create device and swap chain
    DXGI_SWAP_CHAIN_DESC scd = {};
    scd.BufferCount       = 2;
    scd.BufferDesc.Width  = width;
    scd.BufferDesc.Height = height;
    scd.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM; // Matches BGRA
    scd.BufferDesc.RefreshRate.Numerator   = 60;
    scd.BufferDesc.RefreshRate.Denominator = 1;
    scd.BufferUsage       = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scd.OutputWindow      = hwnd;
    scd.SampleDesc.Count  = 1;
    scd.Windowed          = TRUE;
    scd.SwapEffect        = DXGI_SWAP_EFFECT_FLIP_DISCARD;

    UINT flags = 0;
#ifdef _DEBUG
    flags |= D3D11_CREATE_DEVICE_DEBUG;
#endif

    D3D_FEATURE_LEVEL feature_level;
    HRESULT hr = D3D11CreateDeviceAndSwapChain(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
        flags, nullptr, 0, D3D11_SDK_VERSION,
        &scd, swap_chain_.GetAddressOf(),
        device_.GetAddressOf(), &feature_level,
        context_.GetAddressOf());

    if (FAILED(hr)) {
        HLOG_ERROR("D3D11CreateDeviceAndSwapChain failed: 0x%08X", hr);
        return false;
    }

    HLOG_INFO("DX11 device created (feature level: 0x%X)", feature_level);

    // Create render target view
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
                    ps_blob.GetAddressOf(), error_blob.GetAddressOf());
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

    // Create sampler (bilinear filtering for scaling)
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
    if (!initialized_ || (width == 0 && height == 0))
        return false;

    releaseRenderTarget();

    HRESULT hr = swap_chain_->ResizeBuffers(0, width, height,
                                            DXGI_FORMAT_UNKNOWN, 0);
    if (FAILED(hr)) {
        HLOG_ERROR("ResizeBuffers failed: 0x%08X", hr);
        return false;
    }

    return createRenderTarget();
}

// ---------------------------------------------------------------------------
// Render a frame
// ---------------------------------------------------------------------------
void Renderer::renderFrame(const uint8_t* bgra_data, uint32_t width, uint32_t height)
{
    if (!initialized_) return;

    // Upload new frame data to texture
    if (bgra_data && width > 0 && height > 0) {
        // Recreate texture if size changed
        if (width != frame_width_ || height != frame_height_ || !frame_texture_) {
            if (!createFrameTexture(width, height))
                return;
        }

        // Update texture data
        D3D11_MAPPED_SUBRESOURCE mapped;
        HRESULT hr = context_->Map(frame_texture_.Get(), 0,
                                   D3D11_MAP_WRITE_DISCARD, 0, &mapped);
        if (SUCCEEDED(hr)) {
            uint32_t src_stride = width * 4;
            if (mapped.RowPitch == src_stride) {
                memcpy(mapped.pData, bgra_data, (size_t)src_stride * height);
            } else {
                // Copy row by row if pitch differs
                for (uint32_t y = 0; y < height; y++) {
                    memcpy((uint8_t*)mapped.pData + y * mapped.RowPitch,
                           bgra_data + y * src_stride,
                           src_stride);
                }
            }
            context_->Unmap(frame_texture_.Get(), 0);
            has_frame_ = true;
        }
    }

    // Render
    float clear_color[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    context_->ClearRenderTargetView(rtv_.Get(), clear_color);

    if (has_frame_ && frame_srv_) {
        // Set up pipeline for fullscreen quad
        context_->OMSetRenderTargets(1, rtv_.GetAddressOf(), nullptr);

        // Set viewport
        D3D11_VIEWPORT vp = {};
        DXGI_SWAP_CHAIN_DESC desc;
        swap_chain_->GetDesc(&desc);
        vp.Width    = (float)desc.BufferDesc.Width;
        vp.Height   = (float)desc.BufferDesc.Height;
        vp.MaxDepth = 1.0f;
        context_->RSSetViewports(1, &vp);

        context_->VSSetShader(vertex_shader_.Get(), nullptr, 0);
        context_->PSSetShader(pixel_shader_.Get(), nullptr, 0);
        context_->PSSetShaderResources(0, 1, frame_srv_.GetAddressOf());
        context_->PSSetSamplers(0, 1, sampler_.GetAddressOf());

        context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

        // Draw fullscreen triangle (3 vertices, no vertex buffer — generated in VS)
        context_->Draw(3, 0);
    }
    // else: cleared to black (no frame yet)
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

    D3D11_TEXTURE2D_DESC td = {};
    td.Width            = width;
    td.Height           = height;
    td.MipLevels        = 1;
    td.ArraySize        = 1;
    td.Format           = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage            = D3D11_USAGE_DYNAMIC;
    td.BindFlags        = D3D11_BIND_SHADER_RESOURCE;
    td.CPUAccessFlags   = D3D11_CPU_ACCESS_WRITE;

    HRESULT hr = device_->CreateTexture2D(&td, nullptr, frame_texture_.GetAddressOf());
    if (FAILED(hr)) {
        HLOG_ERROR("CreateTexture2D for frame failed: 0x%08X", hr);
        return false;
    }

    hr = device_->CreateShaderResourceView(frame_texture_.Get(), nullptr,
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

void Renderer::renderTestPattern()
{
    // Generate a simple gradient test pattern
    if (frame_width_ == 0 || frame_height_ == 0) return;

    std::vector<uint8_t> test_data(frame_width_ * frame_height_ * 4);
    for (uint32_t y = 0; y < frame_height_; y++) {
        for (uint32_t x = 0; x < frame_width_; x++) {
            uint32_t idx = (y * frame_width_ + x) * 4;
            test_data[idx + 0] = (uint8_t)(x * 255 / frame_width_);   // B
            test_data[idx + 1] = (uint8_t)(y * 255 / frame_height_);  // G
            test_data[idx + 2] = 128;                                   // R
            test_data[idx + 3] = 255;                                   // A
        }
    }

    renderFrame(test_data.data(), frame_width_, frame_height_);
}

} // namespace helper
