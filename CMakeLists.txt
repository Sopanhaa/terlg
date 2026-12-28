cmake_minimum_required(VERSION 3.21)

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/VERSION"
)
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" TERLG_VERSION_RAW)
string(STRIP "${TERLG_VERSION_RAW}" TERLG_VERSION)

project(terlg
    VERSION ${TERLG_VERSION}
    DESCRIPTION "Lightweight Linux terminal MPRIS synchronized lyrics viewer"
    LANGUAGES C CXX
)

include(GNUInstallDirs)
include(CTest)

option(TERLG_BUILD_TESTS "Build TERLG unit and integration tests" ON)
option(TERLG_STATIC_LIBSTDCXX "Statically link libstdc++ and libgcc for portable Linux binaries" OFF)
option(TERLG_REPRODUCIBLE_BUILD "Enable reproducible build flags (-ffile-prefix-map)" OFF)
set(TERLG_SANITIZE "" CACHE STRING "Sanitizers for Debug builds, e.g. address,undefined or thread")
option(TERLG_INSTALL_COMPLETIONS "Install Bash and Fish shell completions" ON)

find_package(Threads REQUIRED)

# C17 implementation, built beside the C++ one until the migration is complete.
set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

add_library(terlg_options INTERFACE)
target_include_directories(terlg_options INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_definitions(terlg_options INTERFACE _GNU_SOURCE TERLG_VERSION="${PROJECT_VERSION}")
target_compile_options(terlg_options INTERFACE
    -Wall -Wextra -Wpedantic -Wshadow -Wstrict-prototypes -Wmissing-prototypes -Wformat=2 -Wvla
)
if(TERLG_REPRODUCIBLE_BUILD)
    target_compile_options(terlg_options INTERFACE "-ffile-prefix-map=${CMAKE_CURRENT_SOURCE_DIR}=.")
endif()
if(TERLG_SANITIZE)
    target_compile_options(terlg_options INTERFACE "-fsanitize=${TERLG_SANITIZE}" -fno-omit-frame-pointer)
    target_link_options(terlg_options INTERFACE "-fsanitize=${TERLG_SANITIZE}")
endif()
target_link_libraries(terlg_options INTERFACE Threads::Threads m)

add_library(terlg_c STATIC
    src/app.c
    src/config/config.c
    src/lyrics/http.c
    src/lyrics/json.c
    src/lyrics/loader.c
    src/lyrics/lrc.c
    src/lyrics/lyrics.c
    src/lyrics/search.c
    src/player/playback_clock.c
    src/player/player.c
    src/player/track.c
    src/ui/terminal.c
    src/ui/text_layout.c
    src/ui/view.c
    src/util/cancel.c
    src/util/monotonic.c
    src/util/process.c
    src/util/str.c
    src/util/text.c
)
target_link_libraries(terlg_c PUBLIC terlg_options)

add_executable(terlg-c src/main.c)
target_link_libraries(terlg-c PRIVATE terlg_c)

add_library(terlg_core STATIC
    src/lyrics_loader.cpp
    src/lyrics_service.cpp
    src/models.cpp
    src/playback_clock.cpp
    src/player.cpp
    src/process.cpp
    src/ui.cpp
)

target_include_directories(terlg_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_compile_features(terlg_core PUBLIC cxx_std_17)
set_target_properties(terlg_core PROPERTIES
    CXX_EXTENSIONS OFF
)

target_compile_definitions(terlg_core PUBLIC
    _GNU_SOURCE
    TERLG_VERSION="${PROJECT_VERSION}"
)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(terlg_core PUBLIC
        -Wall
        -Wextra
        -Wpedantic
    )
    if(TERLG_REPRODUCIBLE_BUILD)
        target_compile_options(terlg_core PUBLIC
            "-ffile-prefix-map=${CMAKE_CURRENT_SOURCE_DIR}=."
        )
    endif()
endif()

target_link_libraries(terlg_core PUBLIC Threads::Threads)

add_executable(terlg src/main.cpp)
set_target_properties(terlg PROPERTIES
    CXX_EXTENSIONS OFF
)
target_link_libraries(terlg PRIVATE terlg_core)

if(TERLG_STATIC_LIBSTDCXX AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_link_options(terlg PRIVATE -static-libstdc++ -static-libgcc)
endif()

# Maintain backward-compatible binary alias alongside the primary 'terlg' executable
add_custom_command(TARGET terlg POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E create_symlink
        "$<TARGET_FILE_NAME:terlg>"
        "$<TARGET_FILE_DIR:terlg>/terminal-lyrics"
    COMMENT "Creating compatibility symlink terminal-lyrics -> terlg"
)

install(TARGETS terlg
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
)

if(TERLG_INSTALL_COMPLETIONS)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/shell/completions/terlg.bash")
        install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/shell/completions/terlg.bash"
            DESTINATION "${CMAKE_INSTALL_DATADIR}/bash-completion/completions"
            RENAME terlg
        )
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/shell/completions/terlg.fish")
        install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/shell/completions/terlg.fish"
            DESTINATION "${CMAKE_INSTALL_DATADIR}/fish/vendor_completions.d"
            RENAME terlg.fish
        )
    endif()
endif()

install(FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE"
    "${CMAKE_CURRENT_SOURCE_DIR}/README.md"
    DESTINATION "${CMAKE_INSTALL_DOCDIR}"
)

if(BUILD_TESTING AND TERLG_BUILD_TESTS)
    foreach(test_name IN ITEMS test_core test_loader test_lyrics test_player test_process test_ui)
        add_executable(c_${test_name} "tests/${test_name}.c")
        target_link_libraries(c_${test_name} PRIVATE terlg_c)
        add_test(NAME c_${test_name} COMMAND c_${test_name})
    endforeach()
    add_executable(c_test_terminal tests/test_terminal.c)
    target_link_libraries(c_test_terminal PRIVATE terlg_c)
    add_test(NAME c_test_terminal COMMAND c_test_terminal "$<TARGET_FILE:terlg-c>")
    add_test(NAME c_test_cli
        COMMAND sh "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_cli.sh" "$<TARGET_FILE:terlg-c>"
    )

    foreach(test_name IN ITEMS test_core test_loader test_process test_service test_ui)
        add_executable(${test_name} "tests/${test_name}.cpp")
        set_target_properties(${test_name} PROPERTIES CXX_EXTENSIONS OFF)
        target_link_libraries(${test_name} PRIVATE terlg_core)
        add_test(NAME ${test_name} COMMAND ${test_name})
    endforeach()

    add_executable(test_terminal tests/test_terminal.cpp)
    set_target_properties(test_terminal PROPERTIES CXX_EXTENSIONS OFF)
    target_link_libraries(test_terminal PRIVATE Threads::Threads)
    target_compile_features(test_terminal PRIVATE cxx_std_17)
    target_compile_definitions(test_terminal PRIVATE _GNU_SOURCE)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(test_terminal PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME test_terminal COMMAND test_terminal "$<TARGET_FILE:terlg>")

    add_test(NAME test_cli
        COMMAND sh "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_cli.sh" "$<TARGET_FILE:terlg>"
    )
endif()
