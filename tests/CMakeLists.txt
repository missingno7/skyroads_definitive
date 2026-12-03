# SkyRoads Definitive test suite.
#
# C++ tests ported from Forged (skyroads_forged/tests) plus new tests for
# Definitive-only code. Every test runs through run_test.cmake, which also
# performs the pinned-input, stdout-record and output-digest checks that
# Forged's scripts/test_*.py wrappers did.
#
# Labels: "unit"   - self-contained, no game data
#         "assets" - read the original distribution named by
#                    SKYROADS_TEST_GAME_DIR (skipped, exit 77, if absent)
#         "gpu"    - additionally needs an ANGLE GLES3 context

set(SKYROADS_TEST_GAME_DIR_DEFAULT "${CMAKE_SOURCE_DIR}/games/skyroads-english")
if(DEFINED ENV{SKYROADS_TEST_GAME_DIR} AND NOT "$ENV{SKYROADS_TEST_GAME_DIR}" STREQUAL "")
    set(SKYROADS_TEST_GAME_DIR_DEFAULT "$ENV{SKYROADS_TEST_GAME_DIR}")
endif()
set(SKYROADS_TEST_GAME_DIR "${SKYROADS_TEST_GAME_DIR_DEFAULT}" CACHE PATH
    "Original SkyRoads distribution used by the 'assets' tests")
option(SKYROADS_TEST_GLES3 "Run the hidden ANGLE GLES3 context smoke test" ON)

set(SKYROADS_TEST_DRIVER "${CMAKE_CURRENT_SOURCE_DIR}/run_test.cmake")
set(SKYROADS_TEST_EXPECTED "${CMAKE_CURRENT_SOURCE_DIR}/expected")
set(SKYROADS_TEST_TIMEOUT 600)

add_executable(digest_check digest_check.cpp)
target_link_libraries(digest_check PRIVATE skyroads-engine)
skyroads_warnings(digest_check)

# skyroads_test(<name> [SOURCE file] [LIBS ...] [LABEL unit|assets]
#     [ARGS ...] [REQUIRED_FILES ...] [PINNED_SHA256 ...]
#     [EXPECT_STDOUT text] [EXPECT_PREFIX text] [EXPECT_CONTAINS ...]
#     [RUNS n] [DIGEST_SPEC file] [EXECUTABLE target])
function(skyroads_test name)
    cmake_parse_arguments(T ""
        "SOURCE;LABEL;EXPECT_STDOUT;EXPECT_PREFIX;RUNS;DIGEST_SPEC;EXECUTABLE"
        "LIBS;ARGS;REQUIRED_FILES;PINNED_SHA256;EXPECT_CONTAINS;EXTRA_LABELS"
        ${ARGN})
    if(NOT T_EXECUTABLE)
        set(T_EXECUTABLE ${name})
        if(NOT T_SOURCE)
            set(T_SOURCE ${name}.cpp)
        endif()
        add_executable(${name} ${T_SOURCE})
        target_include_directories(${name} PRIVATE ${SKYROADS_SRC}/platform)
        target_link_libraries(${name} PRIVATE skyroads-engine ${T_LIBS})
        skyroads_warnings(${name})
        if(WIN32 AND TARGET nuked-opl3 AND "skyroads-audio" IN_LIST T_LIBS)
            # The OPL3 DLL beside the test (tests/ is not the build root).
            add_custom_command(TARGET ${name} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    $<TARGET_FILE:nuked-opl3> $<TARGET_FILE_DIR:${name}>
                VERBATIM)
        endif()
    endif()
    if(NOT T_LABEL)
        set(T_LABEL unit)
    endif()
    set(T_EXTRA_LABELS_SUFFIX "")
    foreach(extra IN LISTS T_EXTRA_LABELS)
        string(APPEND T_EXTRA_LABELS_SUFFIX ";${extra}")
    endforeach()
    set(needs_game OFF)
    if(T_LABEL STREQUAL "assets")
        set(needs_game ON)
    endif()
    string(REPLACE ";" "|" args "${T_ARGS}")
    string(REPLACE ";" "|" required "${T_REQUIRED_FILES}")
    string(REPLACE ";" "|" pins "${T_PINNED_SHA256}")
    string(REPLACE ";" "|" markers "${T_EXPECT_CONTAINS}")
    set(out_dir "${CMAKE_CURRENT_BINARY_DIR}/out/${name}")
    set(command
        "${CMAKE_COMMAND}"
        "-DTEST_EXE=$<TARGET_FILE:${T_EXECUTABLE}>"
        "-DTEST_ARGS=${args}"
        "-DNEEDS_GAME=${needs_game}"
        "-DREQUIRED_FILES=${required}"
        "-DPINNED_SHA256=${pins}"
        "-DEXPECT_CONTAINS=${markers}"
        "-DOUT_DIR=${out_dir}")
    if(DEFINED T_EXPECT_STDOUT)
        list(APPEND command "-DEXPECT_STDOUT=${T_EXPECT_STDOUT}")
    endif()
    if(DEFINED T_EXPECT_PREFIX)
        list(APPEND command "-DEXPECT_PREFIX=${T_EXPECT_PREFIX}")
    endif()
    if(T_RUNS)
        list(APPEND command "-DRUNS=${T_RUNS}")
    endif()
    if(T_DIGEST_SPEC)
        list(APPEND command
            "-DDIGEST_TOOL=$<TARGET_FILE:digest_check>"
            "-DDIGEST_SPEC=${SKYROADS_TEST_EXPECTED}/${T_DIGEST_SPEC}")
    endif()
    list(APPEND command -P "${SKYROADS_TEST_DRIVER}")
    add_test(NAME ${name} COMMAND ${command})
    set_tests_properties(${name} PROPERTIES
        LABELS "${T_LABEL}${T_EXTRA_LABELS_SUFFIX}"
        SKIP_RETURN_CODE 77
        TIMEOUT ${SKYROADS_TEST_TIMEOUT}
        ENVIRONMENT "SKYROADS_TEST_GAME_DIR=${SKYROADS_TEST_GAME_DIR}")
