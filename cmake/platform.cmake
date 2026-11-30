find_package(Threads REQUIRED)

add_library(jumpup_platform_core STATIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/common/types.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/common/platform_dispatch.cpp"
)
add_library(jumpup_pal_core ALIAS jumpup_platform_core)

target_link_libraries(jumpup_platform_core
    PUBLIC
        jumpup_common
        Threads::Threads
)
target_compile_features(jumpup_platform_core PUBLIC cxx_std_20)
set_target_properties(jumpup_platform_core PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(MSVC)
    target_compile_options(jumpup_platform_core PRIVATE /W4 /permissive-)
else()
    target_compile_options(jumpup_platform_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    if(NOT MNL_FOUND OR NOT TARGET PkgConfig::MNL)
        message(FATAL_ERROR "libmnl is required for jumpup_platform_core on Linux. Install Arch package 'libmnl'.")
    endif()
    if(NOT TARGET jumpup_route_core)
        message(FATAL_ERROR "jumpup_route_core is required for jumpup_platform_core on Linux.")
    endif()

    target_sources(jumpup_platform_core PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/linux/net_discovery.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/linux/bw_counters.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/linux/probe_transport.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/linux/socket_binder.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/linux/route_controller.cpp"
    )
    # ZERO libnftables (GPL-2.0-only) linkage in jumpup_platform_core!
    target_link_libraries(jumpup_platform_core
        PRIVATE
            PkgConfig::MNL
            jumpup_route_core
    )

    if(NOT TARGET jumpup_route)
        message(FATAL_ERROR "jumpup_route is required for jumpup_platform_linux_fw on Linux.")
    endif()

    # GPL-2.0-only boundary: isolates libnftables linkage via jumpup_route.
    add_library(jumpup_platform_linux_fw STATIC
        "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/linux/linux_backend_factory.cpp"
    )
    target_link_libraries(jumpup_platform_linux_fw
        PUBLIC
            jumpup_platform_core
        PRIVATE
            jumpup_route
    )
    target_compile_features(jumpup_platform_linux_fw PUBLIC cxx_std_20)
    target_compile_options(jumpup_platform_linux_fw PRIVATE -Wall -Wextra -Wpedantic)
    set_target_properties(jumpup_platform_linux_fw PROPERTIES POSITION_INDEPENDENT_CODE ON)
elseif(WIN32)
    target_sources(jumpup_platform_core PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/windows/win_common.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/windows/win_net_discovery.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/windows/win_bw_counters.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/windows/win_probe_transport.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/windows/win_socket_binder.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/windows/win_route_controller.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/windows/win_antileak_controller.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/windows/win_backend_factory.cpp"
    )
    target_compile_definitions(jumpup_platform_core
        PRIVATE
            _WIN32_WINNT=0x0601
            WIN32_LEAN_AND_MEAN
            NOMINMAX
    )
    target_link_libraries(jumpup_platform_core
        PRIVATE
            ws2_32
            iphlpapi
            fwpuclnt
            rpcrt4
    )
elseif(APPLE)
    find_library(COREFOUNDATION_FRAMEWORK CoreFoundation REQUIRED)
    find_library(SYSTEMCONFIGURATION_FRAMEWORK SystemConfiguration REQUIRED)

    target_sources(jumpup_platform_core PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/macos/mac_common.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/macos/mac_net_discovery.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/macos/mac_bw_counters.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/macos/mac_probe_transport.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/macos/mac_socket_binder.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/macos/mac_route_controller.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/macos/mac_antileak_controller.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/macos/mac_backend_factory.cpp"
    )
    target_link_libraries(jumpup_platform_core
        PRIVATE
            "${COREFOUNDATION_FRAMEWORK}"
            "${SYSTEMCONFIGURATION_FRAMEWORK}"
    )
endif()

add_library(jumpup_platform INTERFACE)
target_link_libraries(jumpup_platform INTERFACE jumpup_platform_core)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_libraries(jumpup_platform INTERFACE jumpup_platform_linux_fw)
endif()
