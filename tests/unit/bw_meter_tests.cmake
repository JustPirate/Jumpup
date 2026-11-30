if(TARGET jumpup_bw_meter)
    target_sources(jumpup_unit_tests
        PRIVATE
            "${CMAKE_CURRENT_LIST_DIR}/test_bw_meter.cpp"
    )
    target_link_libraries(jumpup_unit_tests
        PRIVATE
            jumpup_bw_meter
    )
endif()
