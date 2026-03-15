#pragma once
// ============================================================================
// window.h — Win32 window for Discord screen sharing
// ============================================================================
// Creates and manages a top-level window titled "OBS Discord Share".
// This window is what the user selects in Discord's Go Live / Screen Share.
// The window hosts a DirectX 11 swap chain for rendering video frames.
// ============================================================================

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <cstdint>

namespace helper {

class Window {
public:
    Window();
    ~Window();

    // Non-copyable
    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    // Create the window. Returns false on failure.
    bool create(uint32_t width, uint32_t height);

    // Destroy the window.
    void destroy();

    // Process pending Win32 messages. Returns false if WM_QUIT received.
    bool processMessages();

    // Get the window handle (for swap chain creation, etc.)
    HWND hwnd() const { return hwnd_; }

    // Get current client area size
    uint32_t clientWidth() const { return client_width_; }
    uint32_t clientHeight() const { return client_height_; }

    // Was the window resized since last check? Resets the flag.
    bool wasResized();

private:
    static LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handleMessage(UINT msg, WPARAM wp, LPARAM lp);

    HWND     hwnd_          = nullptr;
    uint32_t client_width_  = 0;
    uint32_t client_height_ = 0;
    bool     resized_       = false;
    bool     class_registered_ = false;
};

} // namespace helper
