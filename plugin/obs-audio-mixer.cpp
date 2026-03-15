// ============================================================================
// obs-audio-mixer.cpp — OBS audio capture implementation
// ============================================================================

#include "obs-audio-mixer.h"
#include "log.h"
#include "bridge_config.h"
#include <obs.h>

namespace bridge {

OBSAudioMixer::OBSAudioMixer()
{
}

OBSAudioMixer::~OBSAudioMixer()
{
    stop();
}

// ---------------------------------------------------------------------------
// Start capturing audio
// ---------------------------------------------------------------------------
bool OBSAudioMixer::start(const std::vector<std::string>& audio_sources,
                           AudioDataCallback callback)
{
    if (capturing_) {
        bridge_log(LOG_WARNING, "Audio capture already running, stopping first");
        stop();
    }

    callback_ = std::move(callback);

    // For MVP: use the main OBS audio mix (mix index 0).
    // This captures the already-mixed program audio output, which is the
    // simplest approach and doesn't require per-source callback management.
    //
    // TODO: When audio_sources is non-empty, register per-source callbacks
    // using obs_source_add_audio_capture_callback() for each named source,
    // and mix them manually. This gives the user fine-grained control over
    // which audio sources Discord hears.

    if (!audio_sources.empty()) {
        bridge_log(LOG_INFO, "Per-source audio selection requested (%zu sources) "
                   "— falling back to main mix for MVP",
                   audio_sources.size());
    }

    // Request float32 stereo at 48kHz — matches our shared memory format
    struct audio_convert_info conversion = {};
    conversion.format          = AUDIO_FORMAT_FLOAT_PLANAR;
    conversion.samples_per_sec = AUDIO_SAMPLE_RATE;
    conversion.speakers        = SPEAKERS_STEREO;

    obs_add_raw_audio_callback(0, &conversion, onRawAudio, this);

    capturing_ = true;
    bridge_log(LOG_INFO, "Audio capture started (main mix, stereo float32 @ %u Hz)",
               AUDIO_SAMPLE_RATE);
    return true;
}

// ---------------------------------------------------------------------------
// Stop capturing audio
// ---------------------------------------------------------------------------
void OBSAudioMixer::stop()
{
    if (!capturing_)
        return;

    obs_remove_raw_audio_callback(0, onRawAudio, this);

    // TODO: Remove per-source callbacks when implemented
    // for (auto& sc : source_captures_) {
    //     if (sc.source) {
    //         obs_source_remove_audio_capture_callback(sc.source, onSourceAudio, this);
    //         obs_source_release(sc.source);
    //     }
    // }
    // source_captures_.clear();

    capturing_ = false;
    callback_  = nullptr;
    bridge_log(LOG_INFO, "Audio capture stopped");
}

// ---------------------------------------------------------------------------
// OBS raw audio callback
// ---------------------------------------------------------------------------
// Called on OBS's audio thread with mixed program audio.
// For AUDIO_FORMAT_FLOAT_PLANAR: data->data[0] = left channel, data->data[1] = right channel.
// We need to interleave them for our shared memory format.
void OBSAudioMixer::onRawAudio(void* param, size_t /*mix_idx*/, ::audio_data* data)
{
    auto* self = static_cast<OBSAudioMixer*>(param);
    if (!self || !self->callback_ || !data)
        return;

    uint32_t frames = data->frames;
    if (frames == 0)
        return;

    const float* left  = reinterpret_cast<const float*>(data->data[0]);
    const float* right = reinterpret_cast<const float*>(data->data[1]);

    if (!left || !right)
        return;

    // Interleave L/R into a temporary buffer
    // TODO: Consider a persistent buffer to avoid allocation on audio thread.
    // For MVP, this is acceptable since the audio callback already involves copies.
    std::vector<float> interleaved(frames * 2);
    for (uint32_t i = 0; i < frames; i++) {
        interleaved[i * 2]     = left[i];
        interleaved[i * 2 + 1] = right[i];
    }

    self->callback_(interleaved.data(), frames);
}

// ---------------------------------------------------------------------------
// Enumerate available audio sources
// ---------------------------------------------------------------------------
struct AudioSourceEnum {
    std::vector<std::string> names;
};

static bool enumSourceCallback(void* param, obs_source_t* source)
{
    auto* ctx = static_cast<AudioSourceEnum*>(param);

    // Check if this source has audio output capability
    uint32_t flags = obs_source_get_output_flags(source);
    if (flags & OBS_SOURCE_AUDIO) {
        const char* name = obs_source_get_name(source);
        if (name && name[0])
            ctx->names.push_back(name);
    }

    return true; // continue enumeration
}

std::vector<std::string> OBSAudioMixer::enumerateAudioSources()
{
    AudioSourceEnum ctx;
    obs_enum_sources(enumSourceCallback, &ctx);
    return ctx.names;
}

} // namespace bridge
