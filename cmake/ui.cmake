foreach(_req IN ITEMS jumpup_common jumpup_config jumpup_diag jumpup_stats)
    if(NOT TARGET ${_req})
        message(FATAL_ERROR "${_req} is required for jumpup_ui.")
    endif()
endforeach()

find_package(Threads REQUIRED)

add_library(jumpup_ui STATIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/ui_server.cpp"
)

# Strictly isolate jumpup_ui from firewall, Boost, and torrent engine dependencies.
target_link_libraries(jumpup_ui
    PUBLIC
        jumpup_common
        jumpup_config
        jumpup_diag
        jumpup_stats
        Threads::Threads
)

if(WIN32)
    target_compile_definitions(jumpup_ui PRIVATE _WIN32_WINNT=0x0601)
    target_link_libraries(jumpup_ui PRIVATE ws2_32 ole32 shell32 uuid)
endif()

target_compile_features(jumpup_ui PUBLIC cxx_std_20)
set_target_properties(jumpup_ui PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(MSVC)
    target_compile_options(jumpup_ui PRIVATE /W4 /permissive-)
else()
    target_compile_options(jumpup_ui PRIVATE -Wall -Wextra -Wpedantic)
endif()