endfunction()

# Distribution pins (SHA-256 of the English 1993 release files) asserted by
# the Forged wrappers before running each binary.
set(SHA_ANIM      "ANIM.LZS=6630fcf84f568dd505303ab0dd5f8c79e576ee2c93c585f973c62956ef667afc")
set(SHA_DEMO      "DEMO.REC=2bb53c6cd62f2cd2a8657cd05bf9e33054570c1e3e98dd89e18587156867016e")
set(SHA_MUZAX     "MUZAX.LZS=917cb69a9274a9cbed7c30235a61e1f5cf9141957e65edccaf160867ffeda794")
set(SHA_ROADS     "ROADS.LZS=19551b52d5a9e87d62ebea5e98a559f3fe76a98947924f85d2787d00f8333d83")
set(SHA_SFX       "SFX.SND=7c17c601f5e58ef9c286cf9e6c19aa8fd287cfa6836be3920dbb78d904c3ea4e")
set(SHA_CFG       "SKYROADS.CFG=3f695c8796b6b89e664fd0f72b8fd2f8e5c7c5b225ebd7df0469ca6b7d9d3d67")
set(SHA_TREKDAT   "TREKDAT.LZS=513b572fc159f6e8219fd3b53f5f8e51df71ef0df7e4e6c72219b08755f3819b")
set(SHA_HUD
    "SPEED.DAT=97bff2d41fdde4953d986cb2d9011718f302ff46bb8d21abbb267343b086b7fc"
    "OXY_DISP.DAT=a5d00c24e3b0d6cb14792926055445fa970e2109e8da2ff4ff2b72fe81ec3d6f"
    "FUL_DISP.DAT=a6f50b73abd0d2ebf97508cf12e2b9f7b29aeff29b794a2ab595ede9c93a12b5")
