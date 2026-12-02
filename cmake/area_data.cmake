# Targets for the data area. See cmake/AadpTargets.cmake for the helpers.
aadp_library(aadp_data
  SOURCES
    src/data/attribution.cpp
    src/data/calibration_set.cpp
    src/data/cp950.cpp
    src/data/decimal.cpp
    src/data/forwards.cpp
    src/data/taifex_csv.cpp
    src/data/taifex_futures.cpp
    src/data/taifex_options.cpp)

aadp_test(aadp_data_tests
  SOURCES
    tests/data/attribution_test.cpp
    tests/data/calibration_set_test.cpp
    tests/data/cp950_test.cpp
    tests/data/decimal_test.cpp
    tests/data/forwards_test.cpp
    tests/data/taifex_futures_test.cpp
    tests/data/taifex_options_test.cpp
  LINK aadp_data)

# Skips, visibly, when data/ has no capture. See scripts/fetch_data.sh.
aadp_test(aadp_data_realdata_tests
  SOURCES tests/data/realdata_test.cpp
  LINK aadp_data
  LABELS realdata)

aadp_tool(chain_profile
  SOURCES tools/chain_profile/main.cpp
  LINK aadp_data)

aadp_test(aadp_chain_profile_tests
  SOURCES tests/data/chain_profile_test.cpp
  LINK aadp_data)

