if(TARGET jumpup_peer_sched)
    target_sources(jumpup_unit_tests
        PRIVATE
            "${CMAKE_CURRENT_LIST_DIR}/test_peer_sched.cpp"
    )
    target_link_libraries(jumpup_unit_tests
        PRIVATE
            jumpup_peer_sched
    )
endif()
