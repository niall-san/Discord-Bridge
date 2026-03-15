# =============================================================================
# FindLibObs.cmake — Locate the OBS Studio SDK (libobs)
# =============================================================================
# This module finds the OBS libobs library and headers.
#
# It searches CMAKE_PREFIX_PATH for an OBS install directory structure:
#   <prefix>/include/obs/       — headers (obs.h, obs-module.h, etc.)
#   <prefix>/lib/               — import libraries (obs.lib)
#   <prefix>/bin/64bit/         — runtime DLLs
#
# Or for the OBS SDK zip layout:
#   <prefix>/include/           — headers
#   <prefix>/lib/               — import libraries
#
# Defines:
#   libobs_FOUND         — TRUE if found
#   libobs::libobs       — Imported target
# =============================================================================

if(TARGET libobs::libobs)
    set(libobs_FOUND TRUE)
    return()
endif()

# Search for headers
find_path(LIBOBS_INCLUDE_DIR
    NAMES obs.h obs-module.h
    PATH_SUFFIXES
        include/obs
        include
        obs/include
)

# Search for import library
find_library(LIBOBS_LIB
    NAMES obs libobs
    PATH_SUFFIXES
        lib
        lib/64bit
        lib64
        bin/64bit
)

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(libobs
    REQUIRED_VARS LIBOBS_LIB LIBOBS_INCLUDE_DIR
)

if(libobs_FOUND AND NOT TARGET libobs::libobs)
    add_library(libobs::libobs UNKNOWN IMPORTED)
    set_target_properties(libobs::libobs PROPERTIES
        IMPORTED_LOCATION "${LIBOBS_LIB}"
        INTERFACE_INCLUDE_DIRECTORIES "${LIBOBS_INCLUDE_DIR}"
    )
    # Also expose the parent include dir so #include <obs-module.h> works
    get_filename_component(_obs_parent "${LIBOBS_INCLUDE_DIR}" DIRECTORY)
    set_property(TARGET libobs::libobs APPEND PROPERTY
        INTERFACE_INCLUDE_DIRECTORIES "${_obs_parent}")
endif()

mark_as_advanced(LIBOBS_INCLUDE_DIR LIBOBS_LIB)
