# =============================================================================
# ObsPluginHelpers.cmake — Helper functions for OBS plugin targets
# =============================================================================

# install_obs_plugin(target)
# Sets up install rules to copy the plugin DLL into the OBS plugin directory.
function(install_obs_plugin target)
    # Default install to a local output directory for easy testing
    install(TARGETS ${target}
        LIBRARY DESTINATION obs-plugins/64bit
        RUNTIME DESTINATION obs-plugins/64bit
    )
endfunction()

# install_obs_helper(target)
# Sets up install rules for the helper executable.
function(install_obs_helper target)
    install(TARGETS ${target}
        RUNTIME DESTINATION obs-plugins/64bit
    )
endfunction()
