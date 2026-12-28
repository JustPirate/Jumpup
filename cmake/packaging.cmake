include(GNUInstallDirs)

set(_jumpup_pkg_src "${CMAKE_CURRENT_SOURCE_DIR}/packaging")
set(_jumpup_pkg_bin "${CMAKE_BINARY_DIR}/packaging")

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(JUMPUP_SYSTEMD_SYSTEM_UNIT_DIR "lib/systemd/system" CACHE STRING
        "Installation directory for systemd system units (relative to CMAKE_INSTALL_PREFIX)")
    set(JUMPUP_SYSTEMD_USER_UNIT_DIR "lib/systemd/user" CACHE STRING
        "Installation directory for systemd user units (relative to CMAKE_INSTALL_PREFIX)")
    set(JUMPUP_SYSTEMD_SYSUSERS_DIR "lib/sysusers.d" CACHE STRING
        "Installation directory for systemd sysusers.d configs (relative to CMAKE_INSTALL_PREFIX)")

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
        "${_jumpup_pkg_src}/systemd/jumpup.sysusers.conf"
        "${_jumpup_pkg_bin}/systemd/jumpup.conf"
    )
    file(CHMOD
        "${_jumpup_pkg_bin}/systemd/jumpup.conf"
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
        "${_jumpup_pkg_src}/systemd/jumpup.sysusers.conf"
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
        "${_jumpup_pkg_bin}/systemd/jumpup.conf"
        DESTINATION "${JUMPUP_SYSTEMD_SYSUSERS_DIR}"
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

    install(FILES
        "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE"
        "${CMAKE_CURRENT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/${PROJECT_NAME}"
    )

elseif(WIN32)
    file(MAKE_DIRECTORY "${_jumpup_pkg_bin}/windows")
    set(_jumpup_win_icon "${_jumpup_pkg_src}/icons/jumpup.ico")
    set(_jumpup_win_manifest "${_jumpup_pkg_src}/windows/jumpup.manifest")

    set(JUMPUP_WIN_ICON_PATH "${_jumpup_win_icon}")
    set(JUMPUP_RC_DESCRIPTION "JumpUp Launcher")
    set(JUMPUP_RC_INTERNAL_NAME "jumpup-launch")
    set(JUMPUP_RC_ORIGINAL_FILENAME "jumpup-launch.exe")
    if(MINGW)
        set(JUMPUP_RC_MANIFEST_DIRECTIVE "1 24 \"${_jumpup_win_manifest}\"")
    else()
        set(JUMPUP_RC_MANIFEST_DIRECTIVE "")
    endif()
    configure_file(
        "${_jumpup_pkg_src}/windows/jumpup.rc.in"
        "${_jumpup_pkg_bin}/windows/jumpup-launch.rc"
        @ONLY
    )

    add_executable(jumpup-launch WIN32
        "${_jumpup_pkg_src}/windows/jumpup_launch_win.cpp"
        "${_jumpup_pkg_bin}/windows/jumpup-launch.rc"
    )
    if(MSVC)
        target_sources(jumpup-launch PRIVATE "${_jumpup_win_manifest}")
    endif()
    target_link_libraries(jumpup-launch
        PRIVATE
            winhttp
            ws2_32
            shell32
            advapi32
            user32
    )
    target_compile_features(jumpup-launch PRIVATE cxx_std_20)
    if(MSVC)
        target_compile_options(jumpup-launch PRIVATE /W4 /permissive-)
    else()
        target_compile_options(jumpup-launch PRIVATE -Wall -Wextra -Wpedantic)
    endif()

    set(_jumpup_win_install_targets jumpup-launch)
    if(TARGET jumpup)
        list(PREPEND _jumpup_win_install_targets jumpup)
    endif()

    install(TARGETS ${_jumpup_win_install_targets}
        RUNTIME_DEPENDENCY_SET jumpup_runtime_deps
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
    )

    set(_jumpup_dep_dirs "$<TARGET_FILE_DIR:jumpup-launch>")
    if(TARGET jumpup)
        list(APPEND _jumpup_dep_dirs "$<TARGET_FILE_DIR:jumpup>")
    endif()
    if(DEFINED VCPKG_TARGET_TRIPLET AND EXISTS "${CMAKE_BINARY_DIR}/vcpkg_installed/${VCPKG_TARGET_TRIPLET}/bin")
        list(APPEND _jumpup_dep_dirs "${CMAKE_BINARY_DIR}/vcpkg_installed/${VCPKG_TARGET_TRIPLET}/bin")
    endif()
    if(DEFINED VCPKG_TARGET_TRIPLET AND CMAKE_BUILD_TYPE STREQUAL "Debug"
       AND EXISTS "${CMAKE_BINARY_DIR}/vcpkg_installed/${VCPKG_TARGET_TRIPLET}/debug/bin")
        list(APPEND _jumpup_dep_dirs "${CMAKE_BINARY_DIR}/vcpkg_installed/${VCPKG_TARGET_TRIPLET}/debug/bin")
    endif()

    install(RUNTIME_DEPENDENCY_SET jumpup_runtime_deps
        DIRECTORIES ${_jumpup_dep_dirs}
        PRE_EXCLUDE_REGEXES
            "api-ms-.*"
            "ext-ms-.*"
            "azureattest.*"
            "hvsifiletrust.*"
        POST_EXCLUDE_REGEXES
            ".*[/\\\\][Ss]ystem32[/\\\\].*"
            ".*[/\\\\][Ss]ysWOW64[/\\\\].*"
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
    )

    set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION "${CMAKE_INSTALL_BINDIR}")
    include(InstallRequiredSystemLibraries)

    install(FILES "${_jumpup_win_icon}"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/icons"
    )
    install(FILES "${_jumpup_pkg_src}/windows/install-portable.ps1"
        DESTINATION "."
    )
    install(FILES
        "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE"
        "${CMAKE_CURRENT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/${PROJECT_NAME}"
    )

