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
    bool connectPipe();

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

    // Write a BGRA frame to the back buffer and flip. Signals the video event.
    bool writeVideoFrame(const uint8_t* data, uint32_t width, uint32_t height,
                         uint32_t stride, uint64_t timestamp_ns);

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

    // Write index for double-buffered video (0 or 1)
    uint32_t video_write_index_ = 0;
    uint32_t frame_counter_ = 0;
};

} // namespace bridge
