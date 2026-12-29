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
string(REGEX MATCH
    "#define MEL_ABI_VERSION[ \t]+([0-9]+)u?"
    _mel_abi_match "${MEL_VERSION_HEADER}")
if(NOT _mel_abi_match)
    message(FATAL_ERROR "Could not parse MEL_ABI_VERSION from include/mel.h")
endif()
set(MEL_ABI_VERSION "${CMAKE_MATCH_1}")

project(melos VERSION ${MEL_VERSION} LANGUAGES C)

# Source, test, example, header, manpage, and documentation lists live in one
# manifest shared with build.zig.
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/sources.manifest" _mel_manifest_lines)
foreach(_mel_line IN LISTS _mel_manifest_lines)
    string(STRIP "${_mel_line}" _mel_line)
    if(_mel_line STREQUAL "" OR _mel_line MATCHES "^#")
        continue()
    endif()
    if(NOT _mel_line MATCHES "^([A-Za-z0-9_]+)[ \t]+(.+)$")
        message(FATAL_ERROR "Malformed sources.manifest line: ${_mel_line}")
    endif()
    set(_mel_key "${CMAKE_MATCH_1}")
    string(REGEX REPLACE "[ \t]+" ";" _mel_items "${CMAKE_MATCH_2}")
    set(MEL_MANIFEST_${_mel_key} "${_mel_items}")
endforeach()

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    set(MEL_TOP_LEVEL ON)
else()
    set(MEL_TOP_LEVEL OFF)
endif()

option(BUILD_SHARED_LIBS "Build shared libraries" OFF)
option(MEL_ENABLE_SCORE "Build the optional generic step sequencer module" ON)
option(MEL_ENABLE_EFFECTS "Build the optional post-mix effects module" ON)
option(MEL_BUILD_TESTS "Build Melos tests" ${MEL_TOP_LEVEL})
option(MEL_BUILD_EXAMPLES "Build Melos examples" ${MEL_TOP_LEVEL})
option(MEL_BUILD_TOOLS "Build offline tools mel_bake and mel_bench (requires score and effects)" OFF)
option(MEL_ENABLE_ECHEIA "Build the optional Echeia renderer adapter" OFF)
set(MEL_ECHEIA_DIR "" CACHE PATH "Path to an Echeia source checkout")

# Compile-time capacities. Overrides are public compile definitions on the
# core target, so exported CMake targets and pkg-config carry them to consumers.
set(MEL_PUBLIC_CAPACITY_DEFS "")
macro(mel_capacity_option name default)
    set(${name} ${default} CACHE STRING "Compile-time ${name} capacity override")
    if(NOT "${${name}}" MATCHES "^[1-9][0-9]*$")
        message(FATAL_ERROR "${name} must be a positive integer")
    endif()
    if(NOT "${${name}}" STREQUAL "${default}")
        list(APPEND MEL_PUBLIC_CAPACITY_DEFS "${name}=${${name}}u")
    endif()
endmacro()

mel_capacity_option(MEL_MAX_VOICES 64)
mel_capacity_option(MEL_MAX_PATCHES 16)
mel_capacity_option(MEL_MAX_SAMPLES 8)
mel_capacity_option(MEL_MAX_PARTIALS 4)
mel_capacity_option(MEL_MAX_STEPS 32)
mel_capacity_option(MEL_MAX_TRACKS 8)
mel_capacity_option(MEL_GENERATOR_STATE_SIZE 4)
mel_capacity_option(MEL_EVENT_QUEUE_CAPACITY 256)
mel_capacity_option(MEL_PENDING_EVENTS 128)
mel_capacity_option(MEL_DRAIN_BUDGET 64)
mel_capacity_option(MEL_SAMPLE_RATE_MIN 8000)
mel_capacity_option(MEL_SAMPLE_RATE_MAX 192000)
mel_capacity_option(MEL_DEFAULT_BLOCK_FRAMES 64)

if(MEL_MAX_STEPS GREATER 32)
    message(FATAL_ERROR "MEL_MAX_STEPS cannot exceed 32")
endif()
if(MEL_EVENT_QUEUE_CAPACITY LESS 2)
    message(FATAL_ERROR "MEL_EVENT_QUEUE_CAPACITY must be at least 2")
