if(TARGET jumpup_diag)
    target_sources(jumpup_unit_tests
        PRIVATE
            "${CMAKE_CURRENT_LIST_DIR}/test_diag.cpp"
    )
    target_link_libraries(jumpup_unit_tests
        PRIVATE
            jumpup_diag
            jumpup_platform_core
    )
endif()
