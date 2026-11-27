# Targets for the usage examples. See cmake/AadpTargets.cmake for the helpers.
#
# examples/ holds short programs that use the library as its own code does. Every preset builds
# them, and ctest runs each through a checker that judges its printed numbers against a closed
# form by the tolerance rule, so an example that stops compiling or starts printing wrong numbers
# fails the build or the suite.
if(TARGET aadp_ad)
  aadp_tool(aadp_example_price_asian
    SOURCES examples/price_asian.cpp
    LINK aadp_ad)
  if(AADP_BUILD_TESTS AND TARGET aadp_oracle_lib)
    aadp_tool(aadp_example_price_asian_check
      SOURCES tests/examples/check_price_asian.cpp
      LINK aadp_oracle_lib)
    add_test(NAME aadp_example_price_asian
      COMMAND "${CMAKE_COMMAND}" "-DEXAMPLE=$<TARGET_FILE:aadp_example_price_asian>"
              "-DCHECK=$<TARGET_FILE:aadp_example_price_asian_check>"
              -P "${PROJECT_SOURCE_DIR}/tests/examples/run_example_check.cmake"
      WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
    set_tests_properties(aadp_example_price_asian PROPERTIES LABELS "examples;fast")
  endif()
endif()
