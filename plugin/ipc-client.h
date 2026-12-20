#pragma once
// ============================================================================
// ipc-client.h — IPC client (plugin side)
// ============================================================================
// Manages the connection from the OBS plugin to the helper process:
//   - Named pipe for control messages
//   - Shared memory regions for video frames and audio samples
//   - Named events for signaling new data
// ============================================================================

#include "bridge_protocol.h"
#include "bridge_types.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <cstdint>
#include <atomic>
#include <string>

namespace bridge {

class IPCClient {
public:
    IPCClient();
    ~IPCClient();

    // Non-copyable
    IPCClient(const IPCClient&) = delete;
    IPCClient& operator=(const IPCClient&) = delete;

    // ---------------------------------------------------------------------------
    // Connection lifecycle
    // ---------------------------------------------------------------------------

    // Create shared memory regions and events. Call before connecting pipe.
    bool createSharedMemory(uint32_t video_width, uint32_t video_height);

    // Connect to the helper's named pipe. Returns false if helper is not running.
    bool connectPipe(bool quiet = false);

    // Send a control message over the pipe.
    bool sendMessage(const MessageHeader& header, const void* payload = nullptr);

    // Receive a control message from the pipe (non-blocking peek + read).
    bool receiveMessage(MessageHeader& header, void* payload, uint32_t payload_buf_size);

    // Disconnect pipe and release shared memory.
    void disconnect();

    // Check if pipe is connected.
    bool isConnected() const;

    // ---------------------------------------------------------------------------
    // Video frame writing
    // ---------------------------------------------------------------------------

    // Publish the shared texture handles and the adapter they live on.
    void publishTextures(const uint32_t* handles, uint32_t count,
                         uint32_t luid_low, int32_t luid_high, uint32_t fps);

    // Mark texture_index as holding the newest frame and signal the helper.
    void publishFrame(uint32_t texture_index, uint64_t timestamp_ns);

    // Index of the texture most recently published.
    uint32_t latestVideoIndex() const;

    // ---------------------------------------------------------------------------
    // Audio sample writing
    // ---------------------------------------------------------------------------

    // Write interleaved float32 stereo samples to the audio ring buffer.
    // Signals the audio event.
    bool writeAudioSamples(const float* data, uint32_t frame_count);

    // ---------------------------------------------------------------------------
    // Shutdown event
    // ---------------------------------------------------------------------------

    // Signal the shutdown event to tell the helper to exit.
    void signalShutdown();

private:
    // Named pipe
    HANDLE pipe_ = INVALID_HANDLE_VALUE;

    // Video shared memory
    HANDLE video_mapping_  = nullptr;
    void*  video_view_     = nullptr;
    HANDLE video_event_    = nullptr;
    uint32_t video_width_  = 0;
    uint32_t video_height_ = 0;

    // Audio shared memory
    HANDLE audio_mapping_  = nullptr;
    void*  audio_view_     = nullptr;
    HANDLE audio_event_    = nullptr;

    // Shutdown event
    HANDLE shutdown_event_ = nullptr;
};

} // namespace bridge
