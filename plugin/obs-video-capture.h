#pragma once
// ============================================================================
// obs-video-capture.h — Capture OBS program output on the GPU
// ============================================================================
// Renders OBS's main texture (scaled to the target resolution) into a small
// ring of D3D11 textures that are shared with the helper process. Frames never
// leave the GPU: no CPU scaling, no readback, no shared-memory pixel copies.
//
// All rendering happens in obs_add_main_rendered_callback on OBS's graphics
// thread, right after OBS composites the program output. The work per frame
// is one textured draw at the target resolution.
// ============================================================================

#include "bridge_protocol.h"
#include "bridge_types.h"
#include <atomic>
#include <cstdint>

struct gs_texture;

namespace bridge {

class IPCClient;

class OBSVideoCapture {
public:
    OBSVideoCapture();
    ~OBSVideoCapture();

    // Non-copyable
    OBSVideoCapture(const OBSVideoCapture&) = delete;
    OBSVideoCapture& operator=(const OBSVideoCapture&) = delete;

    // Create the shared textures and publish their handles (and OBS's
    // adapter) through ipc. Call after ipc shared memory exists and before
    // the helper is launched, so the helper can pick the right GPU.
    bool init(IPCClient* ipc, uint32_t width, uint32_t height, uint32_t fps);

    // Begin rendering frames into the shared textures.
    // scene_name / source_name: for SPECIFIC_SCENE / SPECIFIC_SOURCE modes
    // (not implemented yet — program output is used).
    bool start(VideoMode mode, const char* scene_name, const char* source_name);

    // Stop rendering and destroy the shared textures.
    void stop();

    bool isCapturing() const { return capturing_.load(); }

    uint64_t framesRendered() const { return frames_rendered_.load(std::memory_order_relaxed); }
    uint64_t framesDropped() const  { return frames_dropped_.load(std::memory_order_relaxed); }

private:
    // OBS main-rendered callback (graphics thread, graphics context entered)
    static void onMainRendered(void* param);
    void renderFrame();

    // Re-read shared handles (they change if OBS rebuilds its D3D device)
    void refreshHandlesIfChanged();

    void destroyTextures();

    IPCClient*  ipc_ = nullptr;
    gs_texture* textures_[VIDEO_TEXTURE_COUNT] = {};
    uint32_t    handles_[VIDEO_TEXTURE_COUNT]  = {};
    uint32_t    luid_low_  = 0;
    int32_t     luid_high_ = 0;

    uint32_t width_  = 0;
    uint32_t height_ = 0;
    uint32_t fps_    = 0;

    // Render every Nth OBS frame to approximate the target FPS
    uint32_t frame_divisor_ = 1;
    uint64_t tick_          = 0;

    std::atomic<bool>     capturing_{false};
    std::atomic<uint64_t> frames_rendered_{0};
    std::atomic<uint64_t> frames_dropped_{0};
};

} // namespace bridge
