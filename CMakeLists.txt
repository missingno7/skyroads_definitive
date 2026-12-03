cmake_minimum_required(VERSION 3.20)

project(skyroads_definitive VERSION 0.1.0 LANGUAGES C CXX)

# SkyRoads Definitive.
#
# Targets, each depending only on those above it:
#   skyroads-engine  the game without a window: file formats, gameplay, the
#                    faithful renderer, runs and replays, editions and packs,
#                    the editor's document, and the CPU side of the 3D view
#                    (scene and mesh). No SDL, no GL.
#   skyroads-ui      the launcher, settings, menu and editor views, drawn
#                    in software (src/app). No SDL, no GL.
#   skyroads-gpu     the GLES3 renderer, through a table of GL functions.
#   skyroads-audio   OPL music and PCM mixing, over nuked-opl3 (LGPL; its
#                    own DLL on Windows).
#   skyroads         the game: the SDL3 shell (SKYROADS_BUILD_APP).
#   tools, tests     headless; they need neither SDL nor a GL library.

option(SKYROADS_BUILD_APP "Build the game itself (needs SDL3 and OpenGL ES 3)" ON)
option(SKYROADS_BUILD_TOOLS "Build the headless tools" ON)
option(SKYROADS_BUILD_TESTS "Build the test suite (needs the tools)" ON)
option(SKYROADS_WERROR "Treat warnings as errors" ON)
if(SKYROADS_BUILD_TESTS AND NOT SKYROADS_BUILD_TOOLS)
    message(FATAL_ERROR "SKYROADS_BUILD_TESTS needs SKYROADS_BUILD_TOOLS: the tests run the tools")
endif()
if(ANDROID)
    set(SKYROADS_BUILD_TOOLS OFF)
    set(SKYROADS_BUILD_TESTS OFF)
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

# ---------------------------------------------------------------- engine
add_library(skyroads-engine STATIC
    src/core/file_format.cpp
    src/core/file_io.cpp
    src/core/hash.cpp
    src/core/inflate.cpp
    src/core/json.cpp
    src/core/png.cpp
    src/assets/asset_provider.cpp
    src/assets/road_format.cpp
    src/render/faithful/dashboard_extension.cpp
    src/render/faithful/world_picture.cpp
    src/runtime/road_driver.cpp
    src/runtime/ghost.cpp
    src/runtime/replay.cpp
    src/runtime/replay_playback.cpp
    src/runtime/road_run.cpp
    src/runtime/road_stats.cpp
    src/runtime/run_library.cpp
    src/editions/edition.cpp
    src/editions/library.cpp
    src/editions/pack.cpp
    src/editor/editor_document.cpp
    src/editor/road_cell_semantics.cpp
    src/render/gpu/presentation.cpp
    src/render/gpu/scene_mesh.cpp
)
target_include_directories(skyroads-engine PUBLIC
    ${SKYROADS_SRC}/core
    ${SKYROADS_SRC}/assets
    ${SKYROADS_SRC}/game
    ${SKYROADS_SRC}/render/faithful
    ${SKYROADS_SRC}/runtime
    ${SKYROADS_SRC}/editions
    ${SKYROADS_SRC}/editor
    ${SKYROADS_SRC}/render/gpu
)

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

# -------------------------------------------------------------------- ui
add_library(skyroads-ui STATIC
    src/app/background_chooser.cpp
    src/app/editor_view.cpp
    src/app/editor_view_touch.cpp
    src/app/library_view.cpp
    src/app/menu_view.cpp
    src/app/picture_grid.cpp
    src/app/replay_bar.cpp
    src/app/settings_view.cpp
    src/app/ui_canvas.cpp
)
target_include_directories(skyroads-ui PUBLIC ${SKYROADS_SRC}/app)
target_link_libraries(skyroads-ui PUBLIC skyroads-engine)
skyroads_warnings(skyroads-ui)

