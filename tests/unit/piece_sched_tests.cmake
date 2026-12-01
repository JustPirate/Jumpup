if(TARGET jumpup_piece_sched)
    target_sources(jumpup_unit_tests
        PRIVATE
            "${CMAKE_CURRENT_LIST_DIR}/test_piece_sched.cpp"
    )
    target_link_libraries(jumpup_unit_tests
        PRIVATE
            jumpup_piece_sched
    )
endif()
