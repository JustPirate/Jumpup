if(TARGET jumpup_platform_core)
    target_sources(jumpup_unit_tests
        PRIVATE
            "${CMAKE_CURRENT_LIST_DIR}/test_platform.cpp"
    )
    target_include_directories(jumpup_unit_tests
        PRIVATE
            "${CMAKE_SOURCE_DIR}/src"
    )
    target_link_libraries(jumpup_unit_tests
        PRIVATE
            jumpup_platform_core
    )
    if(TARGET jumpup_route_core)
        target_link_libraries(jumpup_unit_tests
            PRIVATE
                jumpup_route_core
        )
    endif()
endif()
