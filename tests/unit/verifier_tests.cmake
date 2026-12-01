if(TARGET jumpup_verifier)
    target_sources(jumpup_unit_tests
        PRIVATE
            "${CMAKE_CURRENT_LIST_DIR}/test_verifier.cpp"
    )
    target_link_libraries(jumpup_unit_tests
        PRIVATE
            jumpup_verifier
    )
endif()
