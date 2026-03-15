# =============================================================================
# Findobs-frontend-api.cmake — Locate the OBS frontend API library
# =============================================================================
# The frontend API provides dock registration, scene access, and event hooks.
#
# Searches for:
#   <prefix>/include/obs/obs-frontend-api.h
#   <prefix>/lib/obs-frontend-api.lib
#
# Defines:
#   obs-frontend-api_FOUND
#   obs-frontend-api::obs-frontend-api  — Imported target
# =============================================================================

if(TARGET obs-frontend-api::obs-frontend-api)
    set(obs-frontend-api_FOUND TRUE)
    return()
endif()

# Search for header
find_path(OBS_FRONTEND_API_INCLUDE_DIR
    NAMES obs-frontend-api.h
    PATH_SUFFIXES
        include/obs
        include
        obs/include
)

# Search for import library
find_library(OBS_FRONTEND_API_LIB
    NAMES obs-frontend-api
    PATH_SUFFIXES
        lib
        lib/64bit
        lib64
        bin/64bit
)

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(obs-frontend-api
    REQUIRED_VARS OBS_FRONTEND_API_LIB OBS_FRONTEND_API_INCLUDE_DIR
)

if(obs-frontend-api_FOUND AND NOT TARGET obs-frontend-api::obs-frontend-api)
    add_library(obs-frontend-api::obs-frontend-api UNKNOWN IMPORTED)
    set_target_properties(obs-frontend-api::obs-frontend-api PROPERTIES
        IMPORTED_LOCATION "${OBS_FRONTEND_API_LIB}"
        INTERFACE_INCLUDE_DIRECTORIES "${OBS_FRONTEND_API_INCLUDE_DIR}"
    )
endif()

mark_as_advanced(OBS_FRONTEND_API_INCLUDE_DIR OBS_FRONTEND_API_LIB)
