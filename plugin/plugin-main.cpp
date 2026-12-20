// ============================================================================
// plugin-main.cpp — OBS module entry point for Discord Bridge
// ============================================================================
// This is the main entry point loaded by OBS. It registers the dock widget
// and handles module lifecycle (load, post-load, unload).
// ============================================================================

#include <obs-module.h>
#include <obs-frontend-api.h>

#include "bridge-dock.h"
#include "log.h"

// ---- OBS module boilerplate ----
OBS_DECLARE_MODULE()
OBS_MODULE_USE_DEFAULT_LOCALE("discord-bridge", "en-US")

// Global dock widget pointer — lives for the lifetime of the module
static bridge::BridgeDock* g_dock = nullptr;

// Dock ID must be unique across all OBS plugins
static const char* DOCK_ID = "discord-bridge-dock";

// ---------------------------------------------------------------------------
// Frontend event callback — detect OBS shutdown to clean up
// ---------------------------------------------------------------------------
static void onFrontendEvent(enum obs_frontend_event event, void* /*param*/)
{
    if (event == OBS_FRONTEND_EVENT_EXIT) {
        bridge::bridge_log(LOG_INFO, "OBS is shutting down");
        if (g_dock) {
            g_dock->shutdown();
        }
    }
}

// ---------------------------------------------------------------------------
// obs_module_load — called when OBS loads our plugin
// ---------------------------------------------------------------------------
bool obs_module_load()
{
    bridge::bridge_log(LOG_INFO, "Loading Discord Bridge plugin v0.2.1");

    // Create the dock widget
    // Note: We can't register the dock here because OBS frontend may not
    // be fully initialized yet. We use obs_module_post_load() for that.

    return true;
}

// ---------------------------------------------------------------------------
// obs_module_post_load — called after all modules are loaded
// ---------------------------------------------------------------------------
void obs_module_post_load()
{
    bridge::bridge_log(LOG_INFO, "Post-load: registering dock");

    // Create dock widget
    g_dock = new bridge::BridgeDock();

    // Register with OBS frontend
    // obs_frontend_add_dock_by_id: creates a toggleable dock in the Docks menu
    if (!obs_frontend_add_dock_by_id(DOCK_ID, "Discord Bridge", g_dock)) {
        bridge::bridge_log(LOG_ERROR, "Failed to register dock — ID may already be in use");
        delete g_dock;
        g_dock = nullptr;
        return;
    }

    // Register for frontend events (to catch OBS shutdown)
    obs_frontend_add_event_callback(onFrontendEvent, nullptr);

    // Initialize the dock (load settings, populate lists)
    g_dock->initialize();

    bridge::bridge_log(LOG_INFO, "Discord Bridge dock registered successfully");
}

// ---------------------------------------------------------------------------
// obs_module_unload — called when OBS unloads our plugin
// ---------------------------------------------------------------------------
void obs_module_unload()
{
    bridge::bridge_log(LOG_INFO, "Unloading Discord Bridge plugin");

    obs_frontend_remove_event_callback(onFrontendEvent, nullptr);

    if (g_dock) {
        g_dock->shutdown();
        // OBS owns the dock widget after obs_frontend_add_dock_by_id,
        // but we should remove it cleanly.
        obs_frontend_remove_dock(DOCK_ID);
        g_dock = nullptr;
    }

    bridge::bridge_log(LOG_INFO, "Discord Bridge plugin unloaded");
}