set(SHA_PICTURES
    "CARS.LZS=86b7832783bde0b67443104eba66196ed8ba31148339192db00c67eaddf9929e"
    "DASHBRD.LZS=c1ad75492f9d93fa9e40c17b39fbd4c21ee6d9188547fea09fbc41c9e719ea8c"
    "WORLD0.LZS=e120ca2f8a9fb44c5f921b0f76bfa178ad79b19ba94c9e0627bebf0672b21358"
    "WORLD1.LZS=c1c41f5730010aa2b4051697ce02d381fdb4f6b4d4ab9cd4d3c80c19353aee91"
    "WORLD2.LZS=bd40edbe99818554749616dd248fa15aef76f4f2da932d5193d91f5fe254426b"
    "WORLD3.LZS=cebeafebd64fab9e68c91aa4a8c1f68e07fe0cec0fa7070ae5c35b65f655b0bc"
    "WORLD4.LZS=fc125d221b6a713cbce24b9a4fe39bfff2cef564980080e8a981a7c93bb217c1"
    "WORLD5.LZS=d64735b3565ece174976ff36f94b2d71cea2abf91be2bde35112f6e61d72f83a"
    "WORLD6.LZS=f96b0ea6f2ddbedc2d4deeeb3b3cd24d457d55ad42a5b5a876d6d384a8410d59"
    "WORLD7.LZS=1e66a77e5594ab114e285ce4414ed27228c7fa38a398d60cf46527a3baf75b63"
    "WORLD8.LZS=696087230a90766d445c1d946bcc97980961595c837b792870e018c5ced234e2"
    "WORLD9.LZS=3ea0c840e723fe097d92f84e3747007f662a21eb3ef6e0f532624fc1f9c63178"
    "INTRO.LZS=7e470a538a86323f954748fe1852858fefb1af578ed39aa57b3a002a035d7e75"
    "MAINMENU.LZS=45b0dbb2866f8b84b0253ca002fab01fba0c53b1f8593b1fb18119e570ae3a07"
    "SETMENU.LZS=86fd9ad57ea787beda20f00b4dce1ed4d1ae0e4b2645cb529b65ae734f6df636"
    "HELPMENU.LZS=dea84716632272948c8c76626b51d9c0f559494dc5f4c45346eb052f16832049"
    "GOMENU.LZS=8852c378ecdb9165183924ca81b3b0ace9ed73b1cca5ac364fbfe18f6abc885f")
# Vendored Nuked OPL3 v1.8 pins (scripts/test_product_music_mixer.py).
set(OPL "${CMAKE_SOURCE_DIR}/third_party/nuked_opl3")
set(SHA_NUKED_OPL3
    "${OPL}/opl3.c=52f921ef63e8d142acda128366dca723d2fa476b3549df7c88b6c188f112d0d1"
    "${OPL}/opl3.h=aab76cca2732d25a69b8f33601d7ba015d427682e502147edd019156d92e3c72"
    "${OPL}/README.md=e26e9df85da1b572cb614542c2186ed0b5a9a1df2cfb410b64848bc3be75b57a"
    "${OPL}/COPYING.LESSER=dda7e476f710f6a88f47ca098754dbc9d6c031e8471c0915efaa53f09c33e4ef")
set(WORLDS WORLD0.LZS WORLD1.LZS WORLD2.LZS WORLD3.LZS WORLD4.LZS
           WORLD5.LZS WORLD6.LZS WORLD7.LZS WORLD8.LZS WORLD9.LZS)

# ------------------------------------------------------------ unit tests
skyroads_test(gameplay_core_test)
skyroads_test(gameplay_sound_test)
skyroads_test(touch_gestures_test)
skyroads_test(gameplay_session_test)
skyroads_test(gameplay_game_test)
skyroads_test(car_inside_something_test)
skyroads_test(car_inside_tunnel_test)
skyroads_test(change_coordinates_test)
skyroads_test(jump_planning_test)
skyroads_test(process_slab_test)
skyroads_test(android_touch_controls_test)

skyroads_test(road_stats_test
    ARGS "{OUT}"
    EXPECT_PREFIX "PASS road-stats")

skyroads_test(run_library_test
    ARGS "{OUT}"
    EXPECT_PREFIX "PASS run-library")
skyroads_test(ghost_test
    EXPECT_PREFIX "PASS ghost")

skyroads_test(settings_test
    EXPECT_PREFIX "PASS settings")

# Writing our own files: one step, nothing lost when it fails, damaged and
# newer files kept (file_io.hpp).
skyroads_test(file_io_test
    ARGS "{OUT}"
    EXPECT_PREFIX "PASS file-io")

# The file formats against kept samples (docs/FORMATS.md).
skyroads_test(formats_test
    ARGS "${CMAKE_CURRENT_SOURCE_DIR}/data/formats" "{OUT}"
    EXPECT_PREFIX "PASS formats")

# Every screen of the interface at common window sizes (1280x720 to 4K and
# ultrawide): no text shortened or off the screen. The assets variant adds
# the track editor on a real road.
if(TARGET skyroads-ui-gallery)
    skyroads_test(ui_gallery_test
        EXECUTABLE skyroads-ui-gallery
        ARGS --check
        EXPECT_CONTAINS "PASS ui-gallery ")
    skyroads_test(ui_gallery_editor_test LABEL assets
        EXECUTABLE skyroads-ui-gallery
        ARGS --check --game "{GAME}"
        REQUIRED_FILES ROADS.LZS
        EXPECT_CONTAINS "PASS ui-gallery ")
endif()

