if(JUMPUP_HAS_ENGINE AND TARGET jumpup_piece_sched_lt AND TARGET jumpup_verifier_lt)
    add_executable(jumpup_m2_lt_tests
        "${CMAKE_CURRENT_LIST_DIR}/test_m2_lt_adapters.cpp"
    )
    target_link_libraries(jumpup_m2_lt_tests
        PRIVATE
            jumpup_piece_sched_lt
            jumpup_verifier_lt
            GTest::gtest_main
    )
    target_compile_features(jumpup_m2_lt_tests PRIVATE cxx_std_20)
    target_compile_definitions(jumpup_m2_lt_tests PRIVATE
        JUMPUP_TEST_SCRATCH_DIR="${CMAKE_CURRENT_BINARY_DIR}/lt_adapter_scratch"
    )
    if(WIN32)
        target_compile_definitions(jumpup_m2_lt_tests PRIVATE
            _WIN32_WINNT=0x0601
            WIN32_LEAN_AND_MEAN
            NOMINMAX
        )
        target_link_libraries(jumpup_m2_lt_tests PRIVATE ws2_32)
    endif()
    if(MSVC)
        target_compile_options(jumpup_m2_lt_tests PRIVATE /W4 /permissive-)
    else()
        target_compile_options(jumpup_m2_lt_tests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME jumpup_m2_lt_tests COMMAND jumpup_m2_lt_tests)
endif()
