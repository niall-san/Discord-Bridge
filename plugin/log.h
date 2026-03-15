#pragma once
// ============================================================================
// log.h — Lightweight logging wrapper for the OBS plugin side
// ============================================================================
// Wraps OBS blog() so all plugin log messages have a consistent prefix.
// Usage:
//   bridge_log(LOG_INFO, "Started bridge at %dx%d", w, h);
//   bridge_log(LOG_WARNING, "IPC disconnected");
// ============================================================================

#include <obs-module.h>

namespace bridge {

// Log with the plugin prefix. level is one of LOG_INFO, LOG_WARNING, LOG_ERROR, LOG_DEBUG.
void bridge_log(int level, const char* format, ...);

} // namespace bridge
