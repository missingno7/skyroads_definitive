# Gameplay verification harness (docs/accuracy/README.md).
# Included by the root CMakeLists.txt after the main targets, before tests.
#
#   skyroads-verify  per-tick hash traces, input scripts, DEMO.REC playback,
#                    differential fuzzing, golden digests (links skyroads-gpu
#                    for the CPU-side enhanced scene/mesh path; no GL).
if(SKYROADS_BUILD_TOOLS AND NOT ANDROID)
    add_executable(skyroads-verify src/tools/verify_main.cpp)
    target_include_directories(skyroads-verify PRIVATE ${SKYROADS_SRC}/tools)
    target_link_libraries(skyroads-verify PRIVATE skyroads-engine skyroads-gpu)
    skyroads_warnings(skyroads-verify)
endif()
