if(TARGET jumpup_nethelper_client AND TARGET jumpup_nethelper_server AND TARGET jumpup-nethelper)
    add_executable(jumpup_nethelper_tests
        "${CMAKE_CURRENT_LIST_DIR}/test_nethelper.cpp"
    )
    target_link_libraries(jumpup_nethelper_tests
        PRIVATE
            jumpup_nethelper_client
            jumpup_nethelper_server
            jumpup_nethelper_proto
            jumpup_common
            jumpup_platform_core
            jumpup_route_core
            Threads::Threads
            GTest::gtest_main
    )
    target_compile_definitions(jumpup_nethelper_tests
        PRIVATE
            JUMPUP_NETHELPER_BIN="$<TARGET_FILE:jumpup-nethelper>"
    )
    target_compile_features(jumpup_nethelper_tests PRIVATE cxx_std_20)
    target_compile_options(jumpup_nethelper_tests PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME jumpup_nethelper_tests COMMAND jumpup_nethelper_tests)
endif()
