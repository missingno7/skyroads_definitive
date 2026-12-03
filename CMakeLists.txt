cmake_minimum_required(VERSION 3.20)

project(skyroads_definitive VERSION 0.1.0 LANGUAGES C CXX)

# SkyRoads Definitive — native SkyRoads engine.
#
# Dependency graph (shipping):
#   skyroads-engine  (core, assets, game, editions, faithful renderer; no SDL/GL)
#   skyroads-audio   (OPL sequencer + PCM mixing; no SDL)
#   nuked-opl3       (the OPL3 emulator, LGPL: its own DLL on Windows)
#   skyroads-gpu     (GLES3 enhanced renderer; GL via a small API table)
#   skyroads         (SDL3 platform shell)
# reference/, tools/ and tests/ oracle code are never linked into `skyroads`.

option(SKYROADS_BUILD_TOOLS "Build headless and asset tools" ON)
option(SKYROADS_BUILD_TESTS "Build the test suite" ON)
option(SKYROADS_WERROR "Treat warnings as errors" ON)

set(SKYROADS_PREBUILT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/prebuilt")
set(SKYROADS_ANGLE_ROOT "${SKYROADS_PREBUILT}/angle-mingw64" CACHE PATH
    "Root containing GLES3 headers and ANGLE EGL/GLES libraries (Windows)")
if(WIN32 AND NOT DEFINED SDL3_DIR AND
   EXISTS "${SKYROADS_PREBUILT}/sdl3-mingw64/lib/cmake/SDL3")
    set(SDL3_DIR "${SKYROADS_PREBUILT}/sdl3-mingw64/lib/cmake/SDL3")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

function(skyroads_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive-)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -pedantic)
        if(SKYROADS_WERROR)
            target_compile_options(${target} PRIVATE -Werror)
        endif()
    endif()
endfunction()

set(SKYROADS_SRC "${CMAKE_CURRENT_SOURCE_DIR}/src")
set(SKYROADS_ENGINE_INCLUDES
    ${SKYROADS_SRC}/core
    ${SKYROADS_SRC}/assets
    ${SKYROADS_SRC}/editions
    ${SKYROADS_SRC}/game
    ${SKYROADS_SRC}/render/faithful
    ${SKYROADS_SRC}/audio
    ${SKYROADS_SRC}/render/gpu
    ${SKYROADS_SRC}/editor
    ${SKYROADS_SRC}/app
)

# ---------------------------------------------------------------- engine
set(SKYROADS_ENGINE_EXTRA_SOURCES
    src/core/file_format.cpp
    src/core/file_io.cpp
    src/core/hash.cpp
    src/core/inflate.cpp
    src/core/png.cpp
    src/core/json.cpp
    src/assets/asset_provider.cpp
    src/editions/edition.cpp
    src/editions/library.cpp
    src/editions/pack.cpp
    src/editor/road_format.cpp
    src/app/ui_canvas.cpp
    src/app/library_view.cpp
    src/app/settings_view.cpp
    src/app/menu_view.cpp
    src/app/picture_grid.cpp
    src/app/background_chooser.cpp
    src/app/replay_bar.cpp
    src/game/road_stats.cpp
    src/game/replay.cpp
    src/game/replay_playback.cpp
    src/game/ghost.cpp
    src/render/faithful/world_picture.cpp
    src/render/faithful/dashboard_extension.cpp
    src/render/gpu/product_presentation.cpp
    src/render/gpu/product_scene_mesh.cpp
    src/game/run_library.cpp
    src/game/road_run.cpp
)
# Optional per-subsystem fragment appending to SKYROADS_ENGINE_EXTRA_SOURCES.
include(cmake/editor_sources.cmake OPTIONAL)
add_library(skyroads-engine STATIC
    src/game/app_product.cpp
    ${SKYROADS_ENGINE_EXTRA_SOURCES}
)
target_include_directories(skyroads-engine PUBLIC ${SKYROADS_ENGINE_INCLUDES})

