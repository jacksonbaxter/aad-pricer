# One compile-failure test: the control target must build, and the misuse target, the same
# source with AADP_MISUSE defined, must not, with a diagnostic that matches the source's
# "// expect: <regex>" line, so that a refusal for any other reason fails the test.
#
#   cmake -DBUILD_DIR=<build tree> -DSOURCE=<snippet> -DCONTROL=<target> -DMISUSE=<target>
#         -P tests/compile_fail/run_compile_fail.cmake
#
# The regex holds text that both clang and gcc print for the refusal. Both builds run with
# LC_ALL=C: in a UTF-8 locale gcc quotes names in typographic quotes, which the regexes, written
# with ASCII ones, would not match.
foreach(_variable IN ITEMS BUILD_DIR SOURCE CONTROL MISUSE)
  if(NOT DEFINED ${_variable})
    message(FATAL_ERROR "run_compile_fail: -D${_variable}=<value> is required")
  endif()
endforeach()

file(STRINGS "${SOURCE}" _expect REGEX "^// expect: ")
list(LENGTH _expect _count)
if(NOT _count EQUAL 1)
  message(FATAL_ERROR "run_compile_fail: ${SOURCE} needs exactly one '// expect: ' line")
endif()
string(REGEX REPLACE "^// expect: " "" _expect "${_expect}")

execute_process(
  COMMAND "${CMAKE_COMMAND}" -E env LC_ALL=C
          "${CMAKE_COMMAND}" --build "${BUILD_DIR}" --target "${CONTROL}" --parallel 1
  RESULT_VARIABLE _control_result OUTPUT_VARIABLE _control_output ERROR_VARIABLE _control_output)
if(NOT _control_result EQUAL 0)
  message(FATAL_ERROR "run_compile_fail: the control ${CONTROL} does not build, so the test "
                      "proves nothing:\n${_control_output}")
endif()

execute_process(
  COMMAND "${CMAKE_COMMAND}" -E env LC_ALL=C
          "${CMAKE_COMMAND}" --build "${BUILD_DIR}" --target "${MISUSE}" --parallel 1
  RESULT_VARIABLE _misuse_result OUTPUT_VARIABLE _misuse_output ERROR_VARIABLE _misuse_output)
if(_misuse_result EQUAL 0)
  message(FATAL_ERROR "run_compile_fail: the misuse ${MISUSE} built: nothing refused it")
endif()
if(NOT _misuse_output MATCHES "${_expect}")
  message(FATAL_ERROR "run_compile_fail: the misuse ${MISUSE} was refused, but not with "
                      "'${_expect}':\n${_misuse_output}")
endif()
message(STATUS "run_compile_fail: ${CONTROL} builds; ${MISUSE} refused with '${_expect}'")
