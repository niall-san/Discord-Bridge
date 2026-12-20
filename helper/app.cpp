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

    // 2. Audio first, so a CONFIGURE arriving on the pipe thread never races it
    if (!audio_.init(bridge::AUDIO_SAMPLE_RATE, bridge::AUDIO_CHANNELS)) {
        HLOG_WARNING("Failed to initialize audio — continuing without audio");
    }
    audio_.start();

    // 3. IPC handlers
    ipc_.setVideoHandler([this](const VideoFrameInfo* frame) {
        onVideoTick(frame);
    });

    ipc_.setAudioHandler([this](const float* data, uint32_t frame_count) {
        onAudioData(data, frame_count);
    });

    ipc_.setControlHandler([this](const bridge::MessageHeader& header, const void* payload) {
        onControlMessage(header, payload);
    });

    // 4. Start pipe server early — the plugin connects ~500 ms after launch
    if (!ipc_.startPipeServer()) {
        HLOG_ERROR("Failed to start IPC pipe server");
        return false;
    }

    // 5. Open shared memory (created by the plugin before launching us).
    bool shmem_ok = false;
    for (int attempt = 0; attempt < 10; attempt++) {
        if (ipc_.openSharedMemory()) {
            shmem_ok = true;
            break;
        }
        Sleep(200);
    }

    // 6. Renderer on OBS's GPU (shared textures only open on that adapter)
    LUID luid = {};
    bool have_luid = shmem_ok && ipc_.readAdapterLuid(luid);
    if (!renderer_.init(window_.hwnd(), target_width_, target_height_,
                        have_luid ? &luid : nullptr)) {
        HLOG_ERROR("Failed to initialize renderer");
        return false;
    }

    if (!shmem_ok) {
        HLOG_WARNING("Could not open shared memory — no video will be shown");
        renderer_.draw();       // black; no render thread exists in this case
        renderer_.present();
    } else {
        // 7. Start reader threads (the video thread becomes the render thread)
        ipc_.startReadThreads();
    }

    HLOG_INFO("Helper application initialized");
    return true;
}

// ---------------------------------------------------------------------------
// Main loop
// ---------------------------------------------------------------------------
int App::run()
{
    HLOG_INFO("Entering main loop");

    while (!shutdown_requested_.load() && ipc_.isRunning()) {
        // Sleep until a window message arrives (or 100 ms to re-check state)
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 100, QS_ALLINPUT);

        if (!window_.processMessages()) {
            HLOG_INFO("WM_QUIT received");
            break;
        }

        // Hand resizes to the render thread (D3D is only used there)
        if (window_.wasResized()) {
            uint32_t cw = window_.clientWidth();
            uint32_t ch = window_.clientHeight();
            if (cw > 0 && ch > 0)
                pending_resize_.store((static_cast<uint64_t>(cw) << 32) | ch);
        }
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
        clear_requested_.store(true);   // render thread draws black
        break;

    default:
        HLOG_DEBUG("Unhandled control message type: %u", static_cast<uint32_t>(header.type));
        break;
    }
}

// ---------------------------------------------------------------------------
// Render tick (IPC video thread — the only thread that touches D3D after init)
// ---------------------------------------------------------------------------
void App::onVideoTick(const VideoFrameInfo* frame)
{
    bool redraw = false;

    if (uint64_t r = pending_resize_.exchange(0)) {
        uint32_t w = static_cast<uint32_t>(r >> 32);
        uint32_t h = static_cast<uint32_t>(r & 0xFFFFFFFFu);
        if (renderer_.resize(w, h))
            HLOG_DEBUG("Window resized to %ux%u", w, h);
        redraw = true;
    }

    if (clear_requested_.exchange(false)) {
        renderer_.clearFrame();
        redraw = true;
    }

    if (frame) {
        bool need_open = !textures_open_ || frame->generation != opened_generation_;
        if (need_open && (frame->generation != opened_generation_ || reopen_backoff_ == 0)) {
            textures_open_     = renderer_.openSharedTextures(frame->handles, frame->texture_count);
            opened_generation_ = frame->generation;
            reopen_backoff_    = textures_open_ ? 0 : 60;  // retry ~1 s later on failure
        } else if (reopen_backoff_ > 0) {
            reopen_backoff_--;
        }

        if (textures_open_ && renderer_.copySharedFrame(frame->index))
            redraw = true;
    }

    if (redraw) {
        renderer_.draw();
        renderer_.present(false);
    }
}

// ---------------------------------------------------------------------------
// Audio data handler (called from IPC audio reader thread)
// ---------------------------------------------------------------------------
void App::onAudioData(const float* data, uint32_t frame_count)
{
    audio_.submitSamples(data, frame_count);
}

} // namespace helper
