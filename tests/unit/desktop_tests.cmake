if(TARGET jumpup_platform_desktop)
    add_executable(jumpup_desktop_tests
        "${CMAKE_CURRENT_LIST_DIR}/test_desktop.cpp"
    )

    target_link_libraries(jumpup_desktop_tests
        PRIVATE
            jumpup_platform_desktop
            jumpup_common
            GTest::gtest
            GTest::gtest_main
            Threads::Threads
    )

    target_compile_features(jumpup_desktop_tests PRIVATE cxx_std_20)
    if(MSVC)
        target_compile_options(jumpup_desktop_tests PRIVATE /W4 /permissive-)
    else()
        target_compile_options(jumpup_desktop_tests PRIVATE -Wall -Wextra -Wpedantic)
    endif()

    add_test(NAME jumpup_desktop_tests COMMAND jumpup_desktop_tests)
endif()
