if(TARGET jumpup_steer_core)
    target_sources(jumpup_unit_tests
        PRIVATE
            "${CMAKE_CURRENT_LIST_DIR}/test_steer.cpp"
    )
    target_link_libraries(jumpup_unit_tests
        PRIVATE
            jumpup_steer_core
            jumpup_steer_probe_common
    )
endif()