endif()
math(EXPR _mel_queue_mod "${MEL_EVENT_QUEUE_CAPACITY} & (${MEL_EVENT_QUEUE_CAPACITY} - 1)")
if(NOT _mel_queue_mod EQUAL 0)
    message(FATAL_ERROR "MEL_EVENT_QUEUE_CAPACITY must be a power of two")
endif()
if(MEL_SAMPLE_RATE_MIN GREATER MEL_SAMPLE_RATE_MAX)
    message(FATAL_ERROR "MEL_SAMPLE_RATE_MIN must not exceed MEL_SAMPLE_RATE_MAX")
endif()

set(MEL_CORE_SOURCES ${MEL_MANIFEST_core})

function(mel_configure_target target)
    target_compile_features(${target} PUBLIC c_std_11)
    set_target_properties(${target} PROPERTIES
        C_STANDARD 11
        C_STANDARD_REQUIRED YES
        C_EXTENSIONS NO
        POSITION_INDEPENDENT_CODE ON
    )
    if(BUILD_SHARED_LIBS)
        set_target_properties(${target} PROPERTIES
            C_VISIBILITY_PRESET hidden
            VISIBILITY_INLINES_HIDDEN YES
        )
    endif()
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /WX)
        if(CMAKE_C_COMPILER_ID STREQUAL "MSVC")
            target_compile_options(${target} PRIVATE /experimental:c11atomics)
        endif()
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endfunction()

