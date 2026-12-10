include(GNUInstallDirs)

set(JUMPUP_SYSTEMD_SYSTEM_UNIT_DIR "lib/systemd/system" CACHE STRING
    "Installation directory for systemd system units (relative to CMAKE_INSTALL_PREFIX)")
set(JUMPUP_SYSTEMD_USER_UNIT_DIR "lib/systemd/user" CACHE STRING
    "Installation directory for systemd user units (relative to CMAKE_INSTALL_PREFIX)")

set(_jumpup_pkg_src "${CMAKE_CURRENT_SOURCE_DIR}/packaging")
set(_jumpup_pkg_bin "${CMAKE_BINARY_DIR}/packaging")

file(MAKE_DIRECTORY
    "${_jumpup_pkg_bin}/bin"
    "${_jumpup_pkg_bin}/desktop"
    "${_jumpup_pkg_bin}/icons"
    "${_jumpup_pkg_bin}/polkit"
    "${_jumpup_pkg_bin}/systemd"
)

configure_file(
    "${_jumpup_pkg_src}/systemd/jumpup-nethelper.service.in"
    "${_jumpup_pkg_bin}/systemd/jumpup-nethelper.service"
    @ONLY
    FILE_PERMISSIONS OWNER_READ OWNER_WRITE GROUP_READ WORLD_READ
)

configure_file(
    "${_jumpup_pkg_src}/systemd/jumpup.service.in"
    "${_jumpup_pkg_bin}/systemd/jumpup.service"
    @ONLY
    FILE_PERMISSIONS OWNER_READ OWNER_WRITE GROUP_READ WORLD_READ
)

configure_file(
    "${_jumpup_pkg_src}/polkit/org.jumpup.nethelper.policy.in"
    "${_jumpup_pkg_bin}/polkit/org.jumpup.nethelper.policy"
    @ONLY
    FILE_PERMISSIONS OWNER_READ OWNER_WRITE GROUP_READ WORLD_READ
)

configure_file(
    "${_jumpup_pkg_src}/desktop/jumpup.desktop.in"
    "${_jumpup_pkg_bin}/desktop/jumpup.desktop"
    @ONLY
    FILE_PERMISSIONS OWNER_READ OWNER_WRITE GROUP_READ WORLD_READ
)

configure_file(
    "${_jumpup_pkg_src}/bin/jumpup-launch.in"
    "${_jumpup_pkg_bin}/bin/jumpup-launch"
    @ONLY
    FILE_PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE
)

file(COPY_FILE
    "${_jumpup_pkg_src}/systemd/jumpup-nethelper.socket"
    "${_jumpup_pkg_bin}/systemd/jumpup-nethelper.socket"
)
file(CHMOD
    "${_jumpup_pkg_bin}/systemd/jumpup-nethelper.socket"
    PERMISSIONS OWNER_READ OWNER_WRITE GROUP_READ WORLD_READ
)

file(COPY_FILE
    "${_jumpup_pkg_src}/icons/jumpup.svg"
    "${_jumpup_pkg_bin}/icons/jumpup.svg"
)
file(CHMOD
    "${_jumpup_pkg_bin}/icons/jumpup.svg"
    PERMISSIONS OWNER_READ OWNER_WRITE GROUP_READ WORLD_READ
)

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${_jumpup_pkg_src}/systemd/jumpup-nethelper.socket"
    "${_jumpup_pkg_src}/icons/jumpup.svg"
)

if(TARGET jumpup)
    install(TARGETS jumpup
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
    )
endif()

install(PROGRAMS "${_jumpup_pkg_bin}/bin/jumpup-launch"
    DESTINATION "${CMAKE_INSTALL_BINDIR}"
)

if(TARGET jumpup-nethelper)
    install(TARGETS jumpup-nethelper
        RUNTIME DESTINATION "${CMAKE_INSTALL_LIBEXECDIR}/jumpup"
    )
endif()

install(FILES
    "${_jumpup_pkg_bin}/systemd/jumpup-nethelper.socket"
    "${_jumpup_pkg_bin}/systemd/jumpup-nethelper.service"
    DESTINATION "${JUMPUP_SYSTEMD_SYSTEM_UNIT_DIR}"
)

install(FILES
    "${_jumpup_pkg_bin}/systemd/jumpup.service"
    DESTINATION "${JUMPUP_SYSTEMD_USER_UNIT_DIR}"
)

install(FILES
    "${_jumpup_pkg_bin}/polkit/org.jumpup.nethelper.policy"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/polkit-1/actions"
)

install(FILES
    "${_jumpup_pkg_bin}/desktop/jumpup.desktop"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/applications"
)

install(FILES
    "${_jumpup_pkg_bin}/icons/jumpup.svg"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps"
)

install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/${PROJECT_NAME}"
)

if(PROJECT_IS_TOP_LEVEL)
    include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/cpack.cmake")
endif()
