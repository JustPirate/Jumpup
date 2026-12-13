if(JUMPUP_HAS_ENGINE)
    foreach(_req IN ITEMS jumpup_common jumpup_platform_core jumpup_config jumpup_diag
                           jumpup_net_discover jumpup_health_mon jumpup_bw_meter
                           jumpup_peer_sched jumpup_piece_sched_lt jumpup_recovery_mgr
                           jumpup_verifier_lt jumpup_stats)
        if(NOT TARGET ${_req})
            message(FATAL_ERROR "${_req} is required for jumpup_engine.")
        endif()
    endforeach()

    if(NOT TARGET LibtorrentRasterbar::torrent-rasterbar)
        message(FATAL_ERROR "LibtorrentRasterbar::torrent-rasterbar is required for jumpup_engine.")
    endif()

    add_library(jumpup_engine STATIC
        "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/engine.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/session_plugin.cpp"
    )

    # Strictly isolate GPL-2.0 libnftables, jumpup_route, and jumpup_platform_linux_fw.
    target_link_libraries(jumpup_engine
        PUBLIC
            jumpup_common
            jumpup_platform_core
            jumpup_config
            jumpup_diag
            jumpup_net_discover
            jumpup_health_mon
            jumpup_bw_meter
            jumpup_peer_sched
            jumpup_piece_sched_lt
            jumpup_recovery_mgr
            jumpup_verifier_lt
            jumpup_stats
            LibtorrentRasterbar::torrent-rasterbar
    )

    if(TARGET jumpup_steer_core)
        target_link_libraries(jumpup_engine PUBLIC jumpup_steer_core)
        target_compile_definitions(jumpup_engine PUBLIC JUMPUP_HAS_LINUX_STEER=1)
    endif()

    if(WIN32)
        target_compile_definitions(jumpup_engine PRIVATE
            _WIN32_WINNT=0x0601
            WIN32_LEAN_AND_MEAN
            NOMINMAX
        )
        target_link_libraries(jumpup_engine PRIVATE
            ws2_32
            iphlpapi
        )
    endif()

    target_compile_features(jumpup_engine PUBLIC cxx_std_20)
    set_target_properties(jumpup_engine PROPERTIES POSITION_INDEPENDENT_CODE ON)

    if(MSVC)
        target_compile_options(jumpup_engine PRIVATE /W4 /permissive-)
    else()
        target_compile_options(jumpup_engine PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endif()
