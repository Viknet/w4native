cmake_minimum_required(VERSION 3.20)
project(w4native VERSION 0.2.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(W4N_SDL3 "Build the SDL3 frontend" ON)
option(W4N_SYSTEM_SDL3 "Use the system SDL3 instead of third_party/SDL (static)" ON)

if (NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif ()

# No fused multiply-add: ARM (and x86 with -march=native) would otherwise fuse
# a*b+c in the APU's float math and change the audio, so hashes and sound
# would differ between machines. Also at link time, for LTO code generation.
if (CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options(-ffp-contract=off)
    add_link_options(-ffp-contract=off)
endif ()

# LTO in release builds
if (CMAKE_BUILD_TYPE STREQUAL "Release" OR CMAKE_BUILD_TYPE STREQUAL "MinSizeRel")
    include(CheckIPOSupported)
    check_ipo_supported(RESULT W4N_IPO OUTPUT W4N_IPO_MSG)
    if (W4N_IPO)
        set(CMAKE_INTERPROCEDURAL_OPTIMIZATION ON)
    endif ()
endif ()

# ---------------------------------------------------------------------------
# Upstream WASM-4 core + wasm3 (third_party/wasm4, pinned submodule)
# ---------------------------------------------------------------------------
set(W4_NATIVE ${CMAKE_SOURCE_DIR}/third_party/wasm4/runtimes/native)
if (NOT EXISTS ${W4_NATIVE}/vendor/wasm3/source/wasm3.h)
    message(FATAL_ERROR "Run: git submodule update --init third_party/wasm4 && "
        "git -C third_party/wasm4 submodule update --init runtimes/native/vendor/wasm3")
endif ()

file(GLOB WASM3_SOURCES ${W4_NATIVE}/vendor/wasm3/source/*.c)
# m3_compile.c (+ m3_exec.h next to it) with a fix and a loop interrupt, see cmake/PatchWasm3.cmake
set(W3_COMPILE_SRC ${W4_NATIVE}/vendor/wasm3/source/m3_compile.c)
set(W3_COMPILE_FIXED ${CMAKE_BINARY_DIR}/wasm3/m3_compile.c)
execute_process(COMMAND ${CMAKE_COMMAND} -DSRC=${W3_COMPILE_SRC} -DDST=${W3_COMPILE_FIXED}
    -P ${CMAKE_SOURCE_DIR}/cmake/PatchWasm3.cmake COMMAND_ERROR_IS_FATAL ANY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${W3_COMPILE_SRC}
    ${W4_NATIVE}/vendor/wasm3/source/m3_exec.h ${CMAKE_SOURCE_DIR}/cmake/PatchWasm3.cmake)
list(REMOVE_ITEM WASM3_SOURCES ${W3_COMPILE_SRC})
list(APPEND WASM3_SOURCES ${W3_COMPILE_FIXED})
add_library(w4core STATIC
    ${W4_NATIVE}/src/runtime.c
    ${W4_NATIVE}/src/apu.c
    ${W4_NATIVE}/src/framebuffer.c
    ${W4_NATIVE}/src/util.c
    ${W4_NATIVE}/src/backend/wasm_wasm3.c
    ${WASM3_SOURCES}
    src/common/bundle.c
    src/common/cart.c
    src/common/hashrun.c
    src/common/palette.c)
set_source_files_properties(src/common/bundle.c src/common/cart.c src/common/hashrun.c src/common/palette.c PROPERTIES COMPILE_OPTIONS "-Wall;-Wextra")
target_include_directories(w4core PUBLIC
    ${W4_NATIVE}/src
    ${W4_NATIVE}/vendor/wasm3/source
    src/common)
find_library(MATH_LIB m)
if (MATH_LIB)
    target_link_libraries(w4core PUBLIC ${MATH_LIB})
endif ()
# Third-party code: don't drown our warnings in theirs.
set_source_files_properties(${WASM3_SOURCES}
    ${W4_NATIVE}/src/runtime.c ${W4_NATIVE}/src/apu.c ${W4_NATIVE}/src/framebuffer.c
    ${W4_NATIVE}/src/util.c ${W4_NATIVE}/src/backend/wasm_wasm3.c
    PROPERTIES COMPILE_OPTIONS "-w")

set(W4N_WARNINGS "")
if (CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    set(W4N_WARNINGS -Wall -Wextra -Wno-unused-parameter)   # our sources only
    if (CMAKE_BUILD_TYPE STREQUAL "MinSizeRel")
        add_compile_options(-ffunction-sections -fdata-sections)
        if (APPLE)
            add_link_options(-Wl,-dead_strip)
        else ()
            add_link_options(-Wl,--gc-sections -s)
        endif ()
    endif ()
endif ()

# ---------------------------------------------------------------------------
# Headless runner (tests, golden hashes)
# ---------------------------------------------------------------------------
add_executable(w4native-headless src/headless/main.c)
target_link_libraries(w4native-headless PRIVATE w4core)
target_compile_options(w4native-headless PRIVATE ${W4N_WARNINGS})

# ---------------------------------------------------------------------------
# SDL3 frontend
# ---------------------------------------------------------------------------
if (W4N_SDL3)
    if (W4N_SYSTEM_SDL3)
        find_package(SDL3 REQUIRED CONFIG)
    else ()
        set(SDL_SHARED OFF CACHE BOOL "" FORCE)
        set(SDL_STATIC ON CACHE BOOL "" FORCE)
        set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
        foreach (sub CAMERA SENSOR HAPTIC POWER DIALOG GPU RENDER_GPU TRAY)
            set(SDL_${sub} OFF CACHE BOOL "" FORCE)
        endforeach ()
        add_subdirectory(third_party/SDL EXCLUDE_FROM_ALL)
    endif ()
    file(GLOB W4N_PALETTES ${CMAKE_SOURCE_DIR}/palettes/*.hex)
    add_executable(w4native src/sdl3/main.c)
    target_link_libraries(w4native PRIVATE w4core SDL3::SDL3)
    target_compile_options(w4native PRIVATE ${W4N_WARNINGS})
    target_compile_definitions(w4native PRIVATE W4N_VERSION="${PROJECT_VERSION}")
    if (APPLE)
        # Universal binary: -DCMAKE_OSX_ARCHITECTURES="x86_64;arm64"
        # Palettes go to Contents/Resources/palettes (SDL_GetBasePath() there).
        target_sources(w4native PRIVATE ${W4N_PALETTES})
        set_source_files_properties(${W4N_PALETTES} PROPERTIES MACOSX_PACKAGE_LOCATION Resources/palettes)
        set_target_properties(w4native PROPERTIES
            MACOSX_BUNDLE TRUE
            MACOSX_BUNDLE_BUNDLE_NAME "w4native"
            MACOSX_BUNDLE_GUI_IDENTIFIER "io.github.viknet.w4native"
            MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
            MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}")
        install(TARGETS w4native BUNDLE DESTINATION .)
    else ()
        # Palettes next to the binary in the build tree, so it runs in place.
        add_custom_command(TARGET w4native POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/palettes $<TARGET_FILE_DIR:w4native>/palettes)
        include(GNUInstallDirs)
        install(TARGETS w4native RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
        install(FILES ${W4N_PALETTES} palettes/CREDITS.md DESTINATION ${CMAKE_INSTALL_DATADIR}/w4native/palettes)
        install(FILES LICENSE THIRD_PARTY_NOTICES.md README.md DESTINATION ${CMAKE_INSTALL_DOCDIR})
    endif ()
endif ()

# ---------------------------------------------------------------------------
# Tests: golden hashes from the headless runner
# ---------------------------------------------------------------------------
enable_testing()
add_test(NAME golden
    COMMAND ${CMAKE_SOURCE_DIR}/tests/run.sh $<TARGET_FILE:w4native-headless>
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
set_tests_properties(golden PROPERTIES TIMEOUT 300)   # a wasm3 regression hangs instead of failing
