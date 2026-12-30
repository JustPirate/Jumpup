find_package(tomlplusplus CONFIG QUIET)
set(_jumpup_toml_target "")
if(TARGET tomlplusplus::tomlplusplus)
    set(_jumpup_toml_target tomlplusplus::tomlplusplus)
    set(_jumpup_toml_broken FALSE)
    get_target_property(_toml_type tomlplusplus::tomlplusplus TYPE)
    if(NOT _toml_type STREQUAL "INTERFACE_LIBRARY")
        foreach(_toml_prop IN ITEMS
            IMPORTED_IMPLIB
            IMPORTED_IMPLIB_RELEASE
            IMPORTED_IMPLIB_RELWITHDEBINFO
            IMPORTED_IMPLIB_DEBUG
            IMPORTED_IMPLIB_MINSIZEREL
            IMPORTED_LOCATION
            IMPORTED_LOCATION_RELEASE
            IMPORTED_LOCATION_RELWITHDEBINFO
            IMPORTED_LOCATION_DEBUG
            IMPORTED_LOCATION_MINSIZEREL
        )
            get_target_property(_toml_path tomlplusplus::tomlplusplus "${_toml_prop}")
            if(_toml_path AND NOT EXISTS "${_toml_path}")
                set(_jumpup_toml_broken TRUE)
                break()
            endif()
        endforeach()
    endif()
endif()

if(NOT _jumpup_toml_target OR _jumpup_toml_broken)
    if(NOT DEFINED PkgConfig_FOUND)
        find_package(PkgConfig QUIET)
    endif()
    if(PkgConfig_FOUND)
        pkg_check_modules(PC_TOMLPLUSPLUS QUIET IMPORTED_TARGET GLOBAL tomlplusplus)
        if(PC_TOMLPLUSPLUS_FOUND AND TARGET PkgConfig::PC_TOMLPLUSPLUS)
            if(NOT TARGET tomlplusplus::tomlplusplus)
                add_library(tomlplusplus::tomlplusplus ALIAS PkgConfig::PC_TOMLPLUSPLUS)
                set(_jumpup_toml_target tomlplusplus::tomlplusplus)
            else()
                # Broken upstream CMake config (e.g., MSYS2 tomlplusplus 3.5.3-1 bin/*.dll.a);
                # link the valid PkgConfig imported target directly.
                set(_jumpup_toml_target PkgConfig::PC_TOMLPLUSPLUS)
            endif()
        endif()
    endif()
endif()

if(NOT _jumpup_toml_target)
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
        ${_jumpup_toml_target}
)

target_compile_features(jumpup_config PUBLIC cxx_std_20)
set_target_properties(jumpup_config PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(MSVC)
    target_compile_options(jumpup_config PRIVATE /W4 /permissive-)
else()
    target_compile_options(jumpup_config PRIVATE -Wall -Wextra -Wpedantic)
endif()
