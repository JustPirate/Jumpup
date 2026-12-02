foreach(_req IN ITEMS jumpup_common jumpup_config jumpup_diag jumpup_stats)
    if(NOT TARGET ${_req})
        message(FATAL_ERROR "${_req} is required for jumpup_ui.")
    endif()
endforeach()

find_package(Threads REQUIRED)

add_library(jumpup_ui STATIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/ui_server.cpp"
)

# Strictly isolate GPL-2.0 libnftables, Boost, and libtorrent from jumpup_ui.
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
    target_link_libraries(jumpup_ui PRIVATE ws2_32)
endif()

target_compile_features(jumpup_ui PUBLIC cxx_std_20)
set_target_properties(jumpup_ui PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(MSVC)
    target_compile_options(jumpup_ui PRIVATE /W4 /permissive-)
else()
    target_compile_options(jumpup_ui PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(jumpup_ui_preview
    "${CMAKE_CURRENT_SOURCE_DIR}/src/tools/jumpup_ui_preview.cpp"
)

# Strictly link ONLY jumpup_ui (zero libtorrent, zero Boost, zero libnftables).
target_link_libraries(jumpup_ui_preview
    PRIVATE
        jumpup_ui
)

target_compile_features(jumpup_ui_preview PRIVATE cxx_std_20)
set_target_properties(jumpup_ui_preview PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
)

if(MSVC)
    target_compile_options(jumpup_ui_preview PRIVATE /W4 /permissive-)
else()
    target_compile_options(jumpup_ui_preview PRIVATE -Wall -Wextra -Wpedantic)
endif()
