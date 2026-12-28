set(CPACK_PACKAGE_NAME "jumpup")
if(NOT DEFINED CPACK_PACKAGE_VERSION OR CPACK_PACKAGE_VERSION STREQUAL "")
    set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
endif()
set(CPACK_PACKAGE_VENDOR "JumpUp")
set(CPACK_PACKAGE_CONTACT "JumpUp Maintainers <https://github.com/JustPirate/Jumpup>")

if(WIN32)
    set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Multi-WAN BitTorrent client for Windows")
    set(_jumpup_cpack_os "windows")
elseif(APPLE)
    set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Multi-WAN BitTorrent client for macOS")
    set(_jumpup_cpack_os "macos")
else()
    set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Multi-WAN BitTorrent client for Linux")
    set(_jumpup_cpack_os "linux")
endif()

set(CPACK_PACKAGE_HOMEPAGE_URL "https://github.com/JustPirate/Jumpup")
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE")
set(CPACK_RESOURCE_FILE_README "${CMAKE_CURRENT_SOURCE_DIR}/README.md")
if(MSVC)
    set(CPACK_STRIP_FILES FALSE)
else()
    set(CPACK_STRIP_FILES TRUE)
endif()
set(CPACK_INCLUDE_TOPLEVEL_DIRECTORY ON)

set(_jumpup_cpack_arch "${CMAKE_SYSTEM_PROCESSOR}")
if(NOT _jumpup_cpack_arch)
    if(WIN32)
        set(_jumpup_cpack_arch "x86_64")
    elseif(APPLE)
        set(_jumpup_cpack_arch "universal")
    else()
        set(_jumpup_cpack_arch "x86_64")
    endif()
endif()
set(CPACK_PACKAGE_FILE_NAME
    "${CPACK_PACKAGE_NAME}-${CPACK_PACKAGE_VERSION}-${_jumpup_cpack_os}-${_jumpup_cpack_arch}"
)

if(NOT DEFINED CPACK_GENERATOR OR CPACK_GENERATOR STREQUAL "")
    if(WIN32)
        set(CPACK_GENERATOR "NSIS;ZIP")
    elseif(APPLE)
        set(CPACK_GENERATOR "DragNDrop;TGZ")
    else()
        set(CPACK_GENERATOR "TXZ")
    endif()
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
    "polkitd | policykit-1, pkexec | policykit-1, iproute2, nftables, curl, xdg-utils, hicolor-icon-theme, systemd"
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
    "/usr/lib/sysusers.d"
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

# Windows NSIS (.exe) settings
set(CPACK_NSIS_PACKAGE_NAME "JumpUp")
set(CPACK_NSIS_DISPLAY_NAME "JumpUp")
set(CPACK_NSIS_MUI_ICON "${CMAKE_CURRENT_SOURCE_DIR}/packaging/icons/jumpup.ico")
set(CPACK_NSIS_MUI_UNIICON "${CMAKE_CURRENT_SOURCE_DIR}/packaging/icons/jumpup.ico")
set(CPACK_NSIS_INSTALLED_ICON_NAME "bin\\\\jumpup-launch.exe")
set(CPACK_NSIS_URL_INFO_ABOUT "https://github.com/JustPirate/Jumpup")
set(CPACK_NSIS_ENABLE_UNINSTALL_BEFORE_INSTALL ON)
set(CPACK_NSIS_MODIFY_PATH OFF)
set(CPACK_PACKAGE_EXECUTABLES "jumpup-launch" "JumpUp")
set(CPACK_CREATE_DESKTOP_LINKS "jumpup-launch")
set(CPACK_NSIS_EXTRA_INSTALL_COMMANDS "
    WriteRegStr HKCU \\\"Software\\\\Classes\\\\magnet\\\" \\\"\\\" \\\"URL:Magnet Protocol\\\"
    WriteRegStr HKCU \\\"Software\\\\Classes\\\\magnet\\\" \\\"URL Protocol\\\" \\\"\\\"
    WriteRegStr HKCU \\\"Software\\\\Classes\\\\magnet\\\\DefaultIcon\\\" \\\"\\\" \\\"$INSTDIR\\\\bin\\\\jumpup-launch.exe,0\\\"
    WriteRegStr HKCU \\\"Software\\\\Classes\\\\magnet\\\\shell\\\\open\\\\command\\\" \\\"\\\" '\\\"$INSTDIR\\\\bin\\\\jumpup-launch.exe\\\" \\\"%1\\\"'
    WriteRegStr HKCU \\\"Software\\\\Classes\\\\JumpUp.Torrent\\\" \\\"\\\" \\\"BitTorrent Metadata File\\\"
    WriteRegStr HKCU \\\"Software\\\\Classes\\\\JumpUp.Torrent\\\\DefaultIcon\\\" \\\"\\\" \\\"$INSTDIR\\\\bin\\\\jumpup-launch.exe,0\\\"
    WriteRegStr HKCU \\\"Software\\\\Classes\\\\JumpUp.Torrent\\\\shell\\\\open\\\\command\\\" \\\"\\\" '\\\"$INSTDIR\\\\bin\\\\jumpup-launch.exe\\\" \\\"%1\\\"'
    WriteRegStr HKCU \\\"Software\\\\Classes\\\\.torrent\\\" \\\"\\\" \\\"JumpUp.Torrent\\\"
    WriteRegStr HKCU \\\"Software\\\\Classes\\\\.torrent\\\" \\\"Content Type\\\" \\\"application/x-bittorrent\\\"
")
set(CPACK_NSIS_EXTRA_UNINSTALL_COMMANDS "
    DeleteRegKey HKCU \\\"Software\\\\Classes\\\\magnet\\\"
    DeleteRegKey HKCU \\\"Software\\\\Classes\\\\JumpUp.Torrent\\\"
    DeleteRegValue HKCU \\\"Software\\\\Classes\\\\.torrent\\\" \\\"\\\"
")

# macOS DragNDrop (.dmg) settings
set(CPACK_DMG_VOLUME_NAME "JumpUp")
set(CPACK_DMG_FORMAT "UDZO")
set(CPACK_DMG_DISABLE_APPLICATIONS_SYMLINK OFF)

include(CPack)
