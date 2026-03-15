// ============================================================================
// log.cpp — Plugin logging implementation
// ============================================================================

#include "log.h"
#include "bridge_config.h"
#include <cstdarg>
#include <cstdio>

namespace bridge {

void bridge_log(int level, const char* format, ...)
{
    // Prepend our prefix to the format string
    char buf[1024];
    va_list args;
    va_start(args, format);
    vsnprintf(buf, sizeof(buf), format, args);
    va_end(args);

    blog(level, "%s%s", LOG_PREFIX_PLUGIN, buf);
}

} // namespace bridge
