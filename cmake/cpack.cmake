set(CPACK_PACKAGE_NAME "jumpup")
if(NOT DEFINED CPACK_PACKAGE_VERSION OR CPACK_PACKAGE_VERSION STREQUAL "")
    set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
endif()
set(CPACK_PACKAGE_VENDOR "JumpUp")
set(CPACK_PACKAGE_CONTACT "JumpUp Maintainers <https://github.com/JustPirate/Jumpup>")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Multi-WAN BitTorrent client for Linux")
set(CPACK_PACKAGE_HOMEPAGE_URL "https://github.com/JustPirate/Jumpup")
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE")
set(CPACK_RESOURCE_FILE_README "${CMAKE_CURRENT_SOURCE_DIR}/README.md")
set(CPACK_STRIP_FILES TRUE)
set(CPACK_INCLUDE_TOPLEVEL_DIRECTORY ON)

set(_jumpup_cpack_arch "${CMAKE_SYSTEM_PROCESSOR}")
if(NOT _jumpup_cpack_arch)
    set(_jumpup_cpack_arch "x86_64")
endif()
set(CPACK_PACKAGE_FILE_NAME
    "${CPACK_PACKAGE_NAME}-${CPACK_PACKAGE_VERSION}-linux-${_jumpup_cpack_arch}"
)

if(NOT DEFINED CPACK_GENERATOR OR CPACK_GENERATOR STREQUAL "")
    set(CPACK_GENERATOR "TXZ")
endif()

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/CPackProjectConfig.cmake.in"
    "${CMAKE_BINARY_DIR}/CPackProjectConfig.cmake"
    @ONLY
)
set(CPACK_PROJECT_CONFIG_FILE "${CMAKE_BINARY_DIR}/CPackProjectConfig.cmake")

# Debian (.deb) settings
set(CPACK_DEBIAN_FILE_NAME "DEB-DEFAULT")
set(CPACK_DEBIAN_PACKAGE_MAINTAINER "JumpUp Maintainers <https://github.com/JustPirate/Jumpup>")
set(CPACK_DEBIAN_PACKAGE_SECTION "net")
set(CPACK_DEBIAN_PACKAGE_HOMEPAGE "https://github.com/JustPirate/Jumpup")
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
set(CPACK_DEBIAN_PACKAGE_GENERATE_SHLIBS OFF)
set(CPACK_DEBIAN_PACKAGE_DEPENDS
    "polkitd | policykit-1, pkexec | policykit-1, iproute2, nftables, curl, xdg-utils, systemd"
)
set(CPACK_DEBIAN_PACKAGE_RECOMMENDS "zenity, mptcpd, libnotify-bin")

set(_jumpup_deb_control_extra "")
foreach(_deb_script IN ITEMS postinst prerm postrm)
    set(_deb_script_path "${CMAKE_CURRENT_SOURCE_DIR}/packaging/debian/${_deb_script}")
    if(EXISTS "${_deb_script_path}")
        list(APPEND _jumpup_deb_control_extra "${_deb_script_path}")
    endif()
endforeach()
if(_jumpup_deb_control_extra)
    set(CPACK_DEBIAN_PACKAGE_CONTROL_EXTRA "${_jumpup_deb_control_extra}")
endif()

# RPM (.rpm) settings
set(CPACK_RPM_FILE_NAME "RPM-DEFAULT")
set(CPACK_RPM_PACKAGE_LICENSE "GPL-2.0-only")
set(CPACK_RPM_PACKAGE_GROUP "Applications/Internet")
set(CPACK_RPM_PACKAGE_URL "https://github.com/JustPirate/Jumpup")
set(CPACK_RPM_PACKAGE_REQUIRES
    "rb_libtorrent, libmnl, nftables, tomlplusplus, polkit, iproute, systemd-libs, curl, xdg-utils, hicolor-icon-theme"
)
set(CPACK_RPM_PACKAGE_RECOMMENDS "zenity, mptcpd, libnotify")
set(CPACK_RPM_EXCLUDE_FROM_AUTO_FILELIST_ADDITION
    "/usr/lib/systemd"
    "/usr/lib/systemd/system"
    "/usr/lib/systemd/user"
    "/usr/share/polkit-1"
    "/usr/share/polkit-1/actions"
    "/usr/share/applications"
    "/usr/share/icons"
    "/usr/share/icons/hicolor"
    "/usr/share/icons/hicolor/scalable"
    "/usr/share/icons/hicolor/scalable/apps"
    "/usr/share/licenses"
)

include(CPack)
