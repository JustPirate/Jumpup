if(TARGET jumpup_mptcp)
    add_executable(jumpup_mptcp_tests
        "${CMAKE_CURRENT_LIST_DIR}/test_mptcp.cpp"
    )
    target_link_libraries(jumpup_mptcp_tests
        PRIVATE
            jumpup_mptcp
            GTest::gtest_main
    )
    target_compile_features(jumpup_mptcp_tests PRIVATE cxx_std_20)
    if(MSVC)
        target_compile_options(jumpup_mptcp_tests PRIVATE /W4 /permissive-)
    else()
        target_compile_options(jumpup_mptcp_tests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME jumpup_mptcp_tests COMMAND jumpup_mptcp_tests)
endif()