# ----------------------------------------------------------------- audio
# Nuked OPL3 is LGPL-2.1-or-later. The game ships it as its own library
# (nuked-opl3.dll on Windows, libnuked-opl3.so on Linux and in the Android
# APK), so a player can replace it with their own build (the licence's
# relinking terms); see docs/PROVENANCE.md and THIRD_PARTY.md. Where no game
# is built (the headless tools and tests) it is linked in.
if(WIN32 OR ANDROID OR (SKYROADS_BUILD_APP AND CMAKE_SYSTEM_NAME STREQUAL "Linux"))
    add_library(nuked-opl3 SHARED third_party/nuked_opl3/opl3.c)
    if(WIN32)
        # nuked-opl3.dll (no "lib" prefix), with no MinGW runtime DLL of its own.
        set_target_properties(nuked-opl3 PROPERTIES PREFIX "")
        if(MSVC)
            # opl3.c marks nothing for export: export it all.
            set_target_properties(nuked-opl3 PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)
        else()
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
    src/audio/audio_mixer.cpp
    src/audio/music_mixer.cpp
)
target_include_directories(skyroads-audio PUBLIC ${SKYROADS_SRC}/audio)
target_link_libraries(skyroads-audio PUBLIC skyroads-engine nuked-opl3)
skyroads_warnings(skyroads-audio)

# ------------------------------------------------------------------- gpu
add_library(skyroads-gpu STATIC
    src/render/gpu/gles3_renderer.cpp
    src/render/gpu/gameplay_picture.cpp
)
target_link_libraries(skyroads-gpu PUBLIC skyroads-engine)
skyroads_warnings(skyroads-gpu)