if(AADP_BUILD_TESTS)
  add_dependencies(aadp_chain_profile_tests chain_profile)
  target_compile_definitions(aadp_chain_profile_tests PRIVATE
    AADP_CHAIN_PROFILE_PATH="$<TARGET_FILE:chain_profile>"
    AADP_DATA_TEST_SCRATCH="${PROJECT_BINARY_DIR}/data_test_scratch/chain_profile")

  add_test(NAME data_fetch_script
    COMMAND bash "${PROJECT_SOURCE_DIR}/tests/data/fetch_data_test.sh"
            "${PROJECT_BINARY_DIR}/data_test_scratch/fetch_data"
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
  set_tests_properties(data_fetch_script PROPERTIES LABELS "unit;fast")

  # The repo scan's notes-file rule: a tracked agent notes file fails it at any path.
  # Also the scan's one user-name exception, the repository address in CITATION.cff.
  find_package(Python3 COMPONENTS Interpreter REQUIRED)
  add_test(NAME data_repo_scan_script
    COMMAND "${Python3_EXECUTABLE}" -I "${PROJECT_SOURCE_DIR}/tests/data/scan_repo_test.py"
            "${PROJECT_BINARY_DIR}/data_test_scratch/scan_repo"
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
  set_tests_properties(data_repo_scan_script PROPERTIES LABELS "unit;fast")

  # The per-commit verifier's tree sync, alone and in the verifier, with no rsync on PATH.
  add_test(NAME data_verify_commits_script
    COMMAND "${Python3_EXECUTABLE}" -I "${PROJECT_SOURCE_DIR}/tests/data/verify_commits_test.py"
            "${PROJECT_BINARY_DIR}/data_test_scratch/verify_commits"
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
  set_tests_properties(data_verify_commits_script PROPERTIES LABELS "unit;fast")

  # The test runner's fuzz slices, timeouts, wrapper and symbolizer guard, on fake targets.
  add_test(NAME data_run_tests_script
    COMMAND "${Python3_EXECUTABLE}" -I "${PROJECT_SOURCE_DIR}/tests/data/run_tests_test.py"
            "${PROJECT_BINARY_DIR}/data_test_scratch/run_tests"
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
  set_tests_properties(data_run_tests_script PROPERTIES LABELS "unit")

  # The fault runner's own tests: what caught means, on small projects that the file configures
  # and builds, so it needs cmake, ninja and a compiler. Alone, since its scratch directory,
  # build/fault-selftest/, is fixed and aadp_git_environment_script runs one of its tests too.
  add_test(NAME data_fault_injection_script
    COMMAND "${Python3_EXECUTABLE}" -I "${PROJECT_SOURCE_DIR}/faults/test_fault_injection.py"
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
  set_tests_properties(data_fault_injection_script PROPERTIES
    LABELS "unit" RUN_SERIAL TRUE TIMEOUT 900)

  # The test above is registered; fault ctest-fault-runner-tests-dropped removes it.
  add_test(NAME data_fault_injection_registered
    COMMAND "${CMAKE_CTEST_COMMAND}" --test-dir "${PROJECT_BINARY_DIR}" -N
            -R "^data_fault_injection_script$")
  set_tests_properties(data_fault_injection_registered PROPERTIES
    LABELS "unit;fast" PASS_REGULAR_EXPRESSION "Total Tests: 1")

  # Each ctest run of the workflow and the verifier that writes a junit file keeps a passing
  # test's whole output, so that run_tests.py sees a late "SKIP " line.
  add_test(NAME data_ci_workflow_script
    COMMAND "${Python3_EXECUTABLE}" -I "${PROJECT_SOURCE_DIR}/tests/data/ci_workflow_test.py"
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
  set_tests_properties(data_ci_workflow_script PROPERTIES LABELS "unit;fast")
  # Every test labelled simd in this build can run in the lane jobs: its command is a target the
  # build makes, on the workflow's list. Run on a built tree, where gtest's tests are listed.
  add_test(NAME data_ci_simd_lanes_script
    COMMAND "${Python3_EXECUTABLE}" -I "${PROJECT_SOURCE_DIR}/tests/data/ci_workflow_test.py"
            simd "${CMAKE_CTEST_COMMAND}" "${PROJECT_BINARY_DIR}"
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
  set_tests_properties(data_ci_simd_lanes_script PROPERTIES LABELS "unit")

  # check_fault_counts.py on made-up trees: README.md's fault counts against the manifest's.
  add_test(NAME data_fault_counts_script
    COMMAND "${Python3_EXECUTABLE}" -I "${PROJECT_SOURCE_DIR}/tests/data/fault_counts_test.py"
            "${PROJECT_BINARY_DIR}/fault_counts_test"
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
  set_tests_properties(data_fault_counts_script PROPERTIES LABELS "unit;fast")

  # check_writeup_figures.py on made-up trees: each class of literal row holding and failing, a
  # row without a recipe and a recipe without a row.
  add_test(NAME data_writeup_figures_script
    COMMAND "${Python3_EXECUTABLE}" -I "${PROJECT_SOURCE_DIR}/tests/data/writeup_figures_test.py"
            "${PROJECT_BINARY_DIR}/writeup_figures_test"
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
  set_tests_properties(data_writeup_figures_script PROPERTIES LABELS "unit;fast")

  # The write-up's literal figures on this tree, each recomputed from the files its recipe in
  # scripts/writeup_recipes.csv names or found in the line it names.
  add_test(NAME data_writeup_figures
    COMMAND "${Python3_EXECUTABLE}" -I "${PROJECT_SOURCE_DIR}/scripts/check_writeup_figures.py"
            --root "${PROJECT_SOURCE_DIR}"
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
  set_tests_properties(data_writeup_figures PROPERTIES LABELS "unit;fast")
endif()

aadp_fuzz(fuzz_cp950
  SOURCES fuzz/fuzz_cp950.cpp
  LINK aadp_data
  CORPUS fuzz/fuzz_cp950_corpus)

aadp_fuzz(fuzz_taifex_options
  SOURCES fuzz/fuzz_taifex_options.cpp
  LINK aadp_data
  CORPUS fuzz/fuzz_taifex_options_corpus)

aadp_fuzz(fuzz_taifex_futures
  SOURCES fuzz/fuzz_taifex_futures.cpp
  LINK aadp_data
  CORPUS fuzz/fuzz_taifex_futures_corpus)
