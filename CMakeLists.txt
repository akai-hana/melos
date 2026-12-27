# SPDX-License-Identifier: MPL-2.0
cmake_minimum_required(VERSION 3.16)

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/include/mel.h" MEL_VERSION_HEADER)
foreach(_part MAJOR MINOR PATCH)
    string(REGEX MATCH
        "#define MEL_VERSION_${_part}[ \t]+([0-9]+)"
        _match "${MEL_VERSION_HEADER}")
    if(NOT _match)
        message(FATAL_ERROR "Could not parse MEL_VERSION_${_part} from include/mel.h")
    endif()
    set(MEL_VERSION_${_part} "${CMAKE_MATCH_1}")
endforeach()
set(MEL_VERSION
    "${MEL_VERSION_MAJOR}.${MEL_VERSION_MINOR}.${MEL_VERSION_PATCH}")

project(melos VERSION ${MEL_VERSION} LANGUAGES C)

include(GNUInstallDirs)

set(MEL_BUILD_TESTS_DEFAULT ON)
set(MEL_BUILD_TOOLS_DEFAULT ON)
option(MEL_BUILD_TESTS "Build Melos tests" ${MEL_BUILD_TESTS_DEFAULT})
option(MEL_BUILD_TOOLS "Build Melos offline tools" ${MEL_BUILD_TOOLS_DEFAULT})
option(MEL_ENABLE_ECHEIA "Build the optional Echeia renderer adapter" OFF)
option(MEL_ENABLE_STEAM_AUDIO "Compile the optional Steam Audio module contract" OFF)
set(MEL_ECHEIA_DIR "" CACHE PATH "Path to an Echeia source checkout")
set(MEL_STEAM_AUDIO_DIR "" CACHE PATH "Path containing Steam Audio phonon.h")

set(MEL_CORE_SOURCES
    src/mel_runtime.c
    src/mel_dsp.c
)

add_library(melos STATIC ${MEL_CORE_SOURCES})
add_library(mel::melos ALIAS melos)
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
install(FILES include/mel.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(FILES LICENSE README.md CHANGELOG.md DESTINATION "${CMAKE_INSTALL_DOCDIR}")

# Optional Steam Audio module contract. The core library above never includes
# Steam Audio headers or sources.
add_library(mel_steam STATIC integrations/steam/mel_steam.c)
target_compile_features(mel_steam PUBLIC c_std_11)
set_target_properties(mel_steam PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
target_include_directories(mel_steam PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/integrations/steam>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
target_link_libraries(mel_steam PUBLIC melos)
if(NOT MSVC)
    target_compile_options(mel_steam PRIVATE -Wall -Wextra -Wpedantic)
endif()
if(MEL_ENABLE_STEAM_AUDIO)
    if(NOT MEL_STEAM_AUDIO_DIR)
        message(FATAL_ERROR "MEL_ENABLE_STEAM_AUDIO=ON requires MEL_STEAM_AUDIO_DIR pointing at phonon.h")
    endif()
    if(NOT EXISTS "${MEL_STEAM_AUDIO_DIR}/phonon.h")
        message(FATAL_ERROR "phonon.h not found in MEL_STEAM_AUDIO_DIR=${MEL_STEAM_AUDIO_DIR}")
    endif()
    target_compile_definitions(mel_steam PRIVATE MEL_ENABLE_STEAM_AUDIO=1)
    target_include_directories(mel_steam PRIVATE "${MEL_STEAM_AUDIO_DIR}")
endif()
install(FILES integrations/steam/mel_steam.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})

# Optional Echeia adapter. Echeia is included only by this target.
if(MEL_ENABLE_ECHEIA)
    if(NOT MEL_ECHEIA_DIR)
        message(FATAL_ERROR "MEL_ENABLE_ECHEIA=ON requires MEL_ECHEIA_DIR pointing at an Echeia checkout")
    endif()
    set(ECHEIA_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(ECHEIA_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(ECHEIA_ENABLE_PIPEWIRE OFF CACHE STRING "" FORCE)
    set(ECHEIA_ENABLE_ALSA OFF CACHE STRING "" FORCE)
    add_subdirectory("${MEL_ECHEIA_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/echeia_dep" EXCLUDE_FROM_ALL)
    add_library(mel_echeia STATIC integrations/echeia/mel_echeia.c)
    target_compile_features(mel_echeia PUBLIC c_std_11)
    set_target_properties(mel_echeia PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
    target_include_directories(mel_echeia PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/integrations/echeia>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    )
    target_link_libraries(mel_echeia PUBLIC melos PRIVATE echeia)
    if(NOT MSVC)
        target_compile_options(mel_echeia PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    install(FILES integrations/echeia/mel_echeia.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
endif()

if(MEL_BUILD_TOOLS)
    add_executable(mel_bake tools/mel_bake.c)
    target_link_libraries(mel_bake PRIVATE melos)
    if(NOT MSVC)
        target_compile_options(mel_bake PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endif()

if(MEL_BUILD_TESTS)
    enable_testing()
    add_executable(test_mel tests/test_mel.c)
    target_link_libraries(test_mel PRIVATE melos)
    if(NOT MSVC)
        target_compile_options(test_mel PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME test_mel COMMAND test_mel)

    add_executable(test_mel_modules tests/test_mel_modules.c)
    target_link_libraries(test_mel_modules PRIVATE mel_steam)
    if(NOT MSVC)
        target_compile_options(test_mel_modules PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME test_mel_modules COMMAND test_mel_modules)

    if(UNIX AND NOT APPLE AND CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
        add_executable(test_mel_no_alloc tests/test_no_alloc.c)
        target_link_libraries(test_mel_no_alloc PRIVATE melos)
        target_link_options(test_mel_no_alloc PRIVATE
            "-Wl,--wrap=malloc"
            "-Wl,--wrap=calloc"
            "-Wl,--wrap=realloc"
            "-Wl,--wrap=free"
        )
        add_test(NAME test_mel_no_alloc COMMAND test_mel_no_alloc)
    endif()

    if(MEL_ENABLE_ECHEIA)
        add_executable(test_mel_echeia tests/test_mel_echeia.c)
        target_link_libraries(test_mel_echeia PRIVATE mel_echeia echeia)
        if(NOT MSVC)
            target_compile_options(test_mel_echeia PRIVATE -Wall -Wextra -Wpedantic)
        endif()
        add_test(NAME test_mel_echeia COMMAND test_mel_echeia)
    endif()
endif()