elseif(APPLE)
    file(MAKE_DIRECTORY "${_jumpup_pkg_bin}/macos")

    configure_file(
        "${_jumpup_pkg_src}/macos/Info.plist.in"
        "${_jumpup_pkg_bin}/macos/Info.plist"
        @ONLY
        FILE_PERMISSIONS OWNER_READ OWNER_WRITE GROUP_READ WORLD_READ
    )

    set(JUMPUP_MACOS_DAEMON_EXEC "/Applications/JumpUp.app/Contents/MacOS/jumpup")
    configure_file(
        "${_jumpup_pkg_src}/macos/org.jumpup.daemon.plist.in"
        "${_jumpup_pkg_bin}/macos/org.jumpup.daemon.plist"
        @ONLY
        FILE_PERMISSIONS OWNER_READ OWNER_WRITE GROUP_READ WORLD_READ
    )

    add_executable(jumpup-launch
        "${_jumpup_pkg_src}/macos/jumpup_launch_mac.mm"
    )
    target_compile_features(jumpup-launch PRIVATE cxx_std_20)
    target_compile_options(jumpup-launch PRIVATE -Wall -Wextra -Wpedantic -fobjc-arc)
    target_compile_definitions(jumpup-launch
        PRIVATE
            JUMPUP_INSTALL_BINDIR="${CMAKE_INSTALL_FULL_BINDIR}"
    )
    target_link_libraries(jumpup-launch
        PRIVATE
            "-framework AppKit"
            "-framework Foundation"
    )

    set(_jumpup_app_rel "JumpUp.app")
    install(TARGETS jumpup-launch
        RUNTIME DESTINATION "${_jumpup_app_rel}/Contents/MacOS"
    )
    if(TARGET jumpup)
        install(TARGETS jumpup
            RUNTIME DESTINATION "${_jumpup_app_rel}/Contents/MacOS"
        )
    endif()
    install(FILES "${_jumpup_pkg_bin}/macos/Info.plist"
        DESTINATION "${_jumpup_app_rel}/Contents"
    )
    install(FILES "${_jumpup_pkg_src}/icons/jumpup.icns"
        DESTINATION "${_jumpup_app_rel}/Contents/Resources"
    )
    install(FILES
        "${_jumpup_pkg_bin}/macos/org.jumpup.daemon.plist"
        "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE"
        "${CMAKE_CURRENT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md"
        DESTINATION "${_jumpup_app_rel}/Contents/Resources"
    )

    set(_jumpup_mac_search_dirs "/opt/homebrew/lib;/usr/local/lib")
    if(CMAKE_PREFIX_PATH)
        foreach(_pfx IN LISTS CMAKE_PREFIX_PATH)
            list(APPEND _jumpup_mac_search_dirs "${_pfx}/lib")
        endforeach()
    endif()

    set(_jumpup_has_daemon_target FALSE)
    if(TARGET jumpup)
        set(_jumpup_has_daemon_target TRUE)
    endif()

    install(CODE "
        include(BundleUtilities)
        set(_dest \"\$ENV{DESTDIR}\")
        if(_dest)
            set(_prefix \"\${_dest}\${CMAKE_INSTALL_PREFIX}\")
        else()
            set(_prefix \"\${CMAKE_INSTALL_PREFIX}\")
        endif()
        set(_app \"\${_prefix}/JumpUp.app\")
        set(_other_exes \"\")
        if(${_jumpup_has_daemon_target} AND EXISTS \"\${_app}/Contents/MacOS/jumpup\")
            list(APPEND _other_exes \"\${_app}/Contents/MacOS/jumpup\")
        endif()
        if(EXISTS \"\${_app}/Contents/MacOS/jumpup-launch\")
            fixup_bundle(\"\${_app}\" \"\${_other_exes}\" \"${_jumpup_mac_search_dirs}\")
            set(_sign_id \"\$ENV{JUMPUP_CODESIGN_IDENTITY}\")
            if(_sign_id STREQUAL \"\")
                set(_sign_id \"-\")
            endif()
            execute_process(
                COMMAND codesign --force --deep --sign \"\${_sign_id}\" \"\${_app}\"
                RESULT_VARIABLE _cs_rc
            )
            if(NOT _cs_rc EQUAL 0)
                message(FATAL_ERROR \"codesign failed for \${_app} with status \${_cs_rc}\")
            endif()
        endif()
    ")
endif()

if(PROJECT_IS_TOP_LEVEL)
    include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/cpack.cmake")
endif()
