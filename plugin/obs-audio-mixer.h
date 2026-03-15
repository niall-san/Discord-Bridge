#pragma once
// ============================================================================
// obs-audio-mixer.h — Capture and mix audio from OBS sources
// ============================================================================
// Registers per-source audio capture callbacks with OBS to receive PCM audio
// from selected audio sources. Mixes them into a single stereo float32 stream
// and forwards to the IPC client.
//
// For MVP simplicity, the initial implementation uses obs_add_raw_audio_callback
// on the main mix (mix index 0) to capture the already-mixed program audio.
// Per-source selection is structured but initially stubbed behind the main mix.
// ============================================================================

#include <cstdint>
#include <functional>
#include <string>
#include <vector>
#include <mutex>

struct audio_data;

namespace bridge {

// Callback signature: called with mixed audio data
using AudioDataCallback = std::function<void(const float* data, uint32_t frame_count)>;

class OBSAudioMixer {
public:
    OBSAudioMixer();
    ~OBSAudioMixer();

    // Non-copyable
    OBSAudioMixer(const OBSAudioMixer&) = delete;
    OBSAudioMixer& operator=(const OBSAudioMixer&) = delete;

    // Start capturing audio.
    // audio_sources: list of OBS source names to capture. If empty, captures main mix.
    // callback: receives interleaved float32 stereo samples
    bool start(const std::vector<std::string>& audio_sources, AudioDataCallback callback);

    // Stop capturing audio.
    void stop();

    bool isCapturing() const { return capturing_; }

    // Get list of available audio sources from OBS (for UI population)
    static std::vector<std::string> enumerateAudioSources();

private:
    // OBS raw audio callback for main mix
    static void onRawAudio(void* param, size_t mix_idx, ::audio_data* data);

    // TODO: Per-source audio capture callbacks
    // static void onSourceAudio(void* param, obs_source_t* source,
    //                           const struct audio_data* data, bool muted);

    AudioDataCallback callback_;
    bool capturing_ = false;
    std::mutex mutex_;

    // TODO: Per-source tracking
    // struct SourceCapture {
    //     obs_source_t* source = nullptr;
    //     std::string name;
    // };
    // std::vector<SourceCapture> source_captures_;
};

} // namespace bridge
