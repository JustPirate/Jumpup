cmake_minimum_required(VERSION 3.22)
if(POLICY CMP0167)
    cmake_policy(SET CMP0167 NEW)
endif()

project(jumpup VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(JUMPUP_ENABLE_ENGINE "Enable libtorrent-rasterbar engine components" ON)
option(JUMPUP_BUILD_TESTS "Build JumpUp unit tests" ON)
option(JUMPUP_ENABLE_SANITIZERS "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)

if(MSVC)
    add_compile_options(/W4 /permissive-)
else()
    add_compile_options(-Wall -Wextra -Wpedantic)
endif()

if(JUMPUP_ENABLE_SANITIZERS)
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
endif()

find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
    pkg_check_modules(MNL QUIET IMPORTED_TARGET GLOBAL libmnl)
    pkg_check_modules(NFTABLES QUIET IMPORTED_TARGET GLOBAL libnftables)
    pkg_check_modules(NFTNL QUIET IMPORTED_TARGET GLOBAL libnftnl)
    message(STATUS "JumpUp Netlink/Firewall packages: libmnl=${MNL_FOUND}, libnftables=${NFTABLES_FOUND}, libnftnl=${NFTNL_FOUND}")
else()
    message(STATUS "PkgConfig not found; skipping optional Netlink/nftables discovery in Phase 0")
endif()

set(JUMPUP_HAS_ENGINE OFF)
if(JUMPUP_ENABLE_ENGINE)
    if(DEFINED BOOST_INCLUDEDIR AND (NOT EXISTS "${BOOST_INCLUDEDIR}/boost/config.hpp" OR NOT EXISTS "${BOOST_INCLUDEDIR}/boost/version.hpp"))
        message(FATAL_ERROR "Boost headers not found at BOOST_INCLUDEDIR='${BOOST_INCLUDEDIR}'. Install Arch package 'boost' or configure with -DJUMPUP_ENABLE_ENGINE=OFF.")
    endif()

    find_package(Boost QUIET)
    if(NOT Boost_FOUND)
        message(FATAL_ERROR "Boost is required when JUMPUP_ENABLE_ENGINE=ON, but Boost was not found. Install Arch package 'boost' or configure with -DJUMPUP_ENABLE_ENGINE=OFF.")
    endif()

    find_package(LibtorrentRasterbar CONFIG QUIET)
    if(NOT TARGET LibtorrentRasterbar::torrent-rasterbar)
        if(PkgConfig_FOUND)
            pkg_check_modules(PC_LIBTORRENT_RASTERBAR QUIET IMPORTED_TARGET GLOBAL libtorrent-rasterbar)
            if(PC_LIBTORRENT_RASTERBAR_FOUND AND TARGET PkgConfig::PC_LIBTORRENT_RASTERBAR)
                add_library(LibtorrentRasterbar::torrent-rasterbar ALIAS PkgConfig::PC_LIBTORRENT_RASTERBAR)
                set(LibtorrentRasterbar_FOUND TRUE)
            endif()
        endif()
    endif()
    if(NOT LibtorrentRasterbar_FOUND OR NOT TARGET LibtorrentRasterbar::torrent-rasterbar)
        message(FATAL_ERROR "LibtorrentRasterbar (with Boost) is required when JUMPUP_ENABLE_ENGINE=ON, but LibtorrentRasterbar::torrent-rasterbar was not found. Install 'libtorrent-rasterbar' and 'boost', or configure with -DJUMPUP_ENABLE_ENGINE=OFF.")
    endif()

    set(JUMPUP_HAS_ENGINE ON)
    message(STATUS "Boost and LibtorrentRasterbar found; JUMPUP_HAS_ENGINE=ON")
else()
    message(STATUS "JUMPUP_ENABLE_ENGINE=OFF; building non-engine targets without Boost")
endif()

add_library(jumpup_common STATIC
    src/common/types.cpp
)
target_include_directories(jumpup_common
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
)
target_compile_features(jumpup_common PUBLIC cxx_std_20)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/route.cmake" OPTIONAL)
    include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/steer.cmake" OPTIONAL)
endif()
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/platform.cmake" OPTIONAL)
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/config.cmake" OPTIONAL)
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/diag.cmake" OPTIONAL)
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/net_discover.cmake" OPTIONAL)
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/health_mon.cmake" OPTIONAL)
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/bw_meter.cmake" OPTIONAL)
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/phase2_tools.cmake" OPTIONAL)

if(JUMPUP_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests/unit)
endif()
