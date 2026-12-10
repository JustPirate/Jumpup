option(JUMPUP_ENABLE_SYSTEMD "Enable systemd sd-journal logging sink on Linux" ON)

add_library(jumpup_diag STATIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src/diag/logger.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/diag/alerts.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/diag/diagnostics.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/diag/error_formatter.cpp"
)

# Strictly isolate GPL-2.0 libnftables and Boost: link ONLY jumpup_common + jumpup_platform_core.
target_link_libraries(jumpup_diag
    PUBLIC
        jumpup_common
        jumpup_platform_core
)

set(_jumpup_have_systemd 0)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND JUMPUP_ENABLE_SYSTEMD AND PkgConfig_FOUND)
    pkg_check_modules(SYSTEMD QUIET IMPORTED_TARGET GLOBAL libsystemd)
    if(SYSTEMD_FOUND AND TARGET PkgConfig::SYSTEMD)
        target_link_libraries(jumpup_diag PRIVATE PkgConfig::SYSTEMD)
        set(_jumpup_have_systemd 1)
    endif()
endif()

target_compile_definitions(jumpup_diag
    PRIVATE
        JUMPUP_HAVE_SYSTEMD=${_jumpup_have_systemd}
)

target_compile_features(jumpup_diag PUBLIC cxx_std_20)
set_target_properties(jumpup_diag PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(MSVC)
    target_compile_options(jumpup_diag PRIVATE /W4 /permissive-)
else()
    target_compile_options(jumpup_diag PRIVATE -Wall -Wextra -Wpedantic)
endif()