# build_info.hpp: the version and the git commit (cmake/build_info.cmake),
# refreshed at every build.
set(SKYROADS_GENERATED "${CMAKE_CURRENT_BINARY_DIR}/generated")
add_custom_target(skyroads-build-info
    COMMAND ${CMAKE_COMMAND}
        -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
        -DVERSION=${PROJECT_VERSION}
        -DOUT=${SKYROADS_GENERATED}/build_info.hpp
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/build_info.cmake
    BYPRODUCTS ${SKYROADS_GENERATED}/build_info.hpp
    VERBATIM)
add_dependencies(skyroads-engine skyroads-build-info)
target_include_directories(skyroads-engine PUBLIC ${SKYROADS_GENERATED})
skyroads_warnings(skyroads-engine)


# ----------------------------------------------------------------- audio
# Nuked OPL3 is LGPL-2.1-or-later. The game ships it as its own library
# (nuked-opl3.dll on Windows, libnuked-opl3.so in the Android APK), so a
# player can replace it with their own build (the licence's relinking
# terms); see docs/PROVENANCE.md and THIRD_PARTY.md. Elsewhere (Linux
# builds, nothing shipped) it is linked in.
if(WIN32 OR ANDROID)
    add_library(nuked-opl3 SHARED third_party/nuked_opl3/opl3.c)
    if(WIN32)
        # nuked-opl3.dll (no "lib" prefix), with no MinGW runtime DLL of its own.
        set_target_properties(nuked-opl3 PROPERTIES PREFIX "")
        if(NOT MSVC)
            target_link_options(nuked-opl3 PRIVATE -static-libgcc)
        endif()
    endif()
else()
    add_library(nuked-opl3 STATIC third_party/nuked_opl3/opl3.c)
endif()
target_include_directories(nuked-opl3 PUBLIC third_party/nuked_opl3)
if(ANDROID)
    target_compile_options(nuked-opl3 PRIVATE -Wno-static-in-inline)
endif()

add_library(skyroads-audio STATIC
    src/audio/product_audio_mixer.cpp
    src/audio/product_music_mixer.cpp
)
target_link_libraries(skyroads-audio PUBLIC skyroads-engine nuked-opl3)

# ------------------------------------------------------------------- gpu
add_library(skyroads-gpu STATIC
    src/render/gpu/gles3_renderer.cpp
    src/render/gpu/gameplay_picture.cpp
)
target_link_libraries(skyroads-gpu PUBLIC skyroads-engine)
skyroads_warnings(skyroads-gpu)

# -------------------------------------------------------------- platform
find_package(SDL3 CONFIG REQUIRED)

set(SKYROADS_APP_SOURCES
    src/platform/app_sdl.cpp
    src/render/gpu/sdl_gles3_api.cpp
)

if(ANDROID)
    add_library(skyroads SHARED ${SKYROADS_APP_SOURCES})
    set_target_properties(skyroads PROPERTIES OUTPUT_NAME main)
    target_compile_definitions(skyroads PRIVATE
        SKYROADS_PRODUCT_PACKAGED_ASSETS=1
        SKYROADS_PRODUCT_DEFAULT_ENHANCED=1)
    find_library(SKYROADS_GLES_LIBRARY GLESv3 REQUIRED)
    find_library(SKYROADS_EGL_LIBRARY EGL REQUIRED)
