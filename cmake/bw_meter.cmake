if(NOT TARGET jumpup_common)
    message(FATAL_ERROR "jumpup_common is required for jumpup_bw_meter.")
endif()
if(NOT TARGET jumpup_platform_core)
    message(FATAL_ERROR "jumpup_platform_core is required for jumpup_bw_meter.")
endif()
if(NOT TARGET jumpup_config)
    message(FATAL_ERROR "jumpup_config is required for jumpup_bw_meter.")
endif()
if(NOT TARGET jumpup_diag)
    message(FATAL_ERROR "jumpup_diag is required for jumpup_bw_meter.")
endif()

add_library(jumpup_bw_meter STATIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src/bw_meter/types.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/bw_meter/bw_meter.cpp"
)

# Strictly isolate GPL-2.0 libnftables and Boost: link ONLY core non-GPL/non-Boost libs.
target_link_libraries(jumpup_bw_meter
    PUBLIC
        jumpup_common
        jumpup_platform_core
        jumpup_config
        jumpup_diag
)

target_compile_features(jumpup_bw_meter PUBLIC cxx_std_20)
set_target_properties(jumpup_bw_meter PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(MSVC)
    target_compile_options(jumpup_bw_meter PRIVATE /W4 /permissive-)
else()
    target_compile_options(jumpup_bw_meter PRIVATE -Wall -Wextra -Wpedantic)
endif()
