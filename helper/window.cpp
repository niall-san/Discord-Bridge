// ============================================================================
// window.cpp — Win32 window implementation
// ============================================================================

#include "window.h"
#include "log.h"
#include "bridge_config.h"

namespace helper {

Window::Window()
{
}

Window::~Window()
{
    destroy();
}

// ---------------------------------------------------------------------------
// Create window
// ---------------------------------------------------------------------------
bool Window::create(uint32_t width, uint32_t height)
{
    HINSTANCE hInstance = GetModuleHandle(nullptr);

    // Register window class (once)
    if (!class_registered_) {
        WNDCLASSEXW wc = {};
        wc.cbSize        = sizeof(wc);
        wc.style         = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc   = wndProc;
        wc.hInstance     = hInstance;
        wc.hCursor       = LoadCursor(nullptr, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
        wc.lpszClassName = L"OBSDiscordShareClass";

        if (!RegisterClassExW(&wc)) {
            HLOG_ERROR("RegisterClassEx failed: %lu", GetLastError());
            return false;
        }
        class_registered_ = true;
    }

    // Calculate window size to get desired client area
    RECT rect = { 0, 0, (LONG)width, (LONG)height };
    DWORD style = WS_OVERLAPPEDWINDOW;
    AdjustWindowRect(&rect, style, FALSE);

    // Create the window — title is what Discord sees in the screen share picker
    hwnd_ = CreateWindowExW(
        0,
        L"OBSDiscordShareClass",
        bridge::HELPER_WINDOW_TITLE,  // Window title shown in Discord's picker
        style,
        CW_USEDEFAULT, CW_USEDEFAULT,
        rect.right - rect.left, rect.bottom - rect.top,
        nullptr, nullptr,
        hInstance, this);             // Pass 'this' for WM_NCCREATE

    if (!hwnd_) {
        HLOG_ERROR("CreateWindowEx failed: %lu", GetLastError());
        return false;
    }

    client_width_  = width;
    client_height_ = height;

    ShowWindow(hwnd_, SW_SHOW);
    UpdateWindow(hwnd_);

    HLOG_INFO("Window created: %ux%u client area", width, height);
    return true;
}

// ---------------------------------------------------------------------------
// Destroy window
// ---------------------------------------------------------------------------
void Window::destroy()
{
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
        HLOG_INFO("Window destroyed");
    }
}

// ---------------------------------------------------------------------------
// Process Win32 messages
// ---------------------------------------------------------------------------
bool Window::processMessages()
{
    MSG msg;
    while (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT)
            return false;
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    return true;
}

bool Window::wasResized()
{
    bool r = resized_;
    resized_ = false;
    return r;
}

// ---------------------------------------------------------------------------
// Window procedure (static → instance dispatch)
// ---------------------------------------------------------------------------
LRESULT CALLBACK Window::wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    Window* self = nullptr;

    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCT*>(lp);
        self = static_cast<Window*>(cs->lpCreateParams);
        SetWindowLongPtr(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<Window*>(GetWindowLongPtr(hwnd, GWLP_USERDATA));
    }

    if (self)
        return self->handleMessage(msg, wp, lp);

    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT Window::handleMessage(UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_SIZE:
        client_width_  = LOWORD(lp);
        client_height_ = HIWORD(lp);
        resized_ = true;
        return 0;

    case WM_CLOSE:
        // Post quit — let the app message loop handle shutdown
        PostQuitMessage(0);
        return 0;

    case WM_DESTROY:
        return 0;

    default:
        return DefWindowProcW(hwnd_, msg, wp, lp);
    }
}

} // namespace helper
