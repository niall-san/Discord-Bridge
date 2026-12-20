#pragma once
// ============================================================================
// app.h — Helper application lifecycle
// ============================================================================
// Owns all helper components (window, renderer, audio, IPC) and runs the
// main message loop. Created by WinMain and destroyed on exit.
// ============================================================================

#include "window.h"
#include "renderer.h"
#include "audio-player.h"
#include "ipc-server.h"
#include "bridge_protocol.h"
#include <cstdint>
#include <atomic>

namespace helper {

class App {
public:
    App();
    ~App();

    // Non-copyable
    App(const App&) = delete;
    App& operator=(const App&) = delete;

    // Initialize all components. Returns false on failure.
    bool init();

    // Run the main loop (blocks until exit). Returns exit code.
    int run();

    // Request shutdown (can be called from any thread).
    void requestShutdown();

private:
    // Handle incoming control messages from the plugin
    void onControlMessage(const bridge::MessageHeader& header, const void* payload);

    // Render-thread tick: apply pending resize/clear, show new frame if any.
    // All D3D work happens here, on the IPC video thread.
    void onVideoTick(const VideoFrameInfo* frame);

    // Handle incoming audio data from shared memory
    void onAudioData(const float* data, uint32_t frame_count);

    Window       window_;
    Renderer     renderer_;
    AudioPlayer  audio_;
    IPCServer    ipc_;

    uint32_t     target_width_  = bridge::DEFAULT_WIDTH;
    uint32_t     target_height_ = bridge::DEFAULT_HEIGHT;
    std::atomic<bool> shutdown_requested_{false};

    // Requests from other threads to the render thread
    std::atomic<uint64_t> pending_resize_{0};   // (w << 32) | h, 0 = none
    std::atomic<bool>     clear_requested_{true};

    // Render-thread state
    bool     textures_open_      = false;
    uint32_t opened_generation_  = 0;
    uint32_t reopen_backoff_     = 0;
};

} // namespace helper
