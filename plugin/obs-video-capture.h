#pragma once
// ============================================================================
// obs-video-capture.h — Capture video frames from OBS
// ============================================================================
// Registers a raw video callback with OBS to receive program output frames
// in BGRA format at the configured resolution. Frames are forwarded to the
// IPC client for sending to the helper process.
// ============================================================================

#include "bridge_protocol.h"
#include <cstdint>
#include <functional>

struct video_data;

namespace bridge {

// Callback signature: called with each new video frame
using VideoFrameCallback = std::function<void(const uint8_t* data, uint32_t width,
                                               uint32_t height, uint32_t stride,
                                               uint64_t timestamp_ns)>;

class OBSVideoCapture {
public:
    OBSVideoCapture();
    ~OBSVideoCapture();

    // Non-copyable
    OBSVideoCapture(const OBSVideoCapture&) = delete;
    OBSVideoCapture& operator=(const OBSVideoCapture&) = delete;

    // Start capturing video from OBS at the given resolution.
    // mode: which OBS output to capture
    // scene_name / source_name: for SPECIFIC_SCENE / SPECIFIC_SOURCE modes
    // callback: called on OBS's video thread with each frame
    bool start(VideoMode mode, uint32_t width, uint32_t height, uint32_t fps,
               const char* scene_name, const char* source_name,
               VideoFrameCallback callback);

    // Stop capturing and unregister OBS callback.
    void stop();

    bool isCapturing() const { return capturing_; }

private:
    // OBS raw video callback — static because OBS expects a C function pointer
    static void onRawVideo(void* param, ::video_data* frame);

    VideoFrameCallback callback_;
    bool capturing_ = false;
    uint32_t width_  = 0;
    uint32_t height_ = 0;

    // TODO: For SPECIFIC_SCENE/SOURCE modes, we'll need to set up a private
    // render target and manually render the source. For MVP, only PROGRAM_OUTPUT
    // is fully implemented. Other modes are accepted but fall back to program output.
};

} // namespace bridge
