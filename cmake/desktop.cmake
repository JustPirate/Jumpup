find_package(Threads REQUIRED)

add_library(jumpup_platform_desktop STATIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/common/desktop_notifier_common.cpp"
)

target_link_libraries(jumpup_platform_desktop
    PUBLIC
        jumpup_common
        Threads::Threads
)

set(_jumpup_desktop_have_systemd 0)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_sources(jumpup_platform_desktop
        PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/linux/desktop_notifier.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/linux/tray_sni.cpp"
    )

    if(NOT DEFINED JUMPUP_ENABLE_SYSTEMD OR JUMPUP_ENABLE_SYSTEMD)
        if(NOT TARGET PkgConfig::SYSTEMD AND PkgConfig_FOUND)
            pkg_check_modules(SYSTEMD QUIET IMPORTED_TARGET GLOBAL libsystemd)
        endif()
        if(TARGET PkgConfig::SYSTEMD)
            # LGPL-2.1-or-later sd-bus ONLY (zero libappindicator3 GPL-3.0, zero libnftables GPL-2.0).
            target_link_libraries(jumpup_platform_desktop PRIVATE PkgConfig::SYSTEMD)
            set(_jumpup_desktop_have_systemd 1)
        endif()
    endif()
else()
    target_sources(jumpup_platform_desktop
        PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/common/desktop_tray_common.cpp"
    )
endif()

target_compile_definitions(jumpup_platform_desktop
    PRIVATE
        JUMPUP_HAVE_SYSTEMD=${_jumpup_desktop_have_systemd}
)

target_compile_features(jumpup_platform_desktop PUBLIC cxx_std_20)
set_target_properties(jumpup_platform_desktop PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(MSVC)
    target_compile_options(jumpup_platform_desktop PRIVATE /W4 /permissive-)
else()
    target_compile_options(jumpup_platform_desktop PRIVATE -Wall -Wextra -Wpedantic)
endif()
