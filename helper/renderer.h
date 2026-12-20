#pragma once
// ============================================================================
// renderer.h — DirectX 11 renderer for the helper window
// ============================================================================
// Creates a D3D11 device on the same adapter as OBS, opens the shared
// textures OBS renders into, copies the newest one into a local texture and
// draws it as a fullscreen triangle.
//
// Threading: every method except construction must be called from the same
// thread (the helper's render thread). D3D11 immediate contexts are not
// thread-safe.
// ============================================================================

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <cstdint>
#include <wrl/client.h>  // ComPtr

#include "bridge_types.h"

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
    // adapter_luid: OBS's adapter (shared textures only open on it); null =
    // system default adapter.
    bool init(HWND hwnd, uint32_t width, uint32_t height, const LUID* adapter_luid);

    // Handle window resize — recreate swap chain buffers.
    bool resize(uint32_t width, uint32_t height);

    // (Re)open the shared textures published by the plugin.
    bool openSharedTextures(const uint32_t* handles, uint32_t count);

    // Copy shared texture [index] into the local frame texture.
    // Returns false if the texture was busy or not open (frame skipped).
    bool copySharedFrame(uint32_t index);

    // Forget the current frame (next draw clears to black).
    void clearFrame() { has_frame_ = false; }

    // Draw the current frame (or black) to the back buffer.
    void draw();

    // Present the back buffer.
    void present(bool vsync = false);

    // Cleanup all DX11 resources.
    void shutdown();

    bool isInitialized() const { return initialized_; }

private:
    bool createRenderTarget();
    void releaseRenderTarget();
    bool createFrameTexture(uint32_t width, uint32_t height);
    void closeSharedTextures();

    // DX11 core objects
    ComPtr<ID3D11Device>           device_;
    ComPtr<ID3D11DeviceContext>    context_;
    ComPtr<IDXGISwapChain>         swap_chain_;

    // Render target (back buffer)
    ComPtr<ID3D11RenderTargetView> rtv_;
    uint32_t back_width_  = 0;
    uint32_t back_height_ = 0;

    // Shared textures from OBS (+ their keyed mutexes)
    ComPtr<ID3D11Texture2D>  shared_tex_[bridge::VIDEO_TEXTURE_COUNT];
    ComPtr<IDXGIKeyedMutex>  shared_mutex_[bridge::VIDEO_TEXTURE_COUNT];
    uint32_t                 shared_count_ = 0;

    // Local copy of the newest frame (sampled by the pixel shader)
    ComPtr<ID3D11Texture2D>          frame_texture_;
    ComPtr<ID3D11ShaderResourceView> frame_srv_;

    // Fullscreen triangle shaders and state
    ComPtr<ID3D11VertexShader>     vertex_shader_;
    ComPtr<ID3D11PixelShader>      pixel_shader_;
    ComPtr<ID3D11SamplerState>     sampler_;

    uint32_t frame_width_  = 0;
    uint32_t frame_height_ = 0;
    bool     initialized_  = false;
    bool     has_frame_    = false;
};

} // namespace helper
