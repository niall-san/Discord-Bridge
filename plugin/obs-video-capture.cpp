// ============================================================================
// obs-video-capture.cpp — OBS video frame capture implementation
// ============================================================================

#include "obs-video-capture.h"
#include "log.h"
#include <obs.h>

namespace bridge {

OBSVideoCapture::OBSVideoCapture()
{
}

OBSVideoCapture::~OBSVideoCapture()
{
    stop();
}

// ---------------------------------------------------------------------------
// Start capturing
// ---------------------------------------------------------------------------
bool OBSVideoCapture::start(VideoMode mode, uint32_t width, uint32_t height, uint32_t fps,
                             const char* scene_name, const char* source_name,
                             VideoFrameCallback callback)
{
    if (capturing_) {
        bridge_log(LOG_WARNING, "Video capture already running, stopping first");
        stop();
    }

    callback_ = std::move(callback);
    width_    = width;
    height_   = height;

    // For MVP: we use obs_add_raw_video_callback which captures the
    // program output (the composited final output). This works for the
    // PROGRAM_OUTPUT mode. Other modes will need additional work.
    if (mode != VideoMode::PROGRAM_OUTPUT) {
        bridge_log(LOG_WARNING, "Video mode %d not yet implemented, falling back to program output",
                   static_cast<int>(mode));
        // TODO: Implement SPECIFIC_SCENE mode (render scene to private texture)
        // TODO: Implement SPECIFIC_SOURCE mode (render source to private texture)
        // TODO: Implement PREVIEW_OUTPUT mode (if OBS exposes it)
    }

    // Request BGRA format at our target resolution.
    // OBS will scale the output for us via video_scale_info.
    struct video_scale_info conversion = {};
    conversion.format = VIDEO_FORMAT_BGRA;
    conversion.width  = width;
    conversion.height = height;
    // Leave colorspace/range as default — OBS will handle conversion

    // Register the callback.
    // obs_add_raw_video_callback receives frames on OBS's video output thread.
    // The conversion struct tells OBS to deliver frames in our requested format/size.
    obs_add_raw_video_callback(&conversion, onRawVideo, this);

    capturing_ = true;
    bridge_log(LOG_INFO, "Video capture started: %dx%d BGRA (mode=%d)",
               width, height, static_cast<int>(mode));
    return true;
}

// ---------------------------------------------------------------------------
// Stop capturing
// ---------------------------------------------------------------------------
void OBSVideoCapture::stop()
{
    if (!capturing_)
        return;

    obs_remove_raw_video_callback(onRawVideo, this);
    capturing_ = false;
    callback_  = nullptr;
    bridge_log(LOG_INFO, "Video capture stopped");
}

// ---------------------------------------------------------------------------
// OBS raw video callback
// ---------------------------------------------------------------------------
// Called on OBS's video output thread. frame->data[0] contains the BGRA pixels.
// frame->linesize[0] is the stride (bytes per row).
void OBSVideoCapture::onRawVideo(void* param, ::video_data* frame)
{
    auto* self = static_cast<OBSVideoCapture*>(param);
    if (!self || !self->callback_ || !frame)
        return;

    // BGRA data is in plane 0
    const uint8_t* data   = frame->data[0];
    uint32_t       stride = frame->linesize[0];

    if (!data || stride == 0)
        return;

    // Forward to the registered callback (which will write to shared memory)
    self->callback_(data, self->width_, self->height_, stride, frame->timestamp);
}

} // namespace bridge
