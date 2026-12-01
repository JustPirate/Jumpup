if(NOT TARGET jumpup_common)
    message(FATAL_ERROR "jumpup_common is required for jumpup_recovery_mgr.")
endif()
if(NOT TARGET jumpup_config)
    message(FATAL_ERROR "jumpup_config is required for jumpup_recovery_mgr.")
endif()
if(NOT TARGET jumpup_net_discover)
    message(FATAL_ERROR "jumpup_net_discover is required for jumpup_recovery_mgr.")
endif()
if(NOT TARGET jumpup_health_mon)
    message(FATAL_ERROR "jumpup_health_mon is required for jumpup_recovery_mgr.")
endif()
if(NOT TARGET jumpup_bw_meter)
    message(FATAL_ERROR "jumpup_bw_meter is required for jumpup_recovery_mgr.")
endif()
if(NOT TARGET jumpup_diag)
    message(FATAL_ERROR "jumpup_diag is required for jumpup_recovery_mgr.")
endif()

add_library(jumpup_recovery_mgr STATIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src/recovery_mgr/recovery_mgr.cpp"
)

# Strictly isolate GPL-2.0 libnftables, Boost, and libtorrent from recovery_mgr.
target_link_libraries(jumpup_recovery_mgr
    PUBLIC
        jumpup_common
        jumpup_config
        jumpup_net_discover
        jumpup_health_mon
        jumpup_bw_meter
        jumpup_diag
)

target_compile_features(jumpup_recovery_mgr PUBLIC cxx_std_20)
set_target_properties(jumpup_recovery_mgr PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(MSVC)
    target_compile_options(jumpup_recovery_mgr PRIVATE /W4 /permissive-)
else()
    target_compile_options(jumpup_recovery_mgr PRIVATE -Wall -Wextra -Wpedantic)
endif()
