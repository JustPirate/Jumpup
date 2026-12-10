foreach(_req IN ITEMS jumpup_common jumpup_platform jumpup_platform_desktop
                       jumpup_config jumpup_diag
                       jumpup_net_discover jumpup_health_mon jumpup_bw_meter
                       jumpup_peer_sched jumpup_piece_sched jumpup_recovery_mgr
                       jumpup_verifier jumpup_mptcp jumpup_stats jumpup_ui)
    if(NOT TARGET ${_req})
        message(FATAL_ERROR "${_req} is required for jumpup daemon.")
    endif()
endforeach()

find_package(Threads REQUIRED)

add_executable(jumpup
    "${CMAKE_CURRENT_SOURCE_DIR}/src/app/main.cpp"
)

target_link_libraries(jumpup
    PRIVATE
        jumpup_common
        jumpup_platform
        jumpup_platform_desktop
        jumpup_config
        jumpup_diag
        jumpup_net_discover
        jumpup_health_mon
        jumpup_bw_meter
        jumpup_peer_sched
        jumpup_piece_sched
        jumpup_recovery_mgr
        jumpup_verifier
        jumpup_mptcp
        jumpup_stats
        jumpup_ui
        Threads::Threads
)

if(JUMPUP_HAS_ENGINE)
    if(NOT TARGET jumpup_engine)
        message(FATAL_ERROR "jumpup_engine is required when JUMPUP_HAS_ENGINE=ON.")
    endif()
    target_link_libraries(jumpup PRIVATE jumpup_engine)
    target_compile_definitions(jumpup PRIVATE JUMPUP_HAS_ENGINE=1)
else()
    target_compile_definitions(jumpup PRIVATE JUMPUP_HAS_ENGINE=0)
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    if(NOT TARGET jumpup_steer OR NOT TARGET jumpup_steer_core OR NOT TARGET jumpup_nethelper_client)
        message(FATAL_ERROR "jumpup_steer, jumpup_steer_core, and jumpup_nethelper_client are required for jumpup daemon on Linux.")
    endif()
    target_link_libraries(jumpup
        PRIVATE
            jumpup_steer
            jumpup_steer_core
            jumpup_nethelper_client
    )
    target_link_options(jumpup PRIVATE -Wl,--no-as-needed)
    file(RELATIVE_PATH _rel_libdir "${CMAKE_INSTALL_FULL_BINDIR}" "${CMAKE_INSTALL_FULL_LIBDIR}")
    set_target_properties(jumpup PROPERTIES
        BUILD_RPATH "${CMAKE_BINARY_DIR}"
        INSTALL_RPATH "$ORIGIN/${_rel_libdir}"
    )
endif()

if(WIN32)
    target_compile_definitions(jumpup PRIVATE _WIN32_WINNT=0x0601)
    target_link_libraries(jumpup PRIVATE ws2_32)
endif()

target_compile_features(jumpup PRIVATE cxx_std_20)
if(MSVC)
    target_compile_options(jumpup PRIVATE /W4 /permissive-)
else()
    target_compile_options(jumpup PRIVATE -Wall -Wextra -Wpedantic)
endif()
