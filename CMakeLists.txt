cmake_minimum_required(VERSION 3.16)

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/VERSION"
)
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" TERLG_VERSION_RAW)
string(STRIP "${TERLG_VERSION_RAW}" TERLG_VERSION)

project(terlg
    VERSION ${TERLG_VERSION}
    DESCRIPTION "Lightweight Linux terminal MPRIS synchronized lyrics viewer"
    LANGUAGES C
)

if(NOT CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    message(FATAL_ERROR "TERLG supports GCC and Clang, not ${CMAKE_C_COMPILER_ID}.")
endif()

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Debug or Release" FORCE)
endif()

include(GNUInstallDirs)
include(CTest)

option(TERLG_BUILD_TESTS "Build TERLG unit and integration tests" ON)
option(TERLG_REPRODUCIBLE_BUILD "Enable reproducible build flags (-ffile-prefix-map)" OFF)
option(TERLG_INSTALL_COMPLETIONS "Install Bash and Fish shell completions" ON)
set(TERLG_SANITIZE "" CACHE STRING "Sanitizers to enable, e.g. address,undefined or thread")

set(THREADS_PREFER_PTHREAD_FLAG ON)
find_package(Threads REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(DBUS REQUIRED IMPORTED_TARGET dbus-1)

# Settings shared by the application and its tests. The standard is a plain
# flag because C_STANDARD 17 needs CMake 3.21.
add_library(terlg_options INTERFACE)
target_include_directories(terlg_options INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_definitions(terlg_options INTERFACE
    _GNU_SOURCE
    TERLG_VERSION="${PROJECT_VERSION}"
)
target_compile_options(terlg_options INTERFACE
    -std=c17
    -Wall
    -Wextra
    -Wpedantic
    -Wshadow
    -Wstrict-prototypes
    -Wmissing-prototypes
    -Wformat=2
    -Wvla
)
target_link_libraries(terlg_options INTERFACE Threads::Threads m)
if(TERLG_REPRODUCIBLE_BUILD)
    target_compile_options(terlg_options INTERFACE
        "-ffile-prefix-map=${CMAKE_CURRENT_SOURCE_DIR}=."
    )
endif()
if(TERLG_SANITIZE)
    target_compile_options(terlg_options INTERFACE
        "-fsanitize=${TERLG_SANITIZE}" -fno-omit-frame-pointer
    )
    target_link_options(terlg_options INTERFACE "-fsanitize=${TERLG_SANITIZE}")
endif()

# Everything except main(), so that tests can link it.
add_library(terlg_core STATIC
    src/app.c
    src/config/config.c
    src/lyrics/http.c
    src/lyrics/json.c
    src/lyrics/loader.c
    src/lyrics/lrc.c
    src/lyrics/lyrics.c
    src/lyrics/search.c
    src/player/mpris.c
    src/player/playback_clock.c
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
target_link_libraries(terlg_core PUBLIC terlg_options PkgConfig::DBUS)

add_executable(terlg src/main.c)
target_link_libraries(terlg PRIVATE terlg_core)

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
    add_executable(mock_player tests/mock_player.c)
    target_link_libraries(mock_player PRIVATE terlg_options PkgConfig::DBUS)
    foreach(test_name IN ITEMS
        test_core test_loader test_lyrics test_mpris test_process test_terminal test_ui
    )
        add_executable(${test_name} "tests/${test_name}.c")
        target_link_libraries(${test_name} PRIVATE terlg_core)
    endforeach()
    foreach(test_name IN ITEMS test_core test_loader test_process test_ui)
        add_test(NAME ${test_name} COMMAND ${test_name})
    endforeach()
    # Two halves, because the slow one mostly waits for retries.
    add_test(NAME test_lyrics COMMAND test_lyrics fast)
    add_test(NAME test_lyrics_retries COMMAND test_lyrics slow)
    # These start a private D-Bus daemon, and are skipped when there is none.
    add_test(NAME test_mpris COMMAND test_mpris "$<TARGET_FILE:mock_player>")
    add_test(NAME test_terminal
        COMMAND test_terminal "$<TARGET_FILE:mock_player>" "$<TARGET_FILE:terlg>"
    )
    set_tests_properties(test_mpris test_terminal PROPERTIES SKIP_RETURN_CODE 77)
    if(TERLG_SANITIZE MATCHES "thread")
        set_tests_properties(test_mpris test_terminal PROPERTIES
            ENVIRONMENT "TSAN_OPTIONS=suppressions=${CMAKE_CURRENT_SOURCE_DIR}/tests/tsan.supp"
        )
    endif()
    add_test(NAME test_cli
        COMMAND sh "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_cli.sh" "$<TARGET_FILE:terlg>"
    )
endif()
