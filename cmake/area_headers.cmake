# Targets that test the headers of src/ as a user of the library meets them. Included after every
# other area, since it reads the libraries they define. See cmake/AadpTargets.cmake for helpers.
#
#   aadp_header_alone   one generated translation unit per header, which includes it twice: each
#                       header compiles alone, and its include guard holds. Part of the build.
#   aadp_header_link    a program of four generated translation units, two pairs, each pair
#                       one unit in order and one in reverse order; every header is in at least
#                       two of them, and every two headers share a unit unless they are kept
#                       apart below: it links only if no header defines a symbol that is not
#                       inline. Built, and run by ctest.
#   aadp_compile_fail_* misuse that the tape's types refuse at compile time, each beside a control
#                       that differs only in the misuse (tests/compile_fail/).
#
# The header list is read from the tree, so a new header is covered with no new line here. Every
# unit is compiled with the project's warnings and the usage requirements of the libraries of
# src/: those whose sources all lie in src/ or the generated directory. None of these units is in
# compile_commands.json: they hold no code of their own to tidy, and the misuse ones do not
# compile by design.
#
# A header that fails here is a finding, not something to work around. It would be listed below
# as "<path under src/>: <reason>" and left out of both header targets.
set(_aadp_header_exclusions)

# Two groups of headers that cannot share a translation unit, each compiling alone. Under GCC's
# -Wshadow, which the project's warnings make an error, the enumerator SetupError::kSpan of
# src/f32/cpu_pricer.hpp shadows the namespace constant kSpan of src/f32/contracts.hpp. Both are
# measured code and are left as they are. The first group is cpu_pricer.hpp with the headers that
# include it; the first pair of link units leaves it out, the second pair leaves out the second
# group, so every other pair of headers still meets in a unit and every header is in two.
set(_aadp_header_apart_first f32/cpu_pricer.hpp f32/paired.hpp metal/metal_backend.hpp)
set(_aadp_header_apart_second f32/contracts.hpp)

