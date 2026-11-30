if(TARGET jumpup_config)
    target_sources(jumpup_unit_tests
        PRIVATE
            "${CMAKE_CURRENT_LIST_DIR}/test_config.cpp"
    )
    target_link_libraries(jumpup_unit_tests
        PRIVATE
            jumpup_config
    )
endif()
