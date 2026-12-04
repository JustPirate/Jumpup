find_package(tomlplusplus CONFIG QUIET)
if(NOT TARGET tomlplusplus::tomlplusplus)
    if(NOT DEFINED PkgConfig_FOUND)
        find_package(PkgConfig QUIET)
    endif()
    if(PkgConfig_FOUND)
        pkg_check_modules(PC_TOMLPLUSPLUS QUIET IMPORTED_TARGET GLOBAL tomlplusplus)
        if(PC_TOMLPLUSPLUS_FOUND AND TARGET PkgConfig::PC_TOMLPLUSPLUS)
            add_library(tomlplusplus::tomlplusplus ALIAS PkgConfig::PC_TOMLPLUSPLUS)
        endif()
    endif()
endif()

if(NOT TARGET tomlplusplus::tomlplusplus)
    message(FATAL_ERROR "tomlplusplus is required for jumpup_config. Install 'tomlplusplus' (pacman, vcpkg, MSYS2, or Homebrew).")
endif()

add_library(jumpup_config STATIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src/config/config.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/config/config_manager.cpp"
)

target_link_libraries(jumpup_config
    PUBLIC
        jumpup_common
    PRIVATE
        tomlplusplus::tomlplusplus
)

target_compile_features(jumpup_config PUBLIC cxx_std_20)
set_target_properties(jumpup_config PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(MSVC)
    target_compile_options(jumpup_config PRIVATE /W4 /permissive-)
else()
    target_compile_options(jumpup_config PRIVATE -Wall -Wextra -Wpedantic)
endif()