if(AADP_BUILD_TESTS)
  file(GLOB_RECURSE _aadp_headers RELATIVE "${PROJECT_SOURCE_DIR}/src" CONFIGURE_DEPENDS
    "${PROJECT_SOURCE_DIR}/src/*.hpp")
  list(SORT _aadp_headers)
  foreach(_apart IN LISTS _aadp_header_apart_first _aadp_header_apart_second)
    if(NOT _apart IN_LIST _aadp_headers)
      message(FATAL_ERROR "Header test: ${_apart}, kept apart above, is not a header of src/")
    endif()
  endforeach()
  foreach(_exclusion IN LISTS _aadp_header_exclusions)
    string(REGEX REPLACE ":.*" "" _excluded "${_exclusion}")
    list(REMOVE_ITEM _aadp_headers "${_excluded}")
    message(STATUS "Header test leaves out ${_exclusion}")
  endforeach()

  get_property(_aadp_targets DIRECTORY "${PROJECT_SOURCE_DIR}" PROPERTY BUILDSYSTEM_TARGETS)
  set(_aadp_src_libraries)
  foreach(_target IN LISTS _aadp_targets)
    get_target_property(_type ${_target} TYPE)
    if(NOT _target MATCHES "^aadp_" OR NOT _type STREQUAL "STATIC_LIBRARY")
      continue()
    endif()
    get_target_property(_sources ${_target} SOURCES)
    set(_in_src TRUE)
    foreach(_source IN LISTS _sources)
      string(FIND "${_source}" "src/" _relative)
      string(FIND "${_source}" "${PROJECT_SOURCE_DIR}/src/" _absolute)
      string(FIND "${_source}" "${AADP_GENERATED_DIR}/" _generated)
      if(NOT _relative EQUAL 0 AND NOT _absolute EQUAL 0 AND NOT _generated EQUAL 0)
        set(_in_src FALSE)
      endif()
    endforeach()
    if(_in_src)
      list(APPEND _aadp_src_libraries ${_target})
    endif()
  endforeach()

  set(_aadp_header_dir "${PROJECT_BINARY_DIR}/header_test")
  set(_aadp_alone_sources)
  set(_aadp_forward_first "")
  set(_aadp_backward_first "")
  set(_aadp_forward_second "")
  set(_aadp_backward_second "")
  foreach(_header IN LISTS _aadp_headers)
    string(REPLACE "/" "__" _name "${_header}")
    set(_unit "${_aadp_header_dir}/alone/${_name}.cpp")
    file(CONFIGURE OUTPUT "${_unit}"
      CONTENT "#include \"${_header}\"\n#include \"${_header}\"\n")
    list(APPEND _aadp_alone_sources "${_unit}")
    if(NOT _header IN_LIST _aadp_header_apart_first)
      string(APPEND _aadp_forward_first "#include \"${_header}\"\n")
      string(PREPEND _aadp_backward_first "#include \"${_header}\"\n")
    endif()
    if(NOT _header IN_LIST _aadp_header_apart_second)
      string(APPEND _aadp_forward_second "#include \"${_header}\"\n")
      string(PREPEND _aadp_backward_second "#include \"${_header}\"\n")
    endif()
  endforeach()
  file(CONFIGURE OUTPUT "${_aadp_header_dir}/link_first.cpp" CONTENT "${_aadp_forward_first}")
  file(CONFIGURE OUTPUT "${_aadp_header_dir}/link_second.cpp"
    CONTENT "${_aadp_backward_first}\nint main() { return 0; }\n")
  file(CONFIGURE OUTPUT "${_aadp_header_dir}/link_third.cpp" CONTENT "${_aadp_forward_second}")
  file(CONFIGURE OUTPUT "${_aadp_header_dir}/link_fourth.cpp" CONTENT "${_aadp_backward_second}")

  add_library(aadp_header_alone OBJECT ${_aadp_alone_sources})
  add_executable(aadp_header_link
    "${_aadp_header_dir}/link_first.cpp" "${_aadp_header_dir}/link_second.cpp"
    "${_aadp_header_dir}/link_third.cpp" "${_aadp_header_dir}/link_fourth.cpp")
  set_target_properties(aadp_header_link PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/bin")
  foreach(_target IN ITEMS aadp_header_alone aadp_header_link)
    target_include_directories(${_target} PRIVATE
      "${PROJECT_SOURCE_DIR}/src" "${AADP_GENERATED_DIR}")
    target_link_libraries(${_target} PRIVATE aadp_warnings ${_aadp_src_libraries})
    set_target_properties(${_target} PROPERTIES EXPORT_COMPILE_COMMANDS OFF)
  endforeach()
  add_test(NAME aadp_header_link COMMAND aadp_header_link)
  set_tests_properties(aadp_header_link PROPERTIES LABELS "headers;fast")

  # Each runs cmake --build on this tree, so they take one lock and never run two at once.
  if(TARGET aadp_ad)
    foreach(_case IN ITEMS tape_copy tape_scope_conversion real_forged_index dual_absolute_float)
      set(_source "${PROJECT_SOURCE_DIR}/tests/compile_fail/${_case}.cpp")
      foreach(_kind IN ITEMS control misuse)
        set(_target aadp_compile_fail_${_case}_${_kind})
        add_library(${_target} OBJECT EXCLUDE_FROM_ALL "${_source}")
        target_link_libraries(${_target} PRIVATE aadp_warnings aadp_ad)
        set_target_properties(${_target} PROPERTIES EXPORT_COMPILE_COMMANDS OFF)
      endforeach()
      target_compile_definitions(aadp_compile_fail_${_case}_misuse PRIVATE AADP_MISUSE)
      add_test(NAME aadp_compile_fail_${_case}
        COMMAND "${CMAKE_COMMAND}" "-DBUILD_DIR=${PROJECT_BINARY_DIR}" "-DSOURCE=${_source}"
                "-DCONTROL=aadp_compile_fail_${_case}_control"
                "-DMISUSE=aadp_compile_fail_${_case}_misuse"
                -P "${PROJECT_SOURCE_DIR}/tests/compile_fail/run_compile_fail.cmake")
      set_tests_properties(aadp_compile_fail_${_case} PROPERTIES
        LABELS "headers;fast" RESOURCE_LOCK aadp_build_tree)
    endforeach()
  endif()
endif()
