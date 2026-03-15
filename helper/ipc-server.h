#pragma once
// ============================================================================
// ipc-server.h — IPC server (helper side)
// ============================================================================
// The counterpart of the plugin's IPCClient. Manages:
//   - Named pipe server for control messages
//   - Mapping into shared memory created by the plugin
//   - Reading video frames and audio samples from shared memory
// ============================================================================

#include "bridge_protocol.h"
#include "bridge_types.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <cstdint>
#include <functional>
#include <atomic>
#include <thread>

namespace helper {

// Callbacks for incoming data
using VideoFrameHandler = std::function<void(const uint8_t* data, uint32_t width,
                                             uint32_t height, uint32_t stride)>;
using AudioDataHandler  = std::function<void(const float* data, uint32_t frame_count)>;
using ControlHandler    = std::function<void(const bridge::MessageHeader& header,
                                             const void* payload)>;

class IPCServer {
public:
    IPCServer();
    ~IPCServer();

    // Non-copyable
    IPCServer(const IPCServer&) = delete;
    IPCServer& operator=(const IPCServer&) = delete;

    // ---------------------------------------------------------------------------
    // Setup
    // ---------------------------------------------------------------------------

    // Set handlers for incoming data
    void setVideoHandler(VideoFrameHandler handler);
    void setAudioHandler(AudioDataHandler handler);
    void setControlHandler(ControlHandler handler);

    // ---------------------------------------------------------------------------
    // Lifecycle
    // ---------------------------------------------------------------------------

    // Create named pipe server and start listening for the plugin to connect.
    bool startPipeServer();

    // Open the shared memory regions created by the plugin.
    bool openSharedMemory();

    // Start background threads for reading video/audio from shared memory
    // and processing control messages.
    bool startReadThreads();

    // Stop all threads and release resources.
    void shutdown();

    // Check if the plugin is connected.
    bool isConnected() const;

    // ---------------------------------------------------------------------------
    // Message sending (helper → plugin)
    // ---------------------------------------------------------------------------

    bool sendMessage(const bridge::MessageHeader& header, const void* payload = nullptr);

private:
    // Pipe server thread — waits for connection, reads control messages
    void pipeServerLoop();

    // Video reader thread — waits on video event, reads frame from shmem
    void videoReaderLoop();

    // Audio reader thread — waits on audio event, reads samples from shmem
    void audioReaderLoop();

    // ---- Named pipe ----
    HANDLE pipe_             = INVALID_HANDLE_VALUE;
    std::thread pipe_thread_;

    // ---- Video shared memory ----
    HANDLE video_mapping_    = nullptr;
    void*  video_view_       = nullptr;
    HANDLE video_event_      = nullptr;
    std::thread video_thread_;

    // ---- Audio shared memory ----
    HANDLE audio_mapping_    = nullptr;
    void*  audio_view_       = nullptr;
    HANDLE audio_event_      = nullptr;
    std::thread audio_thread_;

    // ---- Shutdown event ----
    HANDLE shutdown_event_   = nullptr;

    // ---- Handlers ----
    VideoFrameHandler video_handler_;
    AudioDataHandler  audio_handler_;
    ControlHandler    control_handler_;

    // ---- State ----
    std::atomic<bool> running_{false};
    std::atomic<bool> connected_{false};

    // ---- Last known video state (for detecting new frames) ----
    uint32_t last_frame_counter_ = 0;
};

} // namespace helper
