if(NOT TARGET jumpup_common)
    message(FATAL_ERROR "jumpup_common is required for jumpup_net_discover.")
endif()
if(NOT TARGET jumpup_platform_core)
    message(FATAL_ERROR "jumpup_platform_core is required for jumpup_net_discover.")
endif()
if(NOT TARGET jumpup_config)
    message(FATAL_ERROR "jumpup_config is required for jumpup_net_discover.")
endif()
if(NOT TARGET jumpup_diag)
    message(FATAL_ERROR "jumpup_diag is required for jumpup_net_discover.")
endif()

add_library(jumpup_net_discover STATIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src/net_discover/types.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/net_discover/net_discover.cpp"
)

# Strictly isolate GPL-2.0 libnftables and Boost: link ONLY core non-GPL/non-Boost libs.
target_link_libraries(jumpup_net_discover
    PUBLIC
        jumpup_common
        jumpup_platform_core
        jumpup_config
        jumpup_diag
)

target_compile_features(jumpup_net_discover PUBLIC cxx_std_20)
set_target_properties(jumpup_net_discover PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(MSVC)
    target_compile_options(jumpup_net_discover PRIVATE /W4 /permissive-)
else()
    target_compile_options(jumpup_net_discover PRIVATE -Wall -Wextra -Wpedantic)
endif()