# ------------------------------------------------------------------- app
if(SKYROADS_BUILD_APP)
    # Windows builds use the SDL3 and ANGLE packages that
    # tools/bootstrap_deps.sh unpacks into third_party/prebuilt.
    set(SKYROADS_PREBUILT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/prebuilt")
    set(SKYROADS_ANGLE_ROOT "${SKYROADS_PREBUILT}/angle-mingw64" CACHE PATH
        "Root containing the ANGLE EGL/GLES libraries (Windows)")
    if(WIN32 AND NOT DEFINED SDL3_DIR AND
       EXISTS "${SKYROADS_PREBUILT}/sdl3-mingw64/lib/cmake/SDL3")
        set(SDL3_DIR "${SKYROADS_PREBUILT}/sdl3-mingw64/lib/cmake/SDL3")
    endif()
    find_package(SDL3 CONFIG REQUIRED)

    # src/platform: the window, input, sound output and files, on SDL.
    # src/shell: the program itself: launcher, game sessions, the editor.
    set(SKYROADS_APP_SOURCES
        src/shell/main.cpp
        src/shell/options.cpp
        src/shell/game_content.cpp
        src/shell/gameplay_adapters.cpp
        src/shell/window_ui.cpp
        src/shell/overlay_menus.cpp
        src/shell/original_menus.cpp
        src/shell/game_session.cpp
        src/shell/game_session_original.cpp
        src/shell/game_session_roads.cpp
        src/shell/game_session_replay.cpp
        src/shell/pack_pictures.cpp
        src/shell/road_preview.cpp
        src/shell/editor_session.cpp
        src/shell/launcher.cpp
        src/shell/launcher_packs.cpp
        src/shell/launcher_replays.cpp
        src/platform/app_log.cpp
        src/platform/audio_output.cpp
        src/platform/packaged_assets.cpp
        src/platform/platform.cpp
        src/platform/platform_input.cpp
        src/platform/platform_present.cpp
        src/platform/sdl_runtime.cpp
        src/platform/trash.cpp
        src/platform/user_folders.cpp
        src/render/gpu/sdl_gles3_api.cpp
    )
    if(ANDROID)
        # SDLActivity loads libmain.so.
        add_library(skyroads SHARED ${SKYROADS_APP_SOURCES})
        set_target_properties(skyroads PROPERTIES OUTPUT_NAME main)
        find_library(SKYROADS_GLES_LIBRARY GLESv3 REQUIRED)
        find_library(SKYROADS_EGL_LIBRARY EGL REQUIRED)
    elseif(WIN32)
        # The icon and version information (src/platform/resources).
        enable_language(RC)
        set(SKYROADS_ICON "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/resources/skyroads.ico")
        configure_file(src/platform/resources/skyroads.rc.in
                       ${SKYROADS_GENERATED}/skyroads.rc @ONLY)
        # A window app: no console window. Its messages go to the terminal it
        # was started from, if any, and to skyroads.log (platform/app_log).
        add_executable(skyroads WIN32 ${SKYROADS_APP_SOURCES} ${SKYROADS_GENERATED}/skyroads.rc)
        find_path(SKYROADS_GLES_INCLUDE_DIR GLES3/gl3.h
            HINTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/khronos"
            NO_DEFAULT_PATH REQUIRED)
        find_library(SKYROADS_GLES_LIBRARY NAMES GLESv2 libGLESv2
            HINTS "${SKYROADS_ANGLE_ROOT}/lib" REQUIRED NO_DEFAULT_PATH)
        find_library(SKYROADS_EGL_LIBRARY NAMES EGL libEGL
            HINTS "${SKYROADS_ANGLE_ROOT}/lib" REQUIRED NO_DEFAULT_PATH)
        target_include_directories(skyroads PRIVATE "${SKYROADS_GLES_INCLUDE_DIR}")
        if(NOT MSVC)
            # Our own code carries its C++ runtime; ANGLE brings its newer one.
            target_link_options(skyroads PRIVATE -static-libgcc -static-libstdc++)
        endif()
        # Runtime DLLs beside the executable, so it runs from the build tree.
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
    else()
        add_executable(skyroads ${SKYROADS_APP_SOURCES})
        find_library(SKYROADS_GLES_LIBRARY NAMES GLESv2 REQUIRED)
        find_library(SKYROADS_EGL_LIBRARY NAMES EGL REQUIRED)
        if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
            # tools/package_linux.sh installs the program and its own
            # library into one folder; installed, the program looks for its
            # libraries (libnuked-opl3.so, the bundled libSDL3.so.0) there.
            set_target_properties(skyroads PROPERTIES INSTALL_RPATH "$ORIGIN")
            install(TARGETS skyroads RUNTIME DESTINATION .)
            install(TARGETS nuked-opl3 LIBRARY DESTINATION .)
        endif()
    endif()
    target_include_directories(skyroads PRIVATE src/platform src/shell)
    target_link_libraries(skyroads PRIVATE
        skyroads-ui skyroads-audio skyroads-gpu SDL3::SDL3
        "${SKYROADS_GLES_LIBRARY}" "${SKYROADS_EGL_LIBRARY}")
    skyroads_warnings(skyroads)
endif()

# ----------------------------------------------------------------- tools
if(SKYROADS_BUILD_TOOLS)
    # The library, editions and road files from the command line.
    add_executable(skyroads-tool src/tools/skyroads_tool.cpp)
    target_link_libraries(skyroads-tool PRIVATE skyroads-engine)
    skyroads_warnings(skyroads-tool)

    # Every screen of the interface at common window sizes (text fit).
    add_executable(skyroads-ui-gallery src/tools/ui_gallery.cpp)
    target_link_libraries(skyroads-ui-gallery PRIVATE skyroads-ui)
    skyroads_warnings(skyroads-ui-gallery)

    # The editor's view of a road as a picture.
    add_executable(skyroads-editor-snapshot src/tools/editor_snapshot.cpp)
    target_link_libraries(skyroads-editor-snapshot PRIVATE skyroads-ui)
    skyroads_warnings(skyroads-editor-snapshot)

    # Gameplay verification (docs/accuracy/README.md): per-tick traces,
    # comparison with the original game's traces and frames, differential
    # fuzzing, golden digests. Uses the CPU side of skyroads-gpu; no GL.
    add_executable(skyroads-verify src/tools/verify_main.cpp)
    target_link_libraries(skyroads-verify PRIVATE skyroads-engine skyroads-gpu)
    skyroads_warnings(skyroads-verify)
endif()

if(SKYROADS_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
