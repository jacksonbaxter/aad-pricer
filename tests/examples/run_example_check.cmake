# Runs a usage example with its output piped into its checker, and fails unless both exit 0.
#
#   cmake -DEXAMPLE=<program> -DCHECK=<program> -P tests/examples/run_example_check.cmake
#
# The checker echoes what it read, so the example's output is in the test's log.
foreach(_variable IN ITEMS EXAMPLE CHECK)
  if(NOT DEFINED ${_variable})
    message(FATAL_ERROR "run_example_check: -D${_variable}=<program> is required")
  endif()
endforeach()
execute_process(COMMAND "${EXAMPLE}" COMMAND "${CHECK}" RESULTS_VARIABLE _results)
list(LENGTH _results _count)
list(GET _results 0 _example)
list(GET _results 1 _check)
if(NOT _count EQUAL 2 OR NOT _example STREQUAL "0" OR NOT _check STREQUAL "0")
  message(FATAL_ERROR "run_example_check: the example exited ${_example}, the check ${_check}")
endif()
