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

    // Handle incoming video frames from shared memory
    void onVideoFrame(const uint8_t* data, uint32_t width, uint32_t height, uint32_t stride);

    // Handle incoming audio data from shared memory
    void onAudioData(const float* data, uint32_t frame_count);

    Window       window_;
    Renderer     renderer_;
    AudioPlayer  audio_;
    IPCServer    ipc_;

    uint32_t     target_width_  = bridge::DEFAULT_WIDTH;
    uint32_t     target_height_ = bridge::DEFAULT_HEIGHT;
    std::atomic<bool> shutdown_requested_{false};
};

} // namespace helper
