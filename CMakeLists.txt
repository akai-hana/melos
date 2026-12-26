# SPDX-License-Identifier: MPL-2.0
cmake_minimum_required(VERSION 3.16)

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/include/melos.h" MELOS_VERSION_HEADER)
foreach(_part MAJOR MINOR PATCH)
    string(REGEX MATCH
        "#define MELOS_VERSION_${_part}[ \t]+([0-9]+)"
        _match "${MELOS_VERSION_HEADER}")
    if(NOT _match)
        message(FATAL_ERROR "Could not parse MELOS_VERSION_${_part} from include/melos.h")
    endif()
    set(MELOS_VERSION_${_part} "${CMAKE_MATCH_1}")
endforeach()
set(MELOS_VERSION
    "${MELOS_VERSION_MAJOR}.${MELOS_VERSION_MINOR}.${MELOS_VERSION_PATCH}")

project(melos VERSION ${MELOS_VERSION} LANGUAGES C)

include(GNUInstallDirs)

set(MELOS_BUILD_TESTS_DEFAULT ON)
set(MELOS_BUILD_TOOLS_DEFAULT ON)
option(MELOS_BUILD_TESTS "Build Melos tests" ${MELOS_BUILD_TESTS_DEFAULT})
option(MELOS_BUILD_TOOLS "Build Melos offline tools" ${MELOS_BUILD_TOOLS_DEFAULT})
option(MELOS_ENABLE_ECHEIA "Build the optional Echeia renderer adapter" OFF)
option(MELOS_ENABLE_STEAM_AUDIO "Compile the optional Steam Audio module contract" OFF)
set(MELOS_ECHEIA_DIR "" CACHE PATH "Path to an Echeia source checkout")
set(MELOS_STEAM_AUDIO_DIR "" CACHE PATH "Path containing Steam Audio phonon.h")

set(MELOS_CORE_SOURCES
    src/melos_runtime.c
    src/melos_dsp.c
)

add_library(melos STATIC ${MELOS_CORE_SOURCES})
add_library(melos::melos ALIAS melos)
target_compile_features(melos PUBLIC c_std_11)
set_target_properties(melos PROPERTIES
    C_STANDARD 11
    C_STANDARD_REQUIRED YES
    C_EXTENSIONS NO
    POSITION_INDEPENDENT_CODE ON
)
target_include_directories(melos PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
if(MSVC)
    target_compile_options(melos PRIVATE /W4)
    if(CMAKE_C_COMPILER_ID STREQUAL "MSVC")
        target_compile_options(melos PRIVATE /experimental:c11atomics)
    endif()
else()
    target_compile_options(melos PRIVATE -Wall -Wextra -Wpedantic)
    target_link_libraries(melos PUBLIC m)
endif()

install(TARGETS melos ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
install(FILES include/melos.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(FILES LICENSE README.md DESTINATION "${CMAKE_INSTALL_DOCDIR}")

# Optional Steam Audio module contract. The core library above never includes
# Steam Audio headers or sources.
add_library(melos_steam STATIC integrations/steam/melos_steam.c)
target_compile_features(melos_steam PUBLIC c_std_11)
set_target_properties(melos_steam PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
target_include_directories(melos_steam PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/integrations/steam>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
target_link_libraries(melos_steam PUBLIC melos)
if(NOT MSVC)
    target_compile_options(melos_steam PRIVATE -Wall -Wextra -Wpedantic)
endif()
if(MELOS_ENABLE_STEAM_AUDIO)
    if(NOT MELOS_STEAM_AUDIO_DIR)
        message(FATAL_ERROR "MELOS_ENABLE_STEAM_AUDIO=ON requires MELOS_STEAM_AUDIO_DIR pointing at phonon.h")
    endif()
    if(NOT EXISTS "${MELOS_STEAM_AUDIO_DIR}/phonon.h")
        message(FATAL_ERROR "phonon.h not found in MELOS_STEAM_AUDIO_DIR=${MELOS_STEAM_AUDIO_DIR}")
    endif()
    target_compile_definitions(melos_steam PRIVATE MELOS_ENABLE_STEAM_AUDIO=1)
    target_include_directories(melos_steam PRIVATE "${MELOS_STEAM_AUDIO_DIR}")
endif()
install(FILES integrations/steam/melos_steam.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})

# Optional Echeia adapter. Echeia is included only by this target.
if(MELOS_ENABLE_ECHEIA)
    if(NOT MELOS_ECHEIA_DIR)
        message(FATAL_ERROR "MELOS_ENABLE_ECHEIA=ON requires MELOS_ECHEIA_DIR pointing at an Echeia checkout")
    endif()
    set(ECHEIA_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(ECHEIA_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(ECHEIA_ENABLE_PIPEWIRE OFF CACHE STRING "" FORCE)
    set(ECHEIA_ENABLE_ALSA OFF CACHE STRING "" FORCE)
    add_subdirectory("${MELOS_ECHEIA_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/echeia_dep" EXCLUDE_FROM_ALL)
    add_library(melos_echeia STATIC integrations/echeia/melos_echeia.c)
    target_compile_features(melos_echeia PUBLIC c_std_11)
    set_target_properties(melos_echeia PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
    target_include_directories(melos_echeia PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/integrations/echeia>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    )
    target_link_libraries(melos_echeia PUBLIC melos PRIVATE echeia)
    if(NOT MSVC)
        target_compile_options(melos_echeia PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    install(FILES integrations/echeia/melos_echeia.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
endif()

if(MELOS_BUILD_TOOLS)
    add_executable(melos_bake tools/melos_bake.c)
    target_link_libraries(melos_bake PRIVATE melos)
    if(NOT MSVC)
        target_compile_options(melos_bake PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endif()

if(MELOS_BUILD_TESTS)
    enable_testing()
    add_executable(test_melos tests/test_melos.c)
    target_link_libraries(test_melos PRIVATE melos)
    if(NOT MSVC)
        target_compile_options(test_melos PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME test_melos COMMAND test_melos)

    add_executable(test_melos_modules tests/test_melos_modules.c)
    target_link_libraries(test_melos_modules PRIVATE melos_steam)
    if(NOT MSVC)
        target_compile_options(test_melos_modules PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME test_melos_modules COMMAND test_melos_modules)

    if(UNIX AND NOT APPLE AND CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
        add_executable(test_melos_no_alloc tests/test_no_alloc.c)
        target_link_libraries(test_melos_no_alloc PRIVATE melos)
        target_link_options(test_melos_no_alloc PRIVATE
            "-Wl,--wrap=malloc"
            "-Wl,--wrap=calloc"
            "-Wl,--wrap=realloc"
            "-Wl,--wrap=free"
        )
        add_test(NAME test_melos_no_alloc COMMAND test_melos_no_alloc)
    endif()

    if(MELOS_ENABLE_ECHEIA)
        add_executable(test_melos_echeia tests/test_melos_echeia.c)
        target_link_libraries(test_melos_echeia PRIVATE melos_echeia echeia)
        if(NOT MSVC)
            target_compile_options(test_melos_echeia PRIVATE -Wall -Wextra -Wpedantic)
        endif()
        add_test(NAME test_melos_echeia COMMAND test_melos_echeia)
    endif()
endif()
