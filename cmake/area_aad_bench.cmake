# The AAD benchmark: bump and revalue, the tape, the hand adjoint and
# the lane primal and vector tape against the scalar primal. See cmake/AadpTargets.cmake for the
# helpers. It needs the pricer area's tape, the simd area's lanes and the bench area's harness, so
# it comes after all three.
if(NOT TARGET aadp_ad OR NOT TARGET aadp_simd_ad)
  return()
endif()

# The workloads, the h study and the in-run checks. The checks state the association bound of
# src/ad/bounds.hpp. Nothing here reads test code.
aadp_library(aadp_aad_bench_lib
  SOURCES
    bench/aad_workloads.cpp
    bench/aad_checks.cpp
    bench/bump_study.cpp
    bench/rss_probe.cpp
  LINK aadp_ad aadp_simd_ad aadp_platform)
target_include_directories(aadp_aad_bench_lib PUBLIC "${PROJECT_SOURCE_DIR}/bench")

aadp_tool(aadp_bump_study
  SOURCES bench/bump_study_main.cpp
  LINK aadp_aad_bench_lib)

if(TARGET aadp_bench_harness)
  aadp_bench(aadp_bench_aad
    SOURCES bench/aad_bench.cpp
    LINK aadp_aad_bench_lib aadp_bench_harness
    CUSTOM_MAIN)
endif()

aadp_test(aadp_aad_bench_unit
  SOURCES tests/bench/aad_bench_test.cpp tests/bench/bump_study_test.cpp
    tests/bench/lax_wendroff_test.cpp tests/bench/rss_probe_test.cpp
  LINK aadp_aad_bench_lib
  LABELS unit bench)
# The probe's runs of the real binary need it built; without benchmarks they are left out.
if(TARGET aadp_aad_bench_unit AND TARGET aadp_bench_aad)
  target_compile_definitions(aadp_aad_bench_unit PRIVATE
    AADP_BENCH_AAD_BIN="$<TARGET_FILE:aadp_bench_aad>")
  add_dependencies(aadp_aad_bench_unit aadp_bench_aad)
endif()

if(AADP_BUILD_TESTS)
  # The committed halving evidence must choose the committed steps.
  add_test(NAME aadp_bump_study_committed
    COMMAND aadp_bump_study --verify=bench/bump_size_study.csv
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
  set_tests_properties(aadp_bump_study_committed PROPERTIES LABELS "bench;fast")
endif()

if(AADP_BUILD_TESTS AND TARGET aadp_bench_aad)
  # Every workload and variant at 1/500 of its paths, with three worker threads on the threaded
  # workloads, through the harness: every in-run check must pass. Small enough for the tsan preset,
  # which is where the threaded benchmark code is checked. Its numbers are not results.
  add_test(NAME aadp_bench_aad_smoke_reduced_size_not_a_result
    COMMAND aadp_bench_aad --aadp-scale=500 --aadp-threads=3 --aadp-require-valid --batches=1
      --repetitions=1 --warmup-ms=0 --gb-warmup-s=0.001
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
  set_tests_properties(aadp_bench_aad_smoke_reduced_size_not_a_result PROPERTIES
    LABELS "bench;threads;tsan")
endif()

if(AADP_BUILD_TESTS)
  # The code the reported runs measured, comments aside, against scripts/measured_sources.csv,
  # and the check's own rules and modes on scratch trees. The check against the pinned commits
  # themselves, read through scripts/commit_ids.csv, needs history, which CI's measured-sources job
  # has.
  find_package(Python3 COMPONENTS Interpreter REQUIRED)
  add_test(NAME aadp_measured_sources
    COMMAND "${Python3_EXECUTABLE}" -I "${PROJECT_SOURCE_DIR}/scripts/check_measured_sources.py"
      check
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
  set_tests_properties(aadp_measured_sources PROPERTIES LABELS "unit;fast")
  add_test(NAME aadp_measured_sources_script
    COMMAND "${Python3_EXECUTABLE}" -I "${PROJECT_SOURCE_DIR}/tests/bench/measured_sources_test.py"
      "${PROJECT_BINARY_DIR}/bench-test-scratch/measured-sources"
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
  set_tests_properties(aadp_measured_sources_script PROPERTIES LABELS "unit;fast")
  # The map of commit ids, scripts/commit_ids.csv, on the tree: its form, each row cited by a
  # tracked file in its longest form, no word matching two rows, and the ids at strict positions
  # through it. That needs no history; the check against the history (each row's commit and
  # tree) runs in CI's measured-sources job and in scripts/check.sh's commit-ids step. Then the
  # check's modes and the command docs/FAILING_COMMITS.md gives, on scratch repositories.
  add_test(NAME aadp_commit_ids
    COMMAND "${Python3_EXECUTABLE}" -I "${PROJECT_SOURCE_DIR}/scripts/check_commit_ids.py" check
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
  set_tests_properties(aadp_commit_ids PROPERTIES LABELS "unit;fast")
  add_test(NAME aadp_commit_ids_script
    COMMAND "${Python3_EXECUTABLE}" -I "${PROJECT_SOURCE_DIR}/tests/bench/commit_ids_test.py"
      "${PROJECT_BINARY_DIR}/bench-test-scratch/commit-ids"
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
  set_tests_properties(aadp_commit_ids_script PROPERTIES LABELS "unit;fast")
  # The vectorisation record's script (registered run 5) on synthetic sources, records and a
  # stand-in compiler: every refusal, and both shapes of the bench file.
  add_test(NAME aadp_simd_vectorisation_record_script
    COMMAND "${Python3_EXECUTABLE}" -I
      "${PROJECT_SOURCE_DIR}/tests/bench/simd_vectorisation_record_test.py"
      "${PROJECT_BINARY_DIR}/bench-test-scratch/simd-vectorisation-record"
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
  set_tests_properties(aadp_simd_vectorisation_record_script PROPERTIES LABELS "unit;fast")
  # The same script with this build's compiler and its command for the pricer's unit, on a fixture
  # with a loop that must be vectorised and a straight-line pair that must be packed: the record
  # must report both, and a record narrowed to one vectoriser must be refused. Only where that
  # command can report both vectorisers at compile time: Clang, Release at -O2 or -O3, no LTO,
  # neither vectoriser off. Elsewhere the test would exit 77, which counts as a skip.
  set(_aadp_release_flags "${CMAKE_CXX_FLAGS} ${CMAKE_CXX_FLAGS_RELEASE}")
  if(CMAKE_CXX_COMPILER_ID MATCHES "Clang" AND CMAKE_BUILD_TYPE STREQUAL "Release"
     AND CMAKE_CXX_FLAGS_RELEASE MATCHES "-O[23]" AND NOT _aadp_release_flags MATCHES "-flto"
     AND NOT _aadp_release_flags MATCHES "-fno-(slp-)?vectorize")
    add_test(NAME aadp_simd_vectorisation_record_compile
      COMMAND "${Python3_EXECUTABLE}" -I
        "${PROJECT_SOURCE_DIR}/tests/bench/simd_vectorisation_record_test.py"
        "${PROJECT_BINARY_DIR}/bench-test-scratch/simd-vectorisation-record-compile"
        --compile "${PROJECT_BINARY_DIR}"
      WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
    set_tests_properties(aadp_simd_vectorisation_record_compile PROPERTIES
      LABELS "unit;fast" SKIP_RETURN_CODE 77)
  endif()
endif()
