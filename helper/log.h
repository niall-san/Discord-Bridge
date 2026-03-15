#pragma once
// ============================================================================
// log.h — Logging for the helper process
// ============================================================================
// Logs to OutputDebugString (visible in VS debugger / DebugView) and
// optionally to a log file. Uses the helper prefix from bridge_config.h.
// ============================================================================

#include <cstdint>

namespace helper {

// Initialize logging (optionally opens a log file)
void logInit();

// Shut down logging (closes log file)
void logShutdown();

// Log a message. Level: 0=DEBUG, 1=INFO, 2=WARNING, 3=ERROR
void logMessage(int level, const char* format, ...);

} // namespace helper

// Convenience macros
#define HLOG_DEBUG(fmt, ...)   helper::logMessage(0, fmt, ##__VA_ARGS__)
#define HLOG_INFO(fmt, ...)    helper::logMessage(1, fmt, ##__VA_ARGS__)
#define HLOG_WARNING(fmt, ...) helper::logMessage(2, fmt, ##__VA_ARGS__)
#define HLOG_ERROR(fmt, ...)   helper::logMessage(3, fmt, ##__VA_ARGS__)
