add_library(jumpup_steer_core STATIC
    src/steer/policy.cpp
    src/steer/steer_policy_bridge.cpp
)
target_include_directories(jumpup_steer_core
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
)
target_link_libraries(jumpup_steer_core
    PUBLIC
        jumpup_common
    PRIVATE
        ${CMAKE_DL_LIBS}
)
target_compile_features(jumpup_steer_core PUBLIC cxx_std_20)
if(MSVC)
    target_compile_options(jumpup_steer_core PRIVATE /W4 /permissive-)
else()
    target_compile_options(jumpup_steer_core PRIVATE -Wall -Wextra -Wpedantic)
endif()
set_target_properties(jumpup_common PROPERTIES POSITION_INDEPENDENT_CODE ON)
set_target_properties(jumpup_steer_core PROPERTIES POSITION_INDEPENDENT_CODE ON)

add_library(jumpup_steer_probe_common STATIC
    src/tools/jumpup_steer_probe_cli.cpp
)
target_include_directories(jumpup_steer_probe_common
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/tools"
)
target_link_libraries(jumpup_steer_probe_common
    PUBLIC
        jumpup_common
)
target_compile_features(jumpup_steer_probe_common PUBLIC cxx_std_20)

add_library(jumpup_steer SHARED
    src/steer/shim.cpp
)
target_include_directories(jumpup_steer
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
)
target_link_libraries(jumpup_steer
    PRIVATE
        jumpup_steer_core
        ${CMAKE_DL_LIBS}
)
target_compile_features(jumpup_steer PRIVATE cxx_std_20)
target_compile_options(jumpup_steer PRIVATE -Wall -Wextra -Wpedantic -fvisibility=hidden)
target_link_options(jumpup_steer PRIVATE -Wl,--exclude-libs,ALL)
set_target_properties(jumpup_steer
    PROPERTIES
        OUTPUT_NAME "jumpup_steer"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    install(TARGETS jumpup_steer
        LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    )
endif()

if(JUMPUP_HAS_ENGINE)
    add_executable(jumpup_steer_probe
        src/tools/jumpup_steer_probe.cpp
        src/tools/jumpup_steer_probe_engine.cpp
    )
    target_include_directories(jumpup_steer_probe
        PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/include"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/tools"
    )
    target_link_libraries(jumpup_steer_probe
        PRIVATE
            jumpup_steer_probe_common
            jumpup_common
            LibtorrentRasterbar::torrent-rasterbar
    )
    target_compile_features(jumpup_steer_probe PRIVATE cxx_std_20)
    set_target_properties(jumpup_steer_probe
        PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    )
endif()
