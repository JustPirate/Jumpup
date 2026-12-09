foreach(_req IN ITEMS jumpup_common jumpup_route_core jumpup_route jumpup_platform_core)
    if(NOT TARGET ${_req})
        message(FATAL_ERROR "${_req} is required for jumpup nethelper targets.")
    endif()
endforeach()

find_package(Threads REQUIRED)

# Pure C++20 + libmnl types protocol library (zero libnftables, zero Boost, zero libtorrent).
add_library(jumpup_nethelper_proto STATIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src/nethelper/protocol.cpp"
)
target_link_libraries(jumpup_nethelper_proto
    PUBLIC
        jumpup_common
        jumpup_route_core
)
target_compile_features(jumpup_nethelper_proto PUBLIC cxx_std_20)
target_compile_options(jumpup_nethelper_proto PRIVATE -Wall -Wextra -Wpedantic)
set_target_properties(jumpup_nethelper_proto PROPERTIES POSITION_INDEPENDENT_CODE ON)

# Unprivileged AF_UNIX / pkexec --stdio client (zero libnftables, zero Boost, zero libtorrent).
add_library(jumpup_nethelper_client STATIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src/nethelper/client.cpp"
)
target_link_libraries(jumpup_nethelper_client
    PUBLIC
        jumpup_common
        jumpup_platform_core
        jumpup_nethelper_proto
)
target_compile_definitions(jumpup_nethelper_client
    PRIVATE
        JUMPUP_NETHELPER_INSTALL_PATH="${CMAKE_INSTALL_FULL_LIBEXECDIR}/jumpup/jumpup-nethelper"
)
target_compile_features(jumpup_nethelper_client PUBLIC cxx_std_20)
target_compile_options(jumpup_nethelper_client PRIVATE -Wall -Wextra -Wpedantic)
set_target_properties(jumpup_nethelper_client PROPERTIES POSITION_INDEPENDENT_CODE ON)

# Non-blocking poll() nethelper server (zero libnftables so mock-backend unit tests stay non-GPL/rootless).
add_library(jumpup_nethelper_server STATIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src/nethelper/server.cpp"
)
target_link_libraries(jumpup_nethelper_server
    PUBLIC
        jumpup_common
        jumpup_platform_core
        jumpup_nethelper_proto
        Threads::Threads
)
target_compile_features(jumpup_nethelper_server PUBLIC cxx_std_20)
target_compile_options(jumpup_nethelper_server PRIVATE -Wall -Wextra -Wpedantic)
set_target_properties(jumpup_nethelper_server PROPERTIES POSITION_INDEPENDENT_CODE ON)

# Privileged helper binary isolating RouteManager (libmnl + libnftables) and ip mptcp.
add_executable(jumpup-nethelper
    "${CMAKE_CURRENT_SOURCE_DIR}/src/tools/jumpup_nethelper.cpp"
)
target_link_libraries(jumpup-nethelper
    PRIVATE
        jumpup_nethelper_server
        jumpup_route
        jumpup_common
        Threads::Threads
)
target_compile_features(jumpup-nethelper PRIVATE cxx_std_20)
target_compile_options(jumpup-nethelper PRIVATE -Wall -Wextra -Wpedantic)
set_target_properties(jumpup-nethelper PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
)
