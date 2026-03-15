// ============================================================================
// app.cpp — Helper application lifecycle implementation
// ============================================================================

#include "app.h"
#include "log.h"
#include "bridge_config.h"

namespace helper {

App::App()
{
}

App::~App()
{
    // Shutdown in reverse init order
    ipc_.shutdown();
    audio_.shutdown();
    renderer_.shutdown();
    window_.destroy();
}

// ---------------------------------------------------------------------------
// Initialize
// ---------------------------------------------------------------------------
bool App::init()
{
    HLOG_INFO("Initializing helper application");

    // 1. Create window
    if (!window_.create(target_width_, target_height_)) {
        HLOG_ERROR("Failed to create window");
        return false;
    }

    // 2. Initialize renderer
    if (!renderer_.init(window_.hwnd(), target_width_, target_height_)) {
        HLOG_ERROR("Failed to initialize renderer");
        return false;
    }

    // 3. Initialize audio player
    if (!audio_.init(bridge::AUDIO_SAMPLE_RATE, bridge::AUDIO_CHANNELS)) {
        HLOG_WARNING("Failed to initialize audio — continuing without audio");
        // Non-fatal: video will still work
    }

    // 4. Set up IPC handlers
    ipc_.setVideoHandler([this](const uint8_t* data, uint32_t w, uint32_t h, uint32_t stride) {
        onVideoFrame(data, w, h, stride);
    });

    ipc_.setAudioHandler([this](const float* data, uint32_t frame_count) {
        onAudioData(data, frame_count);
    });

    ipc_.setControlHandler([this](const bridge::MessageHeader& header, const void* payload) {
        onControlMessage(header, payload);
    });

    // 5. Start pipe server (waits for plugin to connect)
    if (!ipc_.startPipeServer()) {
        HLOG_ERROR("Failed to start IPC pipe server");
        return false;
    }

    // 6. Open shared memory (created by plugin before launching us)
    // Retry a few times since the plugin may have just created it
    bool shmem_ok = false;
    for (int attempt = 0; attempt < 10; attempt++) {
        if (ipc_.openSharedMemory()) {
            shmem_ok = true;
            break;
        }
        Sleep(200);
    }

    if (!shmem_ok) {
        HLOG_WARNING("Could not open shared memory yet — will retry when data arrives");
        // Non-fatal: the pipe server will still accept connections.
        // Shared memory might be created by the plugin slightly later.
    } else {
        // Start reader threads
        ipc_.startReadThreads();
    }

    // 7. Start audio playback
    audio_.start();

    HLOG_INFO("Helper application initialized");
    return true;
}

// ---------------------------------------------------------------------------
// Main loop
// ---------------------------------------------------------------------------
int App::run()
{
    HLOG_INFO("Entering main loop");

    // Render an initial black frame
    renderer_.renderFrame(nullptr, 0, 0);
    renderer_.present();

    while (!shutdown_requested_.load()) {
        // Process Win32 messages
        if (!window_.processMessages()) {
            HLOG_INFO("WM_QUIT received");
            break;
        }

        // Handle window resize
        if (window_.wasResized()) {
            uint32_t cw = window_.clientWidth();
            uint32_t ch = window_.clientHeight();
            if (cw > 0 && ch > 0) {
                renderer_.resize(cw, ch);
                HLOG_DEBUG("Window resized to %ux%u", cw, ch);
            }
        }

        // The actual rendering happens in onVideoFrame (called from IPC thread).
        // Here we just present at a steady rate if no new frames arrive.
        // TODO: Consider a more sophisticated frame pacing strategy.
        // For now, present is called from onVideoFrame, so the main loop just
        // needs to pump messages and handle resize.

        // Sleep briefly to avoid busy-waiting.
        // The real frame rate is driven by the IPC video events.
        Sleep(1);
    }

    HLOG_INFO("Exiting main loop");
    return 0;
}

// ---------------------------------------------------------------------------
// Request shutdown
// ---------------------------------------------------------------------------
void App::requestShutdown()
{
    shutdown_requested_.store(true);
    PostQuitMessage(0);
}

// ---------------------------------------------------------------------------
// Control message handler
// ---------------------------------------------------------------------------
void App::onControlMessage(const bridge::MessageHeader& header, const void* payload)
{
    switch (header.type) {
    case bridge::MessageType::CONFIGURE: {
        if (header.payload_size >= sizeof(bridge::ConfigurePayload)) {
            auto* config = reinterpret_cast<const bridge::ConfigurePayload*>(payload);
            HLOG_INFO("Received CONFIGURE: %ux%u @ %u FPS",
                      config->width, config->height, config->fps);

            target_width_  = config->width;
            target_height_ = config->height;

            // Reinitialize audio with the requested device if specified
            std::wstring device_name;
            if (config->audio_device_name[0] != '\0') {
                // Convert narrow char to wide string
                int len = MultiByteToWideChar(CP_UTF8, 0, config->audio_device_name, -1, nullptr, 0);
                if (len > 0) {
                    device_name.resize(len - 1);
                    MultiByteToWideChar(CP_UTF8, 0, config->audio_device_name, -1, &device_name[0], len);
                }
            }

            if (!device_name.empty()) {
                HLOG_INFO("Reinitializing audio with device: '%ls'", device_name.c_str());
                audio_.shutdown();
                if (!audio_.init(config->audio_sample_rate, config->audio_channels, device_name)) {
                    HLOG_WARNING("Failed to init audio with device '%ls', falling back", device_name.c_str());
                    audio_.init(config->audio_sample_rate, config->audio_channels);
                }
                audio_.start();
            }

            // ACK
            bridge::MessageHeader ack(bridge::MessageType::CONFIGURE_ACK);
            ipc_.sendMessage(ack);
        }
        break;
    }

    case bridge::MessageType::START_CAPTURE:
        HLOG_INFO("Received START_CAPTURE");
        // Shared memory reading is already running via the reader threads.
        // If we haven't opened shmem yet, try now.
        if (!ipc_.isConnected()) {
            HLOG_WARNING("Received START_CAPTURE but not fully connected");
        }
        break;

    case bridge::MessageType::STOP_CAPTURE:
        HLOG_INFO("Received STOP_CAPTURE");
        // Render black frame
        renderer_.renderFrame(nullptr, 0, 0);
        renderer_.present();
        break;

    default:
        HLOG_DEBUG("Unhandled control message type: %u", static_cast<uint32_t>(header.type));
        break;
    }
}

// ---------------------------------------------------------------------------
// Video frame handler (called from IPC video reader thread)
// ---------------------------------------------------------------------------
void App::onVideoFrame(const uint8_t* data, uint32_t width, uint32_t height, uint32_t stride)
{
    // Render the frame and present it
    // NOTE: This is called from the IPC reader thread, not the main thread.
    // DX11 device context is single-threaded by default, but since we're not
    // doing concurrent D3D work from the main thread, this is safe for MVP.
    // TODO: For robustness, consider deferring rendering to the main thread
    // and just copying frame data here.
    renderer_.renderFrame(data, width, height);
    renderer_.present(false);  // no vsync — present as fast as frames arrive
}

// ---------------------------------------------------------------------------
// Audio data handler (called from IPC audio reader thread)
// ---------------------------------------------------------------------------
void App::onAudioData(const float* data, uint32_t frame_count)
{
    audio_.submitSamples(data, frame_count);
}

} // namespace helper
