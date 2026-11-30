if(TARGET jumpup_net_discover)
    target_sources(jumpup_unit_tests
        PRIVATE
            "${CMAKE_CURRENT_LIST_DIR}/test_net_discover.cpp"
    )
    target_link_libraries(jumpup_unit_tests
        PRIVATE
            jumpup_net_discover
    )
endif()