skyroads_test(replay_playback_test
    EXPECT_PREFIX "PASS replay-playback")

skyroads_test(dashboard_extension_test
    EXPECT_PREFIX "PASS dashboard-extension")

skyroads_test(png_test
    ARGS "${CMAKE_CURRENT_SOURCE_DIR}/data"
    EXPECT_PREFIX "PASS png world_error=")

skyroads_test(asset_provider_test
    ARGS unit "${CMAKE_CURRENT_SOURCE_DIR}/data/provider_deflate.zip" "{OUT}"
    EXPECT_PREFIX "PASS asset-provider unit ")

# ----------------------------------------------------------- asset tests
skyroads_test(roads_archive_test LABEL assets
    ARGS "{GAME}/ROADS.LZS" "{OUT}/roads_archive_decoded.bin"
    REQUIRED_FILES ROADS.LZS
    PINNED_SHA256 ${SHA_ROADS}
    DIGEST_SPEC roads_archive.digests)

skyroads_test(trek_archive_test LABEL assets
    ARGS "{GAME}/TREKDAT.LZS" "{OUT}/trek_compact.bin"
         "{OUT}/trek_expanded.bin" "{OUT}/tunnel_profile.bin"
    REQUIRED_FILES TREKDAT.LZS
    PINNED_SHA256 ${SHA_TREKDAT}
    DIGEST_SPEC trek_archive.digests)

skyroads_test(picture_archive_test LABEL assets
    ARGS "{GAME}"
    PINNED_SHA256 ${SHA_PICTURES})

skyroads_test(hud_segment_archive_test LABEL assets
    ARGS "{GAME}"
    PINNED_SHA256 ${SHA_HUD})

skyroads_test(intro_animation_test LABEL assets
    ARGS "{GAME}/ANIM.LZS"
    REQUIRED_FILES ANIM.LZS
    PINNED_SHA256 ${SHA_ANIM}
    EXPECT_CONTAINS "PASS intro-animation frames=100 patches=221 colors=102"
                    "negative_cases=5 detached=yes")

skyroads_test(music_archive_test LABEL assets
    ARGS "{GAME}/MUZAX.LZS" "{OUT}/music_trace.bin"
    REQUIRED_FILES MUZAX.LZS
    PINNED_SHA256 ${SHA_MUZAX}
    DIGEST_SPEC music_archive.digests)

skyroads_test(demo_recording_test LABEL assets
    ARGS "{GAME}/DEMO.REC" "{OUT}/demo_recording_actions.bin"
    REQUIRED_FILES DEMO.REC
    PINNED_SHA256 ${SHA_DEMO}
    DIGEST_SPEC demo_recording.digests)

skyroads_test(gameplay_audio_test LABEL assets
    ARGS "{GAME}"
    REQUIRED_FILES SFX.SND
    PINNED_SHA256 ${SHA_SFX})

skyroads_test(gameplay_scene_test LABEL assets
    ARGS "{GAME}/ROADS.LZS"
    REQUIRED_FILES ROADS.LZS
    EXPECT_STDOUT "PASS gameplay-scene levels=30 cells=29316 vocabulary=10336,961,1892,267,984,189 geometry_digest=50af600bdad1f94b midpoint=3.25 read_only=yes negative_cases=5 detached=yes")

skyroads_test(gameplay_visual_assets_test LABEL assets
    ARGS "{GAME}"
    REQUIRED_FILES ROADS.LZS CARS.LZS DASHBRD.LZS SPEED.DAT OXY_DISP.DAT
                   FUL_DISP.DAT ${WORLDS})

skyroads_test(faithful_frame_test LABEL assets
    ARGS "{GAME}"
    REQUIRED_FILES TREKDAT.LZS ROADS.LZS CARS.LZS DASHBRD.LZS SPEED.DAT
                   OXY_DISP.DAT FUL_DISP.DAT ${WORLDS})

skyroads_test(faithful_video_test LABEL assets
    ARGS "{GAME}/TREKDAT.LZS" "{GAME}/ROADS.LZS" "{GAME}/CARS.LZS"
    REQUIRED_FILES TREKDAT.LZS ROADS.LZS CARS.LZS)

skyroads_test(product_flow_test LABEL assets
    ARGS "{GAME}/SKYROADS.CFG"
    REQUIRED_FILES SKYROADS.CFG
    PINNED_SHA256 ${SHA_CFG})

skyroads_test(product_platform_test LABEL assets
    ARGS "{GAME}"
    REQUIRED_FILES SPEED.DAT SKYROADS.CFG INTRO.SND)

