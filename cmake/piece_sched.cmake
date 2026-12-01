if(NOT TARGET jumpup_common)
    message(FATAL_ERROR "jumpup_common is required for jumpup_piece_sched.")
endif()
if(NOT TARGET jumpup_config)
    message(FATAL_ERROR "jumpup_config is required for jumpup_piece_sched.")
endif()
if(NOT TARGET jumpup_diag)
    message(FATAL_ERROR "jumpup_diag is required for jumpup_piece_sched.")
endif()

add_library(jumpup_piece_sched STATIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src/piece_sched/piece_sched.cpp"
)

# Strictly isolate GPL-2.0 libnftables, Boost, and libtorrent from core piece_sched.
target_link_libraries(jumpup_piece_sched
    PUBLIC
        jumpup_common
        jumpup_config
        jumpup_diag
)

target_compile_features(jumpup_piece_sched PUBLIC cxx_std_20)
set_target_properties(jumpup_piece_sched PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(MSVC)
    target_compile_options(jumpup_piece_sched PRIVATE /W4 /permissive-)
else()
    target_compile_options(jumpup_piece_sched PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(JUMPUP_HAS_ENGINE)
    add_library(jumpup_piece_sched_lt STATIC
        "${CMAKE_CURRENT_SOURCE_DIR}/src/piece_sched/piece_sched_lt.cpp"
    )
    target_link_libraries(jumpup_piece_sched_lt
        PUBLIC
            jumpup_piece_sched
            LibtorrentRasterbar::torrent-rasterbar
    )
    target_compile_features(jumpup_piece_sched_lt PUBLIC cxx_std_20)
    set_target_properties(jumpup_piece_sched_lt PROPERTIES POSITION_INDEPENDENT_CODE ON)
    if(MSVC)
        target_compile_options(jumpup_piece_sched_lt PRIVATE /W4 /permissive-)
    else()
        target_compile_options(jumpup_piece_sched_lt PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endif()
