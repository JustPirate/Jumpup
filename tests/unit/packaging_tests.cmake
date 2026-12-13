add_executable(jumpup_packaging_tests
    "${CMAKE_CURRENT_LIST_DIR}/test_packaging.cpp"
)

target_link_libraries(jumpup_packaging_tests
    PRIVATE
        GTest::gtest_main
)

target_compile_definitions(jumpup_packaging_tests
    PRIVATE
        JUMPUP_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
        JUMPUP_PACKAGING_BIN_DIR="${CMAKE_BINARY_DIR}/packaging"
        JUMPUP_INSTALL_BINDIR="${CMAKE_INSTALL_FULL_BINDIR}"
        JUMPUP_INSTALL_LIBEXECDIR="${CMAKE_INSTALL_FULL_LIBEXECDIR}"
)

target_compile_features(jumpup_packaging_tests PRIVATE cxx_std_20)
if(MSVC)
    target_compile_options(jumpup_packaging_tests PRIVATE /W4 /permissive-)
else()
    target_compile_options(jumpup_packaging_tests PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_test(NAME jumpup_packaging_tests COMMAND jumpup_packaging_tests)
