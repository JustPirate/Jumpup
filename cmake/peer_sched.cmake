if(NOT TARGET jumpup_common)
    message(FATAL_ERROR "jumpup_common is required for jumpup_peer_sched.")
endif()
if(NOT TARGET jumpup_config)
    message(FATAL_ERROR "jumpup_config is required for jumpup_peer_sched.")
endif()
if(NOT TARGET jumpup_platform_core)
    message(FATAL_ERROR "jumpup_platform_core is required for jumpup_peer_sched.")
endif()
if(NOT TARGET jumpup_net_discover)
    message(FATAL_ERROR "jumpup_net_discover is required for jumpup_peer_sched.")
endif()
if(NOT TARGET jumpup_health_mon)
    message(FATAL_ERROR "jumpup_health_mon is required for jumpup_peer_sched.")
endif()
if(NOT TARGET jumpup_bw_meter)
    message(FATAL_ERROR "jumpup_bw_meter is required for jumpup_peer_sched.")
endif()
if(NOT TARGET jumpup_diag)
    message(FATAL_ERROR "jumpup_diag is required for jumpup_peer_sched.")
endif()

add_library(jumpup_peer_sched STATIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src/peer_sched/peer_sched.cpp"
)

# Strictly isolate GPL-2.0 libnftables and Boost: link ONLY core non-GPL/non-Boost libs.
target_link_libraries(jumpup_peer_sched
    PUBLIC
        jumpup_common
        jumpup_config
        jumpup_platform_core
        jumpup_net_discover
        jumpup_health_mon
        jumpup_bw_meter
        jumpup_diag
)

if(TARGET jumpup_steer_core)
    target_link_libraries(jumpup_peer_sched
        PUBLIC
            jumpup_steer_core
    )
endif()

target_compile_features(jumpup_peer_sched PUBLIC cxx_std_20)
set_target_properties(jumpup_peer_sched PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(MSVC)
    target_compile_options(jumpup_peer_sched PRIVATE /W4 /permissive-)
else()
    target_compile_options(jumpup_peer_sched PRIVATE -Wall -Wextra -Wpedantic)
endif()
