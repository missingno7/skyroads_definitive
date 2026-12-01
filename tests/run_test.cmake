# CTest driver for the ported Forged tests.
#
# Re-implements, without Python, the acceptance checks the Forged
# scripts/test_*.py wrappers performed around each C++ test binary:
# pinned input digests, exact or marker stdout records, output-file
# digests, and repeated-run determinism.
#
# Invoked as `cmake -D... -P run_test.cmake`. Every list-valued variable
# uses `|` as its separator (CTest command lines cannot carry `;`).
#
#   TEST_EXE          test executable
#   TEST_ARGS         arguments; `{GAME}` expands to the game directory,
#                     `{OUT}` to OUT_DIR
#   NEEDS_GAME        ON: read SKYROADS_TEST_GAME_DIR, skip (77) if absent
#   REQUIRED_FILES    files that must exist in the game directory, else skip
#   PINNED_SHA256     NAME=sha256 entries; NAME is relative to the game
#                     directory unless absolute. A mismatch fails the test.
#   EXPECT_STDOUT     exact expected stdout (surrounding whitespace ignored)
#   EXPECT_PREFIX     required stdout prefix
#   EXPECT_CONTAINS   required stdout substrings
#   RUNS              run the binary N times and require identical stdout
#   OUT_DIR           scratch directory for output files (recreated)
#   DIGEST_TOOL       digest_check executable
#   DIGEST_SPEC       spec file checked against OUT_DIR after the run

cmake_minimum_required(VERSION 3.29)

function(split_bars out value)
    if("${value}" STREQUAL "")
        set(${out} "" PARENT_SCOPE)
    else()
        string(REPLACE "|" ";" list "${value}")
        set(${out} "${list}" PARENT_SCOPE)
    endif()
endfunction()

function(skip_test reason)
    message("SKIP: ${reason}")
    cmake_language(EXIT 77)
endfunction()

function(fail_test reason)
    message("FAIL: ${reason}")
    cmake_language(EXIT 1)
endfunction()

set(game_dir "")
if(NEEDS_GAME)
    set(game_dir "$ENV{SKYROADS_TEST_GAME_DIR}")
    if(game_dir STREQUAL "")
        skip_test("SKYROADS_TEST_GAME_DIR is not set")
    endif()
    file(TO_CMAKE_PATH "${game_dir}" game_dir)
    if(NOT IS_DIRECTORY "${game_dir}")
        skip_test("game directory is unavailable: ${game_dir}")
    endif()
    split_bars(required "${REQUIRED_FILES}")
    foreach(name IN LISTS required)
        if(NOT EXISTS "${game_dir}/${name}")
            skip_test("game directory lacks ${name}: ${game_dir}")
        endif()
    endforeach()
endif()

split_bars(pins "${PINNED_SHA256}")
foreach(pin IN LISTS pins)
    string(FIND "${pin}" "=" eq REVERSE)
    string(SUBSTRING "${pin}" 0 ${eq} name)
    math(EXPR hash_begin "${eq} + 1")
    string(SUBSTRING "${pin}" ${hash_begin} -1 expected)
    if(IS_ABSOLUTE "${name}")
        set(path "${name}")
    else()
        set(path "${game_dir}/${name}")
    endif()
    if(NOT EXISTS "${path}")
        if(NEEDS_GAME AND NOT IS_ABSOLUTE "${name}")
            skip_test("game directory lacks pinned input ${name}")
        endif()
        fail_test("pinned input is missing: ${path}")
    endif()
    file(SHA256 "${path}" actual)
    if(NOT actual STREQUAL expected)
        fail_test("${name} SHA-256 ${actual} != pinned ${expected}")
    endif()
endforeach()
list(LENGTH pins pin_count)

if(OUT_DIR)
    file(REMOVE_RECURSE "${OUT_DIR}")
    file(MAKE_DIRECTORY "${OUT_DIR}")
endif()

split_bars(raw_args "${TEST_ARGS}")
set(args "")
foreach(arg IN LISTS raw_args)
    string(REPLACE "{GAME}" "${game_dir}" arg "${arg}")
    string(REPLACE "{OUT}" "${OUT_DIR}" arg "${arg}")
    list(APPEND args "${arg}")
endforeach()

if(NOT RUNS)
    set(RUNS 1)
endif()
set(first_stdout "")
foreach(run RANGE 1 ${RUNS})
    execute_process(
        COMMAND "${TEST_EXE}" ${args}
        RESULT_VARIABLE code
        OUTPUT_VARIABLE stdout
        ECHO_OUTPUT_VARIABLE
        ECHO_ERROR_VARIABLE)
    if(code EQUAL 77)
        skip_test("test binary requested skip")
    endif()
    if(NOT code EQUAL 0)
        fail_test("${TEST_EXE} exited with ${code} (run ${run})")
    endif()
    string(STRIP "${stdout}" stdout)
    if(run EQUAL 1)
        set(first_stdout "${stdout}")
    elseif(NOT stdout STREQUAL first_stdout)
        fail_test("stdout changed between deterministic runs 1 and ${run}")
    endif()
endforeach()
set(stdout "${first_stdout}")

if(DEFINED EXPECT_STDOUT AND NOT stdout STREQUAL EXPECT_STDOUT)
    fail_test("acceptance record differs:\n  expected: ${EXPECT_STDOUT}\n  actual:   ${stdout}")
endif()
if(DEFINED EXPECT_PREFIX)
    string(FIND "${stdout}" "${EXPECT_PREFIX}" at)
    if(NOT at EQUAL 0)
        fail_test("stdout does not start with '${EXPECT_PREFIX}'")
    endif()
endif()
split_bars(markers "${EXPECT_CONTAINS}")
foreach(marker IN LISTS markers)
    string(FIND "${stdout}" "${marker}" at)
    if(at EQUAL -1)
        fail_test("stdout omitted marker '${marker}'")
    endif()
endforeach()

if(DIGEST_SPEC)
    execute_process(
        COMMAND "${DIGEST_TOOL}" "${DIGEST_SPEC}" "${OUT_DIR}"
        RESULT_VARIABLE code
        ECHO_OUTPUT_VARIABLE
        OUTPUT_VARIABLE digest_stdout
        ECHO_ERROR_VARIABLE)
    if(NOT code EQUAL 0)
        fail_test("output digests differ from ${DIGEST_SPEC}")
    endif()
endif()

message("PASS driver pinned_inputs=${pin_count} runs=${RUNS}")
