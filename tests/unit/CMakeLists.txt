find_package(GTest CONFIG QUIET)
if(NOT TARGET GTest::gtest_main AND NOT TARGET GTest::Main)
    find_package(GTest MODULE REQUIRED)
endif()
if(NOT TARGET GTest::gtest AND TARGET GTest::GTest)
    add_library(GTest::gtest ALIAS GTest::GTest)
endif()
if(NOT TARGET GTest::gtest_main AND TARGET GTest::Main)
    add_library(GTest::gtest_main ALIAS GTest::Main)
endif()

add_executable(jumpup_unit_tests
    test_common.cpp
)

target_link_libraries(jumpup_unit_tests
    PRIVATE
        jumpup_common
        GTest::gtest
        GTest::gtest_main
)

target_compile_features(jumpup_unit_tests PRIVATE cxx_std_20)
if(MSVC)
    target_compile_options(jumpup_unit_tests PRIVATE /W4 /permissive-)
else()
    target_compile_options(jumpup_unit_tests PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_test(NAME jumpup_unit_tests COMMAND jumpup_unit_tests)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    include("${CMAKE_CURRENT_LIST_DIR}/route_tests.cmake" OPTIONAL)
    include("${CMAKE_CURRENT_LIST_DIR}/steer_tests.cmake" OPTIONAL)
    include("${CMAKE_CURRENT_LIST_DIR}/nethelper_tests.cmake")
    include("${CMAKE_CURRENT_LIST_DIR}/packaging_tests.cmake")
endif()
include("${CMAKE_CURRENT_LIST_DIR}/platform_tests.cmake" OPTIONAL)
include("${CMAKE_CURRENT_LIST_DIR}/desktop_tests.cmake" OPTIONAL)
include("${CMAKE_CURRENT_LIST_DIR}/config_tests.cmake" OPTIONAL)
include("${CMAKE_CURRENT_LIST_DIR}/diag_tests.cmake" OPTIONAL)
include("${CMAKE_CURRENT_LIST_DIR}/net_discover_tests.cmake" OPTIONAL)
include("${CMAKE_CURRENT_LIST_DIR}/health_mon_tests.cmake" OPTIONAL)
include("${CMAKE_CURRENT_LIST_DIR}/bw_meter_tests.cmake" OPTIONAL)
include("${CMAKE_CURRENT_LIST_DIR}/peer_sched_tests.cmake" OPTIONAL)
include("${CMAKE_CURRENT_LIST_DIR}/piece_sched_tests.cmake" OPTIONAL)
include("${CMAKE_CURRENT_LIST_DIR}/recovery_mgr_tests.cmake" OPTIONAL)
include("${CMAKE_CURRENT_LIST_DIR}/verifier_tests.cmake" OPTIONAL)
include("${CMAKE_CURRENT_LIST_DIR}/mptcp_tests.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/stats_tests.cmake" OPTIONAL)
include("${CMAKE_CURRENT_LIST_DIR}/ui_tests.cmake" OPTIONAL)
include("${CMAKE_CURRENT_LIST_DIR}/m2_lt_tests.cmake" OPTIONAL)
include("${CMAKE_CURRENT_LIST_DIR}/engine_tests.cmake" OPTIONAL)

if(TARGET jumpup)
    add_executable(jumpup_daemon_tests
        "${CMAKE_CURRENT_LIST_DIR}/test_daemon.cpp"
    )
    target_link_libraries(jumpup_daemon_tests
        PRIVATE
            jumpup_common
            jumpup_platform
            jumpup_platform_desktop
            jumpup_config
            jumpup_diag
            jumpup_net_discover
            jumpup_health_mon
            jumpup_bw_meter
            jumpup_peer_sched
            jumpup_piece_sched
            jumpup_recovery_mgr
            jumpup_verifier
            jumpup_mptcp
            jumpup_stats
            jumpup_ui
            Threads::Threads
            GTest::gtest_main
    )
    if(JUMPUP_HAS_ENGINE)
        target_link_libraries(jumpup_daemon_tests PRIVATE jumpup_engine)
        target_compile_definitions(jumpup_daemon_tests PRIVATE JUMPUP_HAS_ENGINE=1)
    else()
        target_compile_definitions(jumpup_daemon_tests PRIVATE JUMPUP_HAS_ENGINE=0)
    endif()
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_link_libraries(jumpup_daemon_tests
            PRIVATE
                jumpup_steer
                jumpup_steer_core
                jumpup_nethelper_client
                jumpup_nethelper_server
        )
        target_link_options(jumpup_daemon_tests PRIVATE -Wl,--no-as-needed)
        set_target_properties(jumpup_daemon_tests PROPERTIES
            BUILD_RPATH "${CMAKE_BINARY_DIR}"
        )
    endif()
    if(WIN32)
        target_compile_definitions(jumpup_daemon_tests PRIVATE _WIN32_WINNT=0x0601)
        target_link_libraries(jumpup_daemon_tests PRIVATE ws2_32)
    endif()
    target_compile_definitions(jumpup_daemon_tests
        PRIVATE
            JUMPUP_DAEMON_BIN="$<TARGET_FILE:jumpup>"
    )
    target_compile_features(jumpup_daemon_tests PRIVATE cxx_std_20)
    if(MSVC)
        target_compile_options(jumpup_daemon_tests PRIVATE /W4 /permissive-)
    else()
        target_compile_options(jumpup_daemon_tests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME jumpup_daemon_tests COMMAND jumpup_daemon_tests)
endif()
