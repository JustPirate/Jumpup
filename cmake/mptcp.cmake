foreach(_req IN ITEMS jumpup_common jumpup_config jumpup_diag jumpup_net_discover
                       jumpup_health_mon jumpup_platform_core)
    if(NOT TARGET ${_req})
        message(FATAL_ERROR "${_req} is required for jumpup_mptcp.")
    endif()
endforeach()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT TARGET jumpup_route_core)
    message(FATAL_ERROR "jumpup_route_core is required for jumpup_mptcp on Linux.")
endif()

find_package(Threads REQUIRED)

add_library(jumpup_mptcp STATIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mptcp/mptcp.cpp"
)

# Strictly isolate GPL-2.0 libnftables/libnftnl, Boost, and libtorrent from jumpup_mptcp.
target_link_libraries(jumpup_mptcp
    PUBLIC
        jumpup_common
        jumpup_config
        jumpup_diag
        jumpup_net_discover
        jumpup_health_mon
        jumpup_platform_core
        Threads::Threads
)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_libraries(jumpup_mptcp PRIVATE jumpup_route_core)
endif()

if(WIN32)
    target_compile_definitions(jumpup_mptcp PRIVATE _WIN32_WINNT=0x0601)
    target_link_libraries(jumpup_mptcp PRIVATE ws2_32)
endif()

target_compile_features(jumpup_mptcp PUBLIC cxx_std_20)
set_target_properties(jumpup_mptcp PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(MSVC)
    target_compile_options(jumpup_mptcp PRIVATE /W4 /permissive-)
else()
    target_compile_options(jumpup_mptcp PRIVATE -Wall -Wextra -Wpedantic)
endif()
