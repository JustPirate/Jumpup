if(TARGET jumpup_health_mon)
    target_sources(jumpup_unit_tests
        PRIVATE
            "${CMAKE_CURRENT_LIST_DIR}/test_health_mon.cpp"
    )
    target_link_libraries(jumpup_unit_tests
        PRIVATE
            jumpup_health_mon
    )
endif()
