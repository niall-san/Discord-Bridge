// ============================================================================
// obs-video-capture.cpp — GPU shared-texture capture of OBS program output
// ============================================================================

#include "obs-video-capture.h"
#include "ipc-client.h"
#include "log.h"
#include <obs.h>
#include <util/platform.h>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <cmath>

namespace bridge {

// Look up the LUID of the adapter OBS's D3D11 device runs on.
static bool getObsAdapterLuid(uint32_t& low, int32_t& high)
{
    auto* device = static_cast<ID3D11Device*>(gs_get_device_obj());
    if (!device)
        return false;

    IDXGIDevice* dxgi_device = nullptr;
    if (FAILED(device->QueryInterface(__uuidof(IDXGIDevice),
                                      reinterpret_cast<void**>(&dxgi_device))))
        return false;

    bool ok = false;
    IDXGIAdapter* adapter = nullptr;
    if (SUCCEEDED(dxgi_device->GetAdapter(&adapter))) {
        DXGI_ADAPTER_DESC desc = {};
        if (SUCCEEDED(adapter->GetDesc(&desc))) {
            low  = desc.AdapterLuid.LowPart;
            high = desc.AdapterLuid.HighPart;
            ok   = true;
        }
        adapter->Release();
    }
    dxgi_device->Release();
    return ok;
}

OBSVideoCapture::OBSVideoCapture()
{
}

OBSVideoCapture::~OBSVideoCapture()
{
    stop();
}

// ---------------------------------------------------------------------------
// Create shared textures
// ---------------------------------------------------------------------------
bool OBSVideoCapture::init(IPCClient* ipc, uint32_t width, uint32_t height, uint32_t fps)
{
    stop();

    ipc_    = ipc;
    width_  = width;
    height_ = height;
    fps_    = fps;

    obs_enter_graphics();

    if (gs_get_device_type() != GS_DEVICE_DIRECT3D_11) {
        obs_leave_graphics();
        bridge_log(LOG_ERROR, "GPU capture requires OBS's Direct3D 11 renderer");
        return false;
    }

    bool ok = getObsAdapterLuid(luid_low_, luid_high_);
    if (!ok)
        bridge_log(LOG_WARNING, "Could not determine OBS adapter LUID; helper will use its default GPU");

    for (uint32_t i = 0; i < VIDEO_TEXTURE_COUNT; i++) {
        textures_[i] = gs_texture_create(width, height, GS_BGRA, 1, nullptr,
                                         GS_RENDER_TARGET | GS_SHARED_KM_TEX);
        if (!textures_[i]) {
            bridge_log(LOG_ERROR, "Failed to create shared texture %u (%ux%u)", i, width, height);
            destroyTextures();
            obs_leave_graphics();
            return false;
        }

        handles_[i] = gs_texture_get_shared_handle(textures_[i]);
        if (handles_[i] == GS_INVALID_HANDLE) {
            bridge_log(LOG_ERROR, "Shared texture %u has no shared handle", i);
            destroyTextures();
            obs_leave_graphics();
            return false;
        }

        // Keyed-mutex textures are created already acquired (key 0) by
        // libobs; release so the helper can open and lock them.
        gs_texture_release_sync(textures_[i], 0);
    }

    obs_leave_graphics();

    ipc_->publishTextures(handles_, VIDEO_TEXTURE_COUNT, luid_low_, luid_high_, fps_);

    bridge_log(LOG_INFO, "Created %u shared textures %ux%u (adapter LUID %08X:%08X)",
               VIDEO_TEXTURE_COUNT, width, height,
               static_cast<uint32_t>(luid_high_), luid_low_);
    return true;
}

// ---------------------------------------------------------------------------
// Start rendering
// ---------------------------------------------------------------------------
bool OBSVideoCapture::start(VideoMode mode, const char* /*scene_name*/,
                            const char* /*source_name*/)
{
    if (!textures_[0] || !ipc_) {
        bridge_log(LOG_ERROR, "Video capture started before init()");
        return false;
    }
    if (capturing_.load())
        return true;

    if (mode != VideoMode::PROGRAM_OUTPUT) {
        bridge_log(LOG_WARNING, "Video mode %d not yet implemented, falling back to program output",
                   static_cast<int>(mode));
        // TODO: SPECIFIC_SCENE / SPECIFIC_SOURCE: render the scene/source with
        // obs_source_video_render() into the shared texture instead.
    }

    // OBS renders at its own FPS; skip frames to approximate the target.
    frame_divisor_ = 1;
    struct obs_video_info ovi = {};
    if (obs_get_video_info(&ovi) && ovi.fps_den > 0 && fps_ > 0) {
        double obs_fps = static_cast<double>(ovi.fps_num) / ovi.fps_den;
        long div = std::lround(obs_fps / fps_);
        frame_divisor_ = div > 1 ? static_cast<uint32_t>(div) : 1;
    }
    tick_ = 0;
    frames_rendered_.store(0);
    frames_dropped_.store(0);

    capturing_.store(true);
    obs_add_main_rendered_callback(onMainRendered, this);

    bridge_log(LOG_INFO, "GPU video capture started: %ux%u, every %u OBS frame(s)",
               width_, height_, frame_divisor_);
    return true;
}

// ---------------------------------------------------------------------------
// Stop
// ---------------------------------------------------------------------------
void OBSVideoCapture::stop()
{
    if (capturing_.exchange(false)) {
        // Takes OBS's draw-callback mutex, so no callback is running after this.
        obs_remove_main_rendered_callback(onMainRendered, this);
        bridge_log(LOG_INFO, "GPU video capture stopped");
    }

    if (textures_[0] || textures_[1] || textures_[2]) {
        obs_enter_graphics();
        destroyTextures();
        obs_leave_graphics();
    }
    ipc_ = nullptr;
}

void OBSVideoCapture::destroyTextures()
{
    for (uint32_t i = 0; i < VIDEO_TEXTURE_COUNT; i++) {
        if (textures_[i]) {
            gs_texture_destroy(textures_[i]);
            textures_[i] = nullptr;
        }
        handles_[i] = 0;
    }
}

// ---------------------------------------------------------------------------
// Render callback (OBS graphics thread)
// ---------------------------------------------------------------------------
void OBSVideoCapture::onMainRendered(void* param)
{
    auto* self = static_cast<OBSVideoCapture*>(param);
    if (self && self->capturing_.load(std::memory_order_relaxed))
        self->renderFrame();
}

void OBSVideoCapture::refreshHandlesIfChanged()
{
    bool changed = false;
    for (uint32_t i = 0; i < VIDEO_TEXTURE_COUNT; i++) {
        uint32_t h = gs_texture_get_shared_handle(textures_[i]);
        if (h != handles_[i]) {
            handles_[i] = h;
            changed = true;
        }
    }
    if (changed) {
        bridge_log(LOG_INFO, "Shared texture handles changed (device rebuilt); republishing");
        getObsAdapterLuid(luid_low_, luid_high_);
        ipc_->publishTextures(handles_, VIDEO_TEXTURE_COUNT, luid_low_, luid_high_, fps_);
    }
}

void OBSVideoCapture::renderFrame()
{
    if ((tick_++ % frame_divisor_) != 0)
        return;

    gs_texture_t* main_tex = obs_get_main_texture();
    if (!main_tex)
        return;

    refreshHandlesIfChanged();

    // Pick a texture the helper isn't holding. Never wait: if both candidates
    // are busy, drop this frame rather than stall OBS's render thread.
    uint32_t latest = ipc_->latestVideoIndex() % VIDEO_TEXTURE_COUNT;
    int target = -1;
    for (uint32_t step = 1; step < VIDEO_TEXTURE_COUNT; step++) {
        uint32_t idx = (latest + step) % VIDEO_TEXTURE_COUNT;
        if (gs_texture_acquire_sync(textures_[idx], 0, 0) == 0) {
            target = static_cast<int>(idx);
            break;
        }
    }
    if (target < 0) {
        frames_dropped_.fetch_add(1, std::memory_order_relaxed);
        return;
    }

    gs_texture_t* dest = textures_[target];
    const uint32_t base_w = gs_texture_get_width(main_tex);
    const uint32_t base_h = gs_texture_get_height(main_tex);

    // Save OBS's state — we're called mid-frame with its render target bound.
    gs_texture_t*        prev_rt    = gs_get_render_target();
    gs_zstencil_t*       prev_zs    = gs_get_zstencil_target();
    enum gs_color_space  prev_space = gs_get_color_space();

    gs_viewport_push();
    gs_projection_push();
    gs_matrix_push();
    gs_matrix_identity();

    gs_set_render_target_with_color_space(dest, nullptr, GS_CS_SRGB);
    gs_set_viewport(0, 0, static_cast<int>(width_), static_cast<int>(height_));
    gs_ortho(0.0f, static_cast<float>(base_w), 0.0f, static_cast<float>(base_h), -100.0f, 100.0f);

    // Draws the main texture with OBS's own colour handling (incl. HDR
    // tonemapping) and GPU scaling to our viewport.
    obs_render_main_texture_src_color_only();

    gs_set_render_target_with_color_space(prev_rt, prev_zs, prev_space);
    gs_matrix_pop();
    gs_projection_pop();
    gs_viewport_pop();

    // Releasing the keyed mutex flushes our commands; the helper's acquire
    // then orders its copy after this draw on the GPU.
    gs_texture_release_sync(dest, 0);

    ipc_->publishFrame(static_cast<uint32_t>(target), os_gettime_ns());
    frames_rendered_.fetch_add(1, std::memory_order_relaxed);
}

} // namespace bridge
