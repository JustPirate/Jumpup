if(TARGET jumpup_net_discover AND TARGET jumpup_health_mon AND TARGET jumpup_bw_meter)
    add_executable(jumpup_phase2_probe
        "${CMAKE_CURRENT_SOURCE_DIR}/src/tools/jumpup_phase2_probe.cpp"
    )

    # Strictly isolate GPL-2.0 libnftables and Boost: link ONLY Phase 2 + core libs.
    target_link_libraries(jumpup_phase2_probe
        PRIVATE
            jumpup_net_discover
            jumpup_health_mon
            jumpup_bw_meter
    )

    target_compile_features(jumpup_phase2_probe PRIVATE cxx_std_20)
    set_target_properties(jumpup_phase2_probe PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    )

    if(MSVC)
        target_compile_options(jumpup_phase2_probe PRIVATE /W4 /permissive-)
    else()
        target_compile_options(jumpup_phase2_probe PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endif()
