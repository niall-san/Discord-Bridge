#pragma once
// ============================================================================
// renderer.h — DirectX 11 renderer for the helper window
// ============================================================================
// Initializes a DX11 device and swap chain, then renders incoming BGRA video
// frames as fullscreen textured quads. On init, renders a test pattern.
// ============================================================================

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <cstdint>
#include <wrl/client.h>  // ComPtr

namespace helper {

using Microsoft::WRL::ComPtr;

class Renderer {
public:
    Renderer();
    ~Renderer();

    // Non-copyable
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    // Initialize DX11 device and swap chain for the given window.
    bool init(HWND hwnd, uint32_t width, uint32_t height);

    // Handle window resize — recreate swap chain buffers.
    bool resize(uint32_t width, uint32_t height);

    // Upload a BGRA frame and render it to the window.
    // If data is null, renders the last frame or test pattern.
    void renderFrame(const uint8_t* bgra_data, uint32_t width, uint32_t height);

    // Present the back buffer.
    void present(bool vsync = true);

    // Cleanup all DX11 resources.
    void shutdown();

    bool isInitialized() const { return initialized_; }

private:
    bool createRenderTarget();
    void releaseRenderTarget();
    bool createFrameTexture(uint32_t width, uint32_t height);
    void renderTestPattern();

    // DX11 core objects
    ComPtr<ID3D11Device>           device_;
    ComPtr<ID3D11DeviceContext>    context_;
    ComPtr<IDXGISwapChain>        swap_chain_;

    // Render target (back buffer)
    ComPtr<ID3D11RenderTargetView> rtv_;

    // Frame texture (updated with incoming video data)
    ComPtr<ID3D11Texture2D>        frame_texture_;
    ComPtr<ID3D11ShaderResourceView> frame_srv_;

    // Fullscreen quad shaders and state
    ComPtr<ID3D11VertexShader>     vertex_shader_;
    ComPtr<ID3D11PixelShader>      pixel_shader_;
    ComPtr<ID3D11SamplerState>     sampler_;

    uint32_t frame_width_  = 0;
    uint32_t frame_height_ = 0;
    bool     initialized_  = false;
    bool     has_frame_    = false;
};

} // namespace helper
