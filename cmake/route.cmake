if(NOT MNL_FOUND OR NOT TARGET PkgConfig::MNL)
    message(FATAL_ERROR "libmnl is required for jumpup_route. Install Arch package 'libmnl'.")
endif()

if(NOT NFTABLES_FOUND OR NOT TARGET PkgConfig::NFTABLES)
    message(FATAL_ERROR "libnftables is required for jumpup_route. Install Arch package 'nftables'.")
endif()

# Pure C++20 + libmnl (LGPL-2.1) route core; zero libnftables (GPL-2.0-only)
# linkage so unit tests and non-GPL consumers stay isolated.
add_library(jumpup_route_core STATIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src/route/types.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/route/netlink_codec.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/route/nftables_builder.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/route/route_manager.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/route/cli.cpp"
)
target_link_libraries(jumpup_route_core
    PUBLIC
        jumpup_common
        PkgConfig::MNL
)
target_compile_features(jumpup_route_core PUBLIC cxx_std_20)
target_compile_options(jumpup_route_core PRIVATE -Wall -Wextra -Wpedantic)

# Full Linux backend linking libmnl + libnftables (GPL-2.0-only boundary).
add_library(jumpup_route STATIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src/route/mnl_netlink_client.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/route/libnftables_client.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/route/proc_sysctl_client.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/route/linux_factory.cpp"
)
target_link_libraries(jumpup_route
    PUBLIC
        jumpup_route_core
        PkgConfig::MNL
        PkgConfig::NFTABLES
)
target_compile_features(jumpup_route PUBLIC cxx_std_20)
target_compile_options(jumpup_route PRIVATE -Wall -Wextra -Wpedantic)

add_executable(jumpup_route_cli
    "${CMAKE_CURRENT_SOURCE_DIR}/src/tools/jumpup_route_cli.cpp"
)
target_link_libraries(jumpup_route_cli
    PRIVATE
        jumpup_route
)
target_compile_features(jumpup_route_cli PRIVATE cxx_std_20)
target_compile_options(jumpup_route_cli PRIVATE -Wall -Wextra -Wpedantic)
set_target_properties(jumpup_route_cli PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
)
