if(TARGET jumpup_ui)
    add_executable(jumpup_ui_tests
        "${CMAKE_CURRENT_LIST_DIR}/test_ui.cpp"
    )
    # Strictly isolate GPL-2.0 libnftables, Boost, and libtorrent from jumpup_ui_tests.
    target_link_libraries(jumpup_ui_tests
        PRIVATE
            jumpup_ui
            GTest::gtest_main
    )
    if(WIN32)
        target_link_libraries(jumpup_ui_tests PRIVATE ws2_32)
    endif()
    target_compile_features(jumpup_ui_tests PRIVATE cxx_std_20)
    if(MSVC)
        target_compile_options(jumpup_ui_tests PRIVATE /W4 /permissive-)
    else()
        target_compile_options(jumpup_ui_tests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME jumpup_ui_tests COMMAND jumpup_ui_tests)
endif()
