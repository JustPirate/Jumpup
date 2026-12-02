find_package(GTest CONFIG REQUIRED)

add_executable(jumpup_unit_tests
    test_common.cpp
)

target_link_libraries(jumpup_unit_tests
    PRIVATE
        jumpup_common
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
endif()
include("${CMAKE_CURRENT_LIST_DIR}/platform_tests.cmake" OPTIONAL)
include("${CMAKE_CURRENT_LIST_DIR}/config_tests.cmake" OPTIONAL)
include("${CMAKE_CURRENT_LIST_DIR}/diag_tests.cmake" OPTIONAL)
include("${CMAKE_CURRENT_LIST_DIR}/net_discover_tests.cmake" OPTIONAL)
include("${CMAKE_CURRENT_LIST_DIR}/health_mon_tests.cmake" OPTIONAL)
include("${CMAKE_CURRENT_LIST_DIR}/bw_meter_tests.cmake" OPTIONAL)
include("${CMAKE_CURRENT_LIST_DIR}/peer_sched_tests.cmake" OPTIONAL)
include("${CMAKE_CURRENT_LIST_DIR}/piece_sched_tests.cmake" OPTIONAL)
include("${CMAKE_CURRENT_LIST_DIR}/recovery_mgr_tests.cmake" OPTIONAL)
include("${CMAKE_CURRENT_LIST_DIR}/verifier_tests.cmake" OPTIONAL)
include("${CMAKE_CURRENT_LIST_DIR}/stats_tests.cmake" OPTIONAL)
include("${CMAKE_CURRENT_LIST_DIR}/ui_tests.cmake" OPTIONAL)
include("${CMAKE_CURRENT_LIST_DIR}/m2_lt_tests.cmake" OPTIONAL)
include("${CMAKE_CURRENT_LIST_DIR}/engine_tests.cmake" OPTIONAL)
