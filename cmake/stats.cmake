foreach(_req IN ITEMS jumpup_common jumpup_platform_core jumpup_config jumpup_diag
                       jumpup_net_discover jumpup_health_mon jumpup_bw_meter
                       jumpup_peer_sched jumpup_piece_sched jumpup_recovery_mgr
                       jumpup_verifier)
    if(NOT TARGET ${_req})
        message(FATAL_ERROR "${_req} is required for jumpup_stats.")
    endif()
endforeach()

add_library(jumpup_stats STATIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src/stats/stats.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/stats/json.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/stats/websocket.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/stats/telemetry_stream.cpp"
)

# Strictly isolate GPL-2.0 libnftables, Boost, and libtorrent from jumpup_stats.
target_link_libraries(jumpup_stats
    PUBLIC
        jumpup_common
        jumpup_platform_core
        jumpup_config
        jumpup_diag
        jumpup_net_discover
        jumpup_health_mon
        jumpup_bw_meter
        jumpup_peer_sched
        jumpup_piece_sched
        jumpup_recovery_mgr
        jumpup_verifier
)

if(WIN32)
    target_compile_definitions(jumpup_stats PRIVATE _WIN32_WINNT=0x0601)
    target_link_libraries(jumpup_stats PRIVATE ws2_32)
endif()

target_compile_features(jumpup_stats PUBLIC cxx_std_20)
set_target_properties(jumpup_stats PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(MSVC)
    target_compile_options(jumpup_stats PRIVATE /W4 /permissive-)
else()
    target_compile_options(jumpup_stats PRIVATE -Wall -Wextra -Wpedantic)
endif()
