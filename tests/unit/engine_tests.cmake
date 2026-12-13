if(JUMPUP_HAS_ENGINE AND TARGET jumpup_engine)
    add_executable(jumpup_engine_tests
        "${CMAKE_CURRENT_LIST_DIR}/test_engine.cpp"
    )
    target_link_libraries(jumpup_engine_tests
        PRIVATE
            jumpup_engine
            GTest::gtest_main
    )
    target_compile_features(jumpup_engine_tests PRIVATE cxx_std_20)
    target_compile_definitions(jumpup_engine_tests PRIVATE
        JUMPUP_TEST_SCRATCH_DIR="${CMAKE_CURRENT_BINARY_DIR}/engine_scratch"
    )
    if(WIN32)
        target_compile_definitions(jumpup_engine_tests PRIVATE
            _WIN32_WINNT=0x0601
            WIN32_LEAN_AND_MEAN
            NOMINMAX
        )
        target_link_libraries(jumpup_engine_tests PRIVATE
            ws2_32
            iphlpapi
        )
    endif()
    if(MSVC)
        target_compile_options(jumpup_engine_tests PRIVATE /W4 /permissive-)
    else()
        target_compile_options(jumpup_engine_tests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME jumpup_engine_tests COMMAND jumpup_engine_tests)

    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND TARGET jumpup_steer)
        add_executable(jumpup_no_preload_steer_tests
            "${CMAKE_CURRENT_LIST_DIR}/test_no_preload_steering.cpp"
        )
        target_link_libraries(jumpup_no_preload_steer_tests
            PRIVATE
                jumpup_engine
                jumpup_steer
                jumpup_steer_core
                GTest::gtest_main
        )
        target_link_options(jumpup_no_preload_steer_tests PRIVATE -Wl,--no-as-needed)
        set_target_properties(jumpup_no_preload_steer_tests PROPERTIES
            BUILD_RPATH "${CMAKE_BINARY_DIR}"
        )
        target_compile_features(jumpup_no_preload_steer_tests PRIVATE cxx_std_20)
        target_compile_definitions(jumpup_no_preload_steer_tests PRIVATE
            JUMPUP_TEST_SCRATCH_DIR="${CMAKE_CURRENT_BINARY_DIR}/no_preload_scratch"
        )
        target_compile_options(jumpup_no_preload_steer_tests PRIVATE -Wall -Wextra -Wpedantic)
        add_test(NAME jumpup_no_preload_steer_tests COMMAND jumpup_no_preload_steer_tests)
    endif()
endif()