add_library(melos ${MEL_CORE_SOURCES})
add_library(mel::melos ALIAS melos)
mel_configure_target(melos)
target_include_directories(melos PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
if(MEL_PUBLIC_CAPACITY_DEFS)
    target_compile_definitions(melos PUBLIC ${MEL_PUBLIC_CAPACITY_DEFS})
endif()
if(BUILD_SHARED_LIBS)
    target_compile_definitions(melos PRIVATE MEL_CORE_BUILDING_SHARED)
    target_compile_definitions(melos INTERFACE MEL_USING_SHARED)
endif()
if(NOT MSVC)
    target_link_libraries(melos PUBLIC m)
endif()

set(MEL_INSTALL_TARGETS melos)
set(MEL_INSTALL_PUBLIC_HEADERS ${MEL_MANIFEST_header_core})
set(MEL_INSTALL_MAN_PAGES ${MEL_MANIFEST_man_core})
set(MEL_INSTALL_EXAMPLES ${MEL_MANIFEST_examples_core})

if(MEL_ENABLE_SCORE)
    add_library(mel_score ${MEL_MANIFEST_score})
    add_library(mel::mel_score ALIAS mel_score)
    mel_configure_target(mel_score)
    target_include_directories(mel_score PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
        PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src"
    )
    target_link_libraries(mel_score PUBLIC melos)
    if(BUILD_SHARED_LIBS)
        target_compile_definitions(mel_score PRIVATE MEL_SCORE_BUILDING_SHARED)
        target_compile_definitions(mel_score INTERFACE MEL_USING_SHARED)
    endif()
    list(APPEND MEL_INSTALL_TARGETS mel_score)
    list(APPEND MEL_INSTALL_PUBLIC_HEADERS ${MEL_MANIFEST_header_score})
    list(APPEND MEL_INSTALL_MAN_PAGES ${MEL_MANIFEST_man_score})
endif()

if(MEL_ENABLE_EFFECTS)
    add_library(mel_effects ${MEL_MANIFEST_effects})
    add_library(mel::mel_effects ALIAS mel_effects)
    mel_configure_target(mel_effects)
    target_include_directories(mel_effects PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
        PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src"
    )
    target_link_libraries(mel_effects PUBLIC melos)
    if(BUILD_SHARED_LIBS)
        target_compile_definitions(mel_effects PRIVATE MEL_EFFECTS_BUILDING_SHARED)
        target_compile_definitions(mel_effects INTERFACE MEL_USING_SHARED)
    endif()
    list(APPEND MEL_INSTALL_TARGETS mel_effects)
    list(APPEND MEL_INSTALL_PUBLIC_HEADERS ${MEL_MANIFEST_header_effects})
    list(APPEND MEL_INSTALL_MAN_PAGES ${MEL_MANIFEST_man_effects})
endif()

if(MEL_ENABLE_SCORE AND MEL_ENABLE_EFFECTS)
    list(APPEND MEL_INSTALL_EXAMPLES ${MEL_MANIFEST_examples_score_effects})
endif()

if(MEL_ENABLE_ECHEIA)
    if(NOT MEL_ECHEIA_DIR)
        message(FATAL_ERROR "MEL_ENABLE_ECHEIA=ON requires MEL_ECHEIA_DIR pointing at an Echeia checkout")
    endif()
    if(NOT EXISTS "${MEL_ECHEIA_DIR}/CMakeLists.txt")
        message(FATAL_ERROR "Echeia CMakeLists.txt not found in MEL_ECHEIA_DIR=${MEL_ECHEIA_DIR}")
    endif()
    set(ECHEIA_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(ECHEIA_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(ECHEIA_ENABLE_PIPEWIRE OFF CACHE STRING "" FORCE)
    set(ECHEIA_ENABLE_ALSA OFF CACHE STRING "" FORCE)
    add_subdirectory("${MEL_ECHEIA_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/echeia_dep" EXCLUDE_FROM_ALL)

    add_library(mel_echeia ${MEL_MANIFEST_echeia})
    add_library(mel::mel_echeia ALIAS mel_echeia)
    mel_configure_target(mel_echeia)
    target_include_directories(mel_echeia PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/integrations/echeia>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    )
    target_link_libraries(mel_echeia PUBLIC
        melos
        $<BUILD_INTERFACE:echeia>
        $<INSTALL_INTERFACE:echeia::echeia>
    )
    if(BUILD_SHARED_LIBS)
        target_compile_definitions(mel_echeia PRIVATE MEL_ECHEIA_BUILDING_SHARED)
        target_compile_definitions(mel_echeia INTERFACE MEL_USING_SHARED)
    endif()
    list(APPEND MEL_INSTALL_PUBLIC_HEADERS ${MEL_MANIFEST_header_echeia})
    list(APPEND MEL_INSTALL_MAN_PAGES ${MEL_MANIFEST_man_echeia})
    list(APPEND MEL_INSTALL_EXAMPLES ${MEL_MANIFEST_examples_echeia})
endif()

if(MEL_BUILD_TOOLS)
    if(NOT MEL_ENABLE_SCORE OR NOT MEL_ENABLE_EFFECTS)
        message(FATAL_ERROR "MEL_BUILD_TOOLS=ON requires MEL_ENABLE_SCORE=ON and MEL_ENABLE_EFFECTS=ON")
    endif()
    add_executable(mel_bake ${MEL_MANIFEST_tool_bake})
    mel_configure_target(mel_bake)
    target_link_libraries(mel_bake PRIVATE mel_score mel_effects melos)

    add_executable(mel_bench ${MEL_MANIFEST_tool_bench})
    mel_configure_target(mel_bench)
    target_link_libraries(mel_bench PRIVATE mel_effects melos)

    foreach(_mel_tool IN ITEMS mel_bake mel_bench)
        if(APPLE)
            if(IS_ABSOLUTE "${CMAKE_INSTALL_LIBDIR}")
                set_target_properties(${_mel_tool} PROPERTIES
                    INSTALL_RPATH "${CMAKE_INSTALL_LIBDIR}")
            else()
                set_target_properties(${_mel_tool} PROPERTIES
                    INSTALL_RPATH "@loader_path/../${CMAKE_INSTALL_LIBDIR}")
            endif()
        elseif(UNIX)
            if(IS_ABSOLUTE "${CMAKE_INSTALL_LIBDIR}")
                set_target_properties(${_mel_tool} PROPERTIES
                    INSTALL_RPATH "${CMAKE_INSTALL_LIBDIR}")
            else()
                set_target_properties(${_mel_tool} PROPERTIES
                    INSTALL_RPATH "$ORIGIN/../${CMAKE_INSTALL_LIBDIR}")
            endif()
        endif()
        install(TARGETS ${_mel_tool} RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    endforeach()
endif()

if(MEL_BUILD_EXAMPLES)
    add_executable(mel_example_minimal_synth ${MEL_MANIFEST_example_minimal})
    mel_configure_target(mel_example_minimal_synth)
    target_link_libraries(mel_example_minimal_synth PRIVATE melos)

    add_executable(mel_example_custom_generator ${MEL_MANIFEST_example_custom})
    mel_configure_target(mel_example_custom_generator)
    target_link_libraries(mel_example_custom_generator PRIVATE melos)

    if(MEL_ENABLE_SCORE AND MEL_ENABLE_EFFECTS)
        add_executable(mel_example_score_effects ${MEL_MANIFEST_example_score_effects})
        mel_configure_target(mel_example_score_effects)
        target_link_libraries(mel_example_score_effects PRIVATE mel_score mel_effects melos)
    endif()

    if(MEL_ENABLE_ECHEIA)
        add_executable(mel_example_echeia_adapter ${MEL_MANIFEST_example_echeia})
        mel_configure_target(mel_example_echeia_adapter)
        target_link_libraries(mel_example_echeia_adapter PRIVATE mel_echeia)
    endif()
endif()

if(MEL_BUILD_TESTS)
    enable_testing()

    add_executable(test_mel ${MEL_MANIFEST_test_mel})
    mel_configure_target(test_mel)
    target_link_libraries(test_mel PRIVATE melos)
    add_test(NAME test_mel COMMAND test_mel)

    add_executable(test_neutral_core ${MEL_MANIFEST_test_neutral_core})
    mel_configure_target(test_neutral_core)
    target_link_libraries(test_neutral_core PRIVATE melos)
    add_test(NAME test_neutral_core COMMAND test_neutral_core)

    if(MEL_ENABLE_SCORE)
        add_executable(test_score ${MEL_MANIFEST_test_score})
        mel_configure_target(test_score)
        target_link_libraries(test_score PRIVATE mel_score melos)
        add_test(NAME test_score COMMAND test_score)
    endif()

    if(MEL_ENABLE_EFFECTS)
        add_executable(test_effects ${MEL_MANIFEST_test_effects})
        mel_configure_target(test_effects)
        target_link_libraries(test_effects PRIVATE mel_effects melos)
        add_test(NAME test_effects COMMAND test_effects)
    endif()

    if(UNIX AND NOT APPLE AND NOT BUILD_SHARED_LIBS AND
       CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
        add_executable(test_no_alloc ${MEL_MANIFEST_test_no_alloc})
        mel_configure_target(test_no_alloc)
        target_link_libraries(test_no_alloc PRIVATE melos)
        if(MEL_ENABLE_SCORE)
            target_link_libraries(test_no_alloc PRIVATE mel_score)
            target_compile_definitions(test_no_alloc PRIVATE MEL_TEST_WITH_SCORE=1)
        endif()
        if(MEL_ENABLE_EFFECTS)
            target_link_libraries(test_no_alloc PRIVATE mel_effects)
            target_compile_definitions(test_no_alloc PRIVATE MEL_TEST_WITH_EFFECTS=1)
        endif()
        target_link_options(test_no_alloc PRIVATE
            "-Wl,--wrap=malloc"
            "-Wl,--wrap=calloc"
            "-Wl,--wrap=realloc"
            "-Wl,--wrap=free"
        )
        add_test(NAME test_no_alloc COMMAND test_no_alloc)
    endif()

    # Limits override test: compile core (and score when available) directly
    # with deliberately small capacities and verify mel_get_limits().
    set(MEL_LIMITS_TEST_DEFS
        MEL_MAX_VOICES=4
        MEL_MAX_PATCHES=3
        MEL_MAX_SAMPLES=2
        MEL_MAX_PARTIALS=2
        MEL_MAX_STEPS=8
        MEL_MAX_TRACKS=2
        MEL_GENERATOR_STATE_SIZE=2
        MEL_EVENT_QUEUE_CAPACITY=8
        MEL_PENDING_EVENTS=4
        MEL_DRAIN_BUDGET=2
        MEL_SAMPLE_RATE_MIN=6000
        MEL_SAMPLE_RATE_MAX=96000
        MEL_DEFAULT_BLOCK_FRAMES=16
    )
    set(MEL_LIMITS_TEST_SOURCES ${MEL_CORE_SOURCES} ${MEL_MANIFEST_test_limits_override})
    if(MEL_ENABLE_SCORE)
        list(APPEND MEL_LIMITS_TEST_SOURCES ${MEL_MANIFEST_score})
        list(APPEND MEL_LIMITS_TEST_DEFS MEL_TEST_WITH_SCORE=1)
    endif()
    add_executable(test_limits_override ${MEL_LIMITS_TEST_SOURCES})
    mel_configure_target(test_limits_override)
    target_compile_definitions(test_limits_override PRIVATE ${MEL_LIMITS_TEST_DEFS})
    target_include_directories(test_limits_override PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
    )
    if(NOT MSVC)
        target_link_libraries(test_limits_override PRIVATE m)
    endif()
    add_test(NAME test_limits_override COMMAND test_limits_override)

    if(MEL_ENABLE_ECHEIA)
        add_executable(test_mel_echeia ${MEL_MANIFEST_test_mel_echeia})
        mel_configure_target(test_mel_echeia)
        target_link_libraries(test_mel_echeia PRIVATE mel_echeia echeia)
        add_test(NAME test_mel_echeia COMMAND test_mel_echeia)
    endif()

    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(NAME docs_coverage
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_docs.py"
                "${CMAKE_CURRENT_SOURCE_DIR}"
        )
    endif()
    find_program(MANDOC_EXECUTABLE mandoc)
    if(MANDOC_EXECUTABLE)
        add_test(NAME man_lint
            COMMAND "${MANDOC_EXECUTABLE}" -Tlint -Werror
                "${CMAKE_CURRENT_SOURCE_DIR}/man/mel.3"
                "${CMAKE_CURRENT_SOURCE_DIR}/man/mel_score.3"
                "${CMAKE_CURRENT_SOURCE_DIR}/man/mel_effects.3"
                "${CMAKE_CURRENT_SOURCE_DIR}/man/mel_echeia.3"
        )
    endif()
endif()

if(BUILD_SHARED_LIBS)
    foreach(_mel_lib IN ITEMS melos mel_score mel_effects mel_echeia)
        if(TARGET ${_mel_lib})
            set_target_properties(${_mel_lib} PROPERTIES
                VERSION "${PROJECT_VERSION}"
                SOVERSION "${MEL_ABI_VERSION}")
            if(APPLE)
                set_target_properties(${_mel_lib} PROPERTIES
                    INSTALL_RPATH "@loader_path")
            elseif(UNIX)
                set_target_properties(${_mel_lib} PROPERTIES
                    INSTALL_RPATH "$ORIGIN")
            endif()
        endif()
    endforeach()
endif()

install(TARGETS ${MEL_INSTALL_TARGETS}
    EXPORT melosTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
)
if(MEL_ENABLE_ECHEIA)
    install(TARGETS mel_echeia
        EXPORT melosEcheiaTargets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
        INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
    )
endif()
install(FILES ${MEL_INSTALL_PUBLIC_HEADERS}
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(FILES ${MEL_MANIFEST_docs_main}
    DESTINATION "${CMAKE_INSTALL_DOCDIR}")
install(FILES ${MEL_MANIFEST_docs_sub}
    DESTINATION "${CMAKE_INSTALL_DOCDIR}/docs")
if(MEL_BUILD_EXAMPLES)
    install(FILES ${MEL_INSTALL_EXAMPLES}
        DESTINATION "${CMAKE_INSTALL_DOCDIR}/examples")
endif()
install(FILES ${MEL_INSTALL_MAN_PAGES}
    DESTINATION "${CMAKE_INSTALL_MANDIR}/man3")

set(MEL_CMAKE_INSTALL_DIR "${CMAKE_INSTALL_LIBDIR}/cmake/melos")
set(MEL_CONFIG_FIND_ECHEIA "")
if(MEL_ENABLE_ECHEIA)
    set(MEL_CONFIG_FIND_ECHEIA "find_dependency(echeia CONFIG)\n")
endif()
set(MEL_CONFIG_SCORE_FOUND FALSE)
if(MEL_ENABLE_SCORE)
    set(MEL_CONFIG_SCORE_FOUND TRUE)
endif()
set(MEL_CONFIG_EFFECTS_FOUND FALSE)
if(MEL_ENABLE_EFFECTS)
    set(MEL_CONFIG_EFFECTS_FOUND TRUE)
endif()
set(MEL_CONFIG_ECHEIA_FOUND FALSE)
if(MEL_ENABLE_ECHEIA)
    set(MEL_CONFIG_ECHEIA_FOUND TRUE)
endif()
configure_package_config_file(
    cmake/melosConfig.cmake.in
    "${CMAKE_CURRENT_BINARY_DIR}/melosConfig.cmake"
    INSTALL_DESTINATION "${MEL_CMAKE_INSTALL_DIR}"
)
if(PROJECT_VERSION_MAJOR EQUAL 0)
    set(MEL_CMAKE_COMPATIBILITY SameMinorVersion)
else()
    set(MEL_CMAKE_COMPATIBILITY SameMajorVersion)
endif()
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/melosConfigVersion.cmake"
    VERSION "${PROJECT_VERSION}"
    COMPATIBILITY "${MEL_CMAKE_COMPATIBILITY}"
)
install(EXPORT melosTargets
    FILE melosTargets.cmake
    NAMESPACE mel::
    DESTINATION "${MEL_CMAKE_INSTALL_DIR}"
)
if(MEL_ENABLE_ECHEIA)
    install(EXPORT melosEcheiaTargets
        FILE melosEcheiaTargets.cmake
        NAMESPACE mel::
        DESTINATION "${MEL_CMAKE_INSTALL_DIR}"
    )
endif()
install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/melosConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/melosConfigVersion.cmake"
    DESTINATION "${MEL_CMAKE_INSTALL_DIR}"
)

# Relocatable pkg-config metadata.
if(WIN32)
    set(_mel_pc_dir "${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_LIBDIR}/pkgconfig")
elseif(IS_ABSOLUTE "${CMAKE_INSTALL_LIBDIR}")
    set(_mel_pc_dir "${CMAKE_INSTALL_LIBDIR}/pkgconfig")
else()
    set(_mel_pc_dir "${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_LIBDIR}/pkgconfig")
endif()
file(RELATIVE_PATH MEL_PC_PREFIX_REL "${_mel_pc_dir}" "${CMAKE_INSTALL_PREFIX}")
string(REGEX REPLACE "/$" "" MEL_PC_PREFIX_REL "${MEL_PC_PREFIX_REL}")
set(MEL_PC_PREFIX "\${pcfiledir}/${MEL_PC_PREFIX_REL}")
if(IS_ABSOLUTE "${CMAKE_INSTALL_LIBDIR}")
    set(MEL_PC_LIBDIR "${CMAKE_INSTALL_LIBDIR}")
else()
    set(MEL_PC_LIBDIR "\${prefix}/${CMAKE_INSTALL_LIBDIR}")
endif()
if(IS_ABSOLUTE "${CMAKE_INSTALL_INCLUDEDIR}")
    set(MEL_PC_INCLUDEDIR "${CMAKE_INSTALL_INCLUDEDIR}")
else()
    set(MEL_PC_INCLUDEDIR "\${prefix}/${CMAKE_INSTALL_INCLUDEDIR}")
endif()
set(MEL_PC_LIBS "-L\${libdir}")
if(MEL_ENABLE_EFFECTS)
    string(APPEND MEL_PC_LIBS " -lmel_effects")
endif()
if(MEL_ENABLE_SCORE)
    string(APPEND MEL_PC_LIBS " -lmel_score")
endif()
string(APPEND MEL_PC_LIBS " -lmelos")
set(MEL_PC_REQUIRES "")
set(MEL_PC_LIBS_PRIVATE "")
if(NOT MSVC)
    set(MEL_PC_LIBS_PRIVATE "-lm")
endif()
set(MEL_PC_CFLAGS "-I\${includedir}")
foreach(_def IN LISTS MEL_PUBLIC_CAPACITY_DEFS)
    string(APPEND MEL_PC_CFLAGS " -D${_def}")
endforeach()
if(BUILD_SHARED_LIBS)
    string(APPEND MEL_PC_CFLAGS " -DMEL_USING_SHARED")
endif()
configure_file(cmake/melos.pc.in melos.pc @ONLY)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/melos.pc"
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/pkgconfig")
if(MEL_ENABLE_ECHEIA)
    configure_file(cmake/mel_echeia.pc.in mel_echeia.pc @ONLY)
    install(FILES "${CMAKE_CURRENT_BINARY_DIR}/mel_echeia.pc"
        DESTINATION "${CMAKE_INSTALL_LIBDIR}/pkgconfig")
endif()