else()
    if(WIN32)
        # The icon and version information (src/platform/resources).
        enable_language(RC)
        set(SKYROADS_ICON "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/resources/skyroads.ico")
        configure_file(src/platform/resources/skyroads.rc.in
                       ${SKYROADS_GENERATED}/skyroads.rc @ONLY)
        list(APPEND SKYROADS_APP_SOURCES ${SKYROADS_GENERATED}/skyroads.rc)
    endif()
    add_executable(skyroads ${SKYROADS_APP_SOURCES})
    if(WIN32)
        # A window app: no console window. Its messages go to the terminal it
        # was started from, if any, and to skyroads.log (shell/app_log.hpp).
        set_target_properties(skyroads PROPERTIES WIN32_EXECUTABLE TRUE)
        find_path(SKYROADS_GLES_INCLUDE_DIR GLES3/gl3.h
            HINTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/khronos"
            NO_DEFAULT_PATH REQUIRED)
        find_library(SKYROADS_GLES_LIBRARY NAMES GLESv2 libGLESv2
            HINTS "${SKYROADS_ANGLE_ROOT}/lib" REQUIRED NO_DEFAULT_PATH)
        find_library(SKYROADS_EGL_LIBRARY NAMES EGL libEGL
            HINTS "${SKYROADS_ANGLE_ROOT}/lib" REQUIRED NO_DEFAULT_PATH)
        target_include_directories(skyroads PRIVATE "${SKYROADS_GLES_INCLUDE_DIR}")
    else()
        find_library(SKYROADS_GLES_LIBRARY NAMES GLESv2 REQUIRED)
        find_library(SKYROADS_EGL_LIBRARY NAMES EGL REQUIRED)
    endif()
endif()
target_include_directories(skyroads PRIVATE src/platform)
target_link_libraries(skyroads PRIVATE
    skyroads-engine skyroads-audio skyroads-gpu SDL3::SDL3
    "${SKYROADS_GLES_LIBRARY}" "${SKYROADS_EGL_LIBRARY}")
skyroads_warnings(skyroads)
if(NOT ANDROID)
    # Android must keep libmain.so in every configuration (SDLActivity).
    set_target_properties(skyroads PROPERTIES OUTPUT_NAME_DEBUG skyroads)
endif()

if(WIN32 AND NOT ANDROID AND NOT MSVC)
    # Our own code carries its C++ runtime; ANGLE brings its newer one.
    target_link_options(skyroads PRIVATE -static-libgcc -static-libstdc++)
endif()
if(WIN32 AND NOT ANDROID)
    # Stage runtime DLLs beside the executable so it runs from the build tree.
    add_custom_command(TARGET skyroads POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:SDL3::SDL3-shared> $<TARGET_FILE_DIR:skyroads>
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${SKYROADS_ANGLE_ROOT}/bin/libEGL.dll"
            "${SKYROADS_ANGLE_ROOT}/bin/libGLESv2.dll"
            "${SKYROADS_ANGLE_ROOT}/bin/libstdc++-6.dll"
            "${SKYROADS_ANGLE_ROOT}/bin/libgcc_s_seh-1.dll"
            "${SKYROADS_ANGLE_ROOT}/bin/libwinpthread-1.dll"
            "${SKYROADS_ANGLE_ROOT}/bin/zlib1.dll"
            $<TARGET_FILE_DIR:skyroads>
        VERBATIM)
endif()

# ----------------------------------------------------------------- tools
if(SKYROADS_BUILD_TOOLS AND NOT ANDROID)
    add_executable(skyroads-headless src/tools/app_headless.cpp)
    target_link_libraries(skyroads-headless PRIVATE skyroads-engine)
    skyroads_warnings(skyroads-headless)

    add_executable(skyroads-tool src/tools/skyroads_tool.cpp)
    target_link_libraries(skyroads-tool PRIVATE skyroads-engine)
    skyroads_warnings(skyroads-tool)

    # Every screen of the interface at common window sizes (text fit).
    add_executable(skyroads-ui-gallery src/tools/ui_gallery.cpp)
    target_include_directories(skyroads-ui-gallery PRIVATE src/platform)
    target_link_libraries(skyroads-ui-gallery PRIVATE skyroads-engine)
    skyroads_warnings(skyroads-ui-gallery)

endif()

include(cmake/verification.cmake OPTIONAL)

if(SKYROADS_BUILD_TESTS AND NOT ANDROID)
    enable_testing()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt")
        add_subdirectory(tests)
    endif()
endif()
