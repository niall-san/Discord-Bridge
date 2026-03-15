#pragma once
// ============================================================================
// audio-player.h — WASAPI audio playback for the helper
// ============================================================================
// Plays audio samples received from the OBS plugin through WASAPI shared mode.
// Discord's screen share captures per-application audio from this process,
// so audio played here becomes the "application audio" Discord broadcasts.
// ============================================================================

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <cstdint>
#include <atomic>
#include <thread>
#include <mutex>
#include <vector>
#include <string>

namespace helper {

class AudioPlayer {
public:
    AudioPlayer();
    ~AudioPlayer();

    // Non-copyable
    AudioPlayer(const AudioPlayer&) = delete;
    AudioPlayer& operator=(const AudioPlayer&) = delete;

    // Initialize WASAPI in shared mode. sample_rate and channels must match
    // what the plugin sends (typically 48000 Hz, 2 channels, float32).
    // If device_name is non-empty, searches for a matching render endpoint.
    bool init(uint32_t sample_rate, uint32_t channels, const std::wstring& device_name = L"");

    // Start the playback thread.
    bool start();

    // Stop playback.
    void stop();

    // Submit audio data (interleaved float32). Called from IPC read thread.
    // Thread-safe — copies data into an internal buffer.
    void submitSamples(const float* data, uint32_t frame_count);

    // Shutdown and release WASAPI resources.
    void shutdown();

    bool isPlaying() const { return playing_.load(); }

    // Enumerate all active audio render endpoints (friendly names).
    // Static utility — can be called without an AudioPlayer instance.
    static std::vector<std::wstring> enumerateDevices();

private:
    // Background thread that feeds WASAPI
    void playbackLoop();

    // Read samples from our internal buffer
    uint32_t readSamples(float* dest, uint32_t frame_count);

    // Find a render endpoint by friendly name (case-insensitive substring match)
    IMMDevice* findDeviceByName(const std::wstring& name);

    // WASAPI objects
    IMMDeviceEnumerator* enumerator_    = nullptr;
    IMMDevice*           device_        = nullptr;
    IAudioClient*        audio_client_  = nullptr;
    IAudioRenderClient*  render_client_ = nullptr;
    HANDLE               buffer_event_  = nullptr;

    uint32_t sample_rate_ = 48000;
    uint32_t channels_    = 2;
    uint32_t buffer_frames_ = 0;  // WASAPI buffer size in frames

    // Internal ring buffer for incoming samples
    std::vector<float> ring_buffer_;
    uint32_t ring_write_pos_ = 0;
    uint32_t ring_read_pos_  = 0;
    uint32_t ring_capacity_  = 0;  // in floats (frames * channels)
    std::mutex ring_mutex_;

    // Playback thread
    std::thread playback_thread_;
    std::atomic<bool> playing_{false};
    std::atomic<bool> stop_requested_{false};
};

} // namespace helper
