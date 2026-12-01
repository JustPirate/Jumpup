if(TARGET jumpup_steer_core)
    target_sources(jumpup_unit_tests
        PRIVATE
            "${CMAKE_CURRENT_LIST_DIR}/test_steer.cpp"
            "${CMAKE_CURRENT_LIST_DIR}/test_steer_bridge.cpp"
    )
    target_link_libraries(jumpup_unit_tests
        PRIVATE
            jumpup_steer_core
            jumpup_steer_probe_common
    )
endif()

if(TARGET jumpup_steer)
    add_executable(jumpup_steer_bridge_hook_tests
        "${CMAKE_CURRENT_LIST_DIR}/test_steer_bridge_hook.cpp"
    )
    target_link_libraries(jumpup_steer_bridge_hook_tests
        PRIVATE
            jumpup_steer
            jumpup_steer_core
            jumpup_peer_sched
            GTest::gtest_main
    )
    target_link_options(jumpup_steer_bridge_hook_tests PRIVATE -Wl,--no-as-needed)
    target_compile_features(jumpup_steer_bridge_hook_tests PRIVATE cxx_std_20)
    target_compile_options(jumpup_steer_bridge_hook_tests PRIVATE -Wall -Wextra -Wpedantic)
    set_target_properties(jumpup_steer_bridge_hook_tests PROPERTIES
        BUILD_RPATH "${CMAKE_BINARY_DIR}"
    )
    add_test(NAME jumpup_steer_bridge_hook_tests COMMAND jumpup_steer_bridge_hook_tests)
endif()