skyroads_test(product_audio_mixer_test LABEL assets
    LIBS skyroads-audio
    ARGS "{GAME}"
    REQUIRED_FILES SFX.SND
    PINNED_SHA256 ${SHA_SFX}
    RUNS 2)

skyroads_test(product_music_mixer_test LABEL assets
    LIBS skyroads-audio
    ARGS "{GAME}"
    REQUIRED_FILES MUZAX.LZS SFX.SND
    PINNED_SHA256 ${SHA_MUZAX} ${SHA_SFX} ${SHA_NUKED_OPL3}
    RUNS 2
    EXPECT_CONTAINS "tick_hz=180 songs=10" "cadence_48001=181"
                    "sfx_spatial=equal-power-q15" "final_mix=saturating"
                    "callback_allocations=0")

skyroads_test(product_presentation_test LABEL assets
    LIBS skyroads-gpu
    ARGS "{GAME}/ROADS.LZS"
    REQUIRED_FILES ROADS.LZS
    EXPECT_PREFIX "PASS product-presentation "
    # Slab tunnels have the road maker's arch, the Inside element (colour 65)
    # in their entrance cell (none in the centre lane, for tubes too) and
    # sides only over a lower lane, as the original draws them: roles are deck, exposed side/front, raised
    # roof/side/front, interior.
    EXPECT_CONTAINS "meshes=30" "vertices=325992" "indices=488988"
        "structures=10336,961,1892,267,984,189"
        "roles=11946,23892,11946,14864,4840,9954,4056"
        "mesh_digest=1ab5a7f2899a2edb" "mesh_uploads=2" "contexts=2"
        "viewport=1920x1080+central1440" "tween=continuous/discrete"
        "faithful_indexed=yes" "negative_cases=5" "detached=yes")

skyroads_test(asset_provider_editions_test LABEL assets
    EXECUTABLE asset_provider_test
    ARGS editions "${CMAKE_SOURCE_DIR}/games/skyroads-french"
         "${CMAKE_SOURCE_DIR}/games/skyroads-french-zipped.zip" "{GAME}"
    EXPECT_PREFIX "PASS asset-provider editions ")

# Headless product regression (standalone half of Forged
# scripts/test_detached_product.py; its build-severance half is excluded).
if(TARGET skyroads-headless)
    skyroads_test(product_headless_level1_test LABEL assets
        EXECUTABLE skyroads-headless
        ARGS --assets "{GAME}" --level 1 --ticks 96 --pattern cruise
        REQUIRED_FILES ROADS.LZS
        RUNS 2
        EXPECT_STDOUT "SKYROADS_HEADLESS_V1 level=1 archive=1 world=0 frames=96 ticks=96 exit=budget crash=7 x=545808 y=32768 z=10240 fuel=28983 oxygen=29616 sfx=0 state_digest=bf26fc5b4f0cb945 video_digest=150f690000745b2e audio_digest=cbf29ce484222325")
    skyroads_test(product_headless_level30_test LABEL assets
        EXECUTABLE skyroads-headless
        ARGS --assets "{GAME}" --level 30 --ticks 8 --pattern idle
        REQUIRED_FILES ROADS.LZS
        EXPECT_PREFIX "SKYROADS_HEADLESS_V1 "
        EXPECT_CONTAINS " archive=30 " " world=9 " " ticks=8 ")
    # A distribution without its files must fail loudly and name the cause.
    set(empty_assets "${CMAKE_CURRENT_BINARY_DIR}/empty-assets")
    file(MAKE_DIRECTORY "${empty_assets}")
    add_test(NAME product_headless_missing_asset_test
        COMMAND skyroads-headless --assets "${empty_assets}"
                --level 1 --ticks 96 --pattern cruise)
    set_tests_properties(product_headless_missing_asset_test PROPERTIES
        LABELS unit
        PASS_REGULAR_EXPRESSION "required asset is unavailable: ROADS.LZS"
        TIMEOUT ${SKYROADS_TEST_TIMEOUT})
endif()

