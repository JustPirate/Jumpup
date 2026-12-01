if(NOT TARGET jumpup_common)
    message(FATAL_ERROR "jumpup_common is required for jumpup_verifier.")
endif()
if(NOT TARGET jumpup_diag)
    message(FATAL_ERROR "jumpup_diag is required for jumpup_verifier.")
endif()

add_library(jumpup_verifier STATIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src/verifier/verifier.cpp"
)

# Strictly isolate GPL-2.0 libnftables, Boost, and libtorrent from core verifier.
target_link_libraries(jumpup_verifier
    PUBLIC
        jumpup_common
        jumpup_diag
)

target_compile_features(jumpup_verifier PUBLIC cxx_std_20)
set_target_properties(jumpup_verifier PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(MSVC)
    target_compile_options(jumpup_verifier PRIVATE /W4 /permissive-)
else()
    target_compile_options(jumpup_verifier PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(JUMPUP_HAS_ENGINE)
    add_library(jumpup_verifier_lt STATIC
        "${CMAKE_CURRENT_SOURCE_DIR}/src/verifier/verifier_lt.cpp"
    )
    target_link_libraries(jumpup_verifier_lt
        PUBLIC
            jumpup_verifier
            LibtorrentRasterbar::torrent-rasterbar
    )
    target_compile_features(jumpup_verifier_lt PUBLIC cxx_std_20)
    set_target_properties(jumpup_verifier_lt PROPERTIES POSITION_INDEPENDENT_CODE ON)
    if(MSVC)
        target_compile_options(jumpup_verifier_lt PRIVATE /W4 /permissive-)
    else()
        target_compile_options(jumpup_verifier_lt PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endif()
