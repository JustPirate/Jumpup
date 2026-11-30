target_sources(jumpup_unit_tests
    PRIVATE
        "${CMAKE_CURRENT_LIST_DIR}/test_route.cpp"
)

target_link_libraries(jumpup_unit_tests
    PRIVATE
        jumpup_route_core
)