# ------------------------------------------------------------- GPU smoke
# Real ANGLE EGL pbuffer + GLES3 context (no window), using the same
# prebuilt ANGLE the SDL product links. Windows-only, as in Forged.
if(SKYROADS_TEST_GLES3 AND WIN32 AND SKYROADS_GLES_LIBRARY AND SKYROADS_EGL_LIBRARY)
    skyroads_test(gles3_hidden_context_smoke LABEL assets
        SOURCE gles3_hidden_context_smoke.cpp
        LIBS skyroads-gpu "${SKYROADS_EGL_LIBRARY}" "${SKYROADS_GLES_LIBRARY}"
        EXTRA_LABELS gpu
        ARGS "{GAME}/ROADS.LZS"
        REQUIRED_FILES ROADS.LZS
        EXPECT_CONTAINS "PASS gles3-hidden-context" "gles_major=3"
            "faithful_center=255,0,0,255" "shader_programs=2"
            "draws=faithful+enhanced" "gl_errors=0" "pixel_parity_claim=no")
    target_include_directories(gles3_hidden_context_smoke PRIVATE
        "${SKYROADS_GLES_INCLUDE_DIR}")
    # ANGLE's DLLs (and the newer libstdc++/libgcc they were built against)
    # must precede the toolchain's runtime on PATH, as in the Forged wrapper.
    file(TO_NATIVE_PATH "${SKYROADS_ANGLE_ROOT}/bin" angle_bin)
    set_property(TEST gles3_hidden_context_smoke APPEND PROPERTY
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${angle_bin}")
endif()

# ----------------------------------------------------------- track editor
skyroads_test(editor_document_test
    ARGS unit "{OUT}"
    EXPECT_PREFIX "PASS editor-document unit ")
skyroads_test(editor_view_test
    EXPECT_PREFIX "PASS editor-view")
skyroads_test(library_view_test
    EXPECT_PREFIX "PASS library-view")
# Historical editor-format roads (skipped, exit 77, when the tree is absent).
skyroads_test(editor_ro_roundtrip_test
    EXECUTABLE editor_document_test
    ARGS ro "${CMAKE_SOURCE_DIR}/external/skyroads2x/skyroads/roads" "{OUT}"
    EXPECT_PREFIX "PASS editor-document ro ")
skyroads_test(editor_archive_roundtrip_test LABEL assets
    EXECUTABLE editor_document_test
    ARGS archive "{GAME}/ROADS.LZS"
    REQUIRED_FILES ROADS.LZS
    EXPECT_PREFIX "PASS editor-document archive roads=31 ")
skyroads_test(pack_test LABEL assets
    ARGS "{GAME}" "{OUT}"
    REQUIRED_FILES ROADS.LZS
    EXPECT_PREFIX "PASS pack packs=2 ")

# ------------------------------------------------------- verification
# Gameplay verification harness (docs/accuracy/README.md, cmake/verification.cmake).
skyroads_test(verification_state_hash_test
    EXPECT_CONTAINS "PASS verification-state-hash fields=31 padding_independent=yes version=2"
                    "session_hash=0f52be9015d6436a initial_hash=000f65e2817fe72e")

if(TARGET skyroads-verify)
    # TraceHost mirror == shipping ProductHost (run_product_level) on every
    # displayed frame, control read, SFX and final session; all roads,
    # patterns + a tick-indexed random script + DEMO.REC.
    skyroads_test(verification_cross_check_test LABEL assets
        EXECUTABLE skyroads-verify
        ARGS cross-check --game "{GAME}" --frames 600
        REQUIRED_FILES ROADS.LZS DEMO.REC
        EXPECT_PREFIX "PASS verify-cross-check ")
    # Differential fuzzing: run-to-run determinism, presentation independence
    # (null vs digest vs faithful indexed vs enhanced scene/mesh, widescreen,
    # interpolation off), invariants, product-driver agreement.
    # Longer manual mode: skyroads-verify fuzz --game <dir> --long
    skyroads_test(verification_fuzz_test LABEL assets
        EXECUTABLE skyroads-verify
        ARGS fuzz --game "{GAME}" --seeds 3 --frames 500
        REQUIRED_FILES ROADS.LZS
        EXPECT_PREFIX "PASS verify-fuzz ")
    # Ghost runs: real product runs recorded tick by tick (controls + clock)
    # replay identically through the native GameplayStepper.
    skyroads_test(verification_ghost_test LABEL assets
        EXECUTABLE skyroads-verify
        ARGS ghost-check --game "{GAME}" --seeds 2 --frames 600
        REQUIRED_FILES ROADS.LZS
        EXPECT_PREFIX "PASS verify-ghost ")
    # Native RoadRun state machine vs the session through run_product_level:
    # identical frames, control reads, SFX, exit and final state on every
    # road (patterns + random scripts) and DEMO.REC to the road end.
    skyroads_test(verification_roadrun_test LABEL assets
        EXECUTABLE skyroads-verify
        ARGS roadrun-check --game "{GAME}" --seeds 2 --frames 700
        REQUIRED_FILES ROADS.LZS
        EXPECT_PREFIX "PASS verify-roadrun ")
    # DEMO.REC to completion through DemoController.
    skyroads_test(verification_demo_playback_test LABEL assets
        EXECUTABLE skyroads-verify
        ARGS demo --game "{GAME}"
        REQUIRED_FILES DEMO.REC
        PINNED_SHA256 ${SHA_DEMO}
        EXPECT_CONTAINS "DEMO exit=complete product_equals_trace=yes")
    # Per-tick trace file + input script: format and determinism pinned.
    skyroads_test(verification_trace_file_test LABEL assets
        EXECUTABLE skyroads-verify
        ARGS trace --game "{GAME}" --edition skyroads-english --road 7
             --frames 400
             --script "${CMAKE_CURRENT_SOURCE_DIR}/verification_scripts/road07_mixed.inp"
             --out "{OUT}/trace.jsonl"
        REQUIRED_FILES ROADS.LZS
        PINNED_SHA256 ${SHA_ROADS}
        RUNS 2
        EXPECT_PREFIX "SKYROADS_VERIFY_V1 edition=skyroads-english road=7 script=road07_mixed.inp "
        DIGEST_SPEC verification_trace_file.digests)
    # Oracle-verified fixtures: original SKYROADS.EXE under PortForge
    # (docs/accuracy/oracle.md), compared field by field per tick.
    set(SKYROADS_ORACLE_FIXTURES "${CMAKE_CURRENT_SOURCE_DIR}/expected/oracle")
    foreach(pattern cruise slalom jump)
        skyroads_test(verification_oracle_road01_${pattern}_test LABEL assets
            EXECUTABLE skyroads-verify
            ARGS oracle --game "{GAME}" --oracle "${SKYROADS_ORACLE_FIXTURES}/road01_${pattern}.oracle.jsonl"
                 --road 1 --pattern ${pattern}
            REQUIRED_FILES ROADS.LZS
            PINNED_SHA256 ${SHA_ROADS}
            EXPECT_PREFIX "PASS verify-oracle ")
    endforeach()
    skyroads_test(verification_oracle_demo_test LABEL assets
        EXECUTABLE skyroads-verify
        ARGS oracle --game "{GAME}" --oracle "${SKYROADS_ORACLE_FIXTURES}/demo_road00.oracle.jsonl"
             --demo
        REQUIRED_FILES ROADS.LZS DEMO.REC
        PINNED_SHA256 ${SHA_ROADS} ${SHA_DEMO}
        EXPECT_PREFIX "PASS verify-oracle ")
    # The same demo on a machine without a Sound Blaster: the original takes
    # its PC-speaker path, and sound_fx_time is compared on every tick.
    skyroads_test(verification_oracle_demo_speaker_test LABEL assets
        EXECUTABLE skyroads-verify
        ARGS oracle --game "{GAME}" --oracle "${SKYROADS_ORACLE_FIXTURES}/demo_road00_speaker.oracle.jsonl"
             --demo --sound speaker
        REQUIRED_FILES ROADS.LZS DEMO.REC
        PINNED_SHA256 ${SHA_ROADS} ${SHA_DEMO}
        EXPECT_PREFIX "PASS verify-oracle ")
    # Pixel-exact faithful mode: every displayed frame of the same runs
    # (64000 indices and the DAC) equals the original's, by hash. Only the
    # hashes are committed (docs/accuracy/oracle.md).
    foreach(pattern cruise slalom jump)
        skyroads_test(verification_frames_road01_${pattern}_test LABEL assets
            EXECUTABLE skyroads-verify
            ARGS frames --game "{GAME}" --edition skyroads-english
                 --check "${SKYROADS_ORACLE_FIXTURES}/road01_${pattern}.frames.txt"
                 --road 1 --pattern ${pattern}
            REQUIRED_FILES ROADS.LZS
            PINNED_SHA256 ${SHA_ROADS}
            EXPECT_PREFIX "PASS verify-frames ")
    endforeach()
    skyroads_test(verification_frames_demo_test LABEL assets
        EXECUTABLE skyroads-verify
        ARGS frames --game "{GAME}" --edition skyroads-english
             --check "${SKYROADS_ORACLE_FIXTURES}/demo_road00.frames.txt" --demo
        REQUIRED_FILES ROADS.LZS DEMO.REC
        PINNED_SHA256 ${SHA_ROADS} ${SHA_DEMO}
        EXPECT_PREFIX "PASS verify-frames ")
    # Feature scenarios (skyroads-verify coverage, then tools/oracle_trace.py
    # --script --road N --frames --fixture): the committed frame-indexed input
    # script on road N, state per tick and every frame against the original.
    foreach(scenario road05_roof road11_jump_adjust road20_tunnel road21_slippery
            road24_supplies road27_brake road27_oxygen_out road30_explosion road30_fire
            road30_wall)
        string(REGEX REPLACE "^road0*([0-9]+)_.*$" "\\1" scenario_road "${scenario}")
        skyroads_test(verification_oracle_${scenario}_test LABEL assets
            EXECUTABLE skyroads-verify
            ARGS oracle --game "{GAME}" --oracle "${SKYROADS_ORACLE_FIXTURES}/${scenario}.oracle.jsonl"
                 --road ${scenario_road} --script "${SKYROADS_ORACLE_FIXTURES}/${scenario}.input.txt"
            REQUIRED_FILES ROADS.LZS
            PINNED_SHA256 ${SHA_ROADS}
            EXPECT_PREFIX "PASS verify-oracle ")
        skyroads_test(verification_frames_${scenario}_test LABEL assets
            EXECUTABLE skyroads-verify
            ARGS frames --game "{GAME}" --edition skyroads-english
                 --check "${SKYROADS_ORACLE_FIXTURES}/${scenario}.frames.txt"
                 --road ${scenario_road} --script "${SKYROADS_ORACLE_FIXTURES}/${scenario}.input.txt"
            REQUIRED_FILES ROADS.LZS
            PINNED_SHA256 ${SHA_ROADS}
            EXPECT_PREFIX "PASS verify-frames ")
    endforeach()
    # The replay player (ReplayPlayback + show_view_state) shows the same
    # frames as the original: from the start, and after a seek mid-run.
    foreach(start 0 150)
        skyroads_test(verification_frames_replay_road27_brake_${start}_test LABEL assets
            EXECUTABLE skyroads-verify
            ARGS frames --game "{GAME}" --edition skyroads-english
                 --check "${SKYROADS_ORACLE_FIXTURES}/road27_brake.frames.txt"
                 --road 27 --script "${SKYROADS_ORACLE_FIXTURES}/road27_brake.input.txt" --replay ${start}
            REQUIRED_FILES ROADS.LZS
            PINNED_SHA256 ${SHA_ROADS}
            EXPECT_PREFIX "PASS verify-frames ")
    endforeach()
    # Second fuzz edition with entirely different roads (Xmas), if present.
    if(IS_DIRECTORY "${CMAKE_SOURCE_DIR}/games/skyroads-engxmas")
        skyroads_test(verification_fuzz_engxmas_test LABEL assets
            EXECUTABLE skyroads-verify
            ARGS fuzz --game "${CMAKE_SOURCE_DIR}/games/skyroads-engxmas"
                 --seeds 1 --frames 500 --seed-base 7
            EXPECT_PREFIX "PASS verify-fuzz ")
    endif()
    # Golden trace digests per edition. Registered only for
    # editions present under games/ (the data is not redistributable).
    foreach(edition skyroads-english skyroads-english-1994 skyroads-french
                    skyroads-german skyroads-engxmas skyroads-germxmas)
        set(edition_dir "${CMAKE_SOURCE_DIR}/games/${edition}")
        if(IS_DIRECTORY "${edition_dir}")
            skyroads_test(verification_golden_${edition}_test LABEL assets
                EXECUTABLE skyroads-verify
                ARGS golden --game "${edition_dir}"
                     --check "${SKYROADS_TEST_EXPECTED}/verification_golden_${edition}.txt"
                EXPECT_PREFIX "PASS verify-golden ")
        endif()
    endforeach()
endif()

# Machine-readable accuracy report: schema + every referenced test exists.
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    add_test(NAME verification_accuracy_report_test
        COMMAND "${Python3_EXECUTABLE}" -I
                "${CMAKE_SOURCE_DIR}/tools/accuracy_report.py" --check
                --ctest-dir "${CMAKE_BINARY_DIR}"
                "${CMAKE_SOURCE_DIR}/docs/accuracy/accuracy-report.json")
    set_tests_properties(verification_accuracy_report_test PROPERTIES
        LABELS unit
        PASS_REGULAR_EXPRESSION "PASS accuracy-report "
        TIMEOUT ${SKYROADS_TEST_TIMEOUT})
endif()
