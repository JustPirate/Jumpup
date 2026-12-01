if(TARGET jumpup_recovery_mgr)
    target_sources(jumpup_unit_tests
        PRIVATE
            "${CMAKE_CURRENT_LIST_DIR}/test_recovery_mgr.cpp"
    )
    target_link_libraries(jumpup_unit_tests
        PRIVATE
            jumpup_recovery_mgr
    )
endif()
