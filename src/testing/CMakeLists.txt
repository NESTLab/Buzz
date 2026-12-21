#
# Test programs
#

add_executable(test_layer1 test_layer1.c ../buzz/buzzutils.c)
target_link_libraries(test_layer1 buzz)
add_test(NAME layer1 COMMAND test_layer1)

add_executable(test_layer2 test_layer2.c
  ../buzz/buzzutils.c
  ../buzz/buzzgsl.c)
target_link_libraries(test_layer2 buzz GSL::gsl GSL::gslcblas)
add_test(NAME layer2 COMMAND test_layer2)

add_executable(test_layer3_harness test_layer3_harness.c
  ../buzz/buzzutils.c
  ../buzz/buzzgsl.c
  ../buzz/buzzlinalg.c
  ../buzz/buzzdebug.c
  ../buzz/buzzasm.c)
target_link_libraries(test_layer3_harness buzz GSL::gsl GSL::gslcblas)

add_custom_command(
  OUTPUT  ${CMAKE_CURRENT_BINARY_DIR}/test_layer3.bo
  ${CMAKE_CURRENT_BINARY_DIR}/test_layer3.bdb
  COMMAND $<TARGET_FILE:bzzc>
  -b ${CMAKE_CURRENT_BINARY_DIR}/test_layer3.bo
  -d ${CMAKE_CURRENT_BINARY_DIR}/test_layer3.bdb
  ${CMAKE_CURRENT_SOURCE_DIR}/test_layer3.bzz
  DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/test_layer3.bzz bzzc
)

add_custom_target(test_layer3_bzz ALL
  DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/test_layer3.bo)

add_test(NAME layer3
  COMMAND test_layer3_harness
  ${CMAKE_CURRENT_BINARY_DIR}/test_layer3.bo
  ${CMAKE_CURRENT_BINARY_DIR}/test_layer3.bdb)
set_tests_properties(layer3 PROPERTIES FAIL_REGULAR_EXPRESSION "\\[FAIL\\]")

add_executable(testbuzzdarray testbuzzdarray.c)
target_link_libraries(testbuzzdarray buzz)

add_executable(testbuzzdict testbuzzdict.c)
target_link_libraries(testbuzzdict buzz)

add_executable(testbuzzset testbuzzset.c)
target_link_libraries(testbuzzset buzz)

add_executable(test_buzzc test_buzzc.c)
target_link_libraries(test_buzzc buzzc buzz buzzdbg)
add_test(NAME capi/compiler COMMAND test_buzzc WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
# bzzc --builtins prints the built-in names as a robot description
add_test(NAME bzzc/builtins COMMAND bzzc --builtins)
set_tests_properties(bzzc/builtins PROPERTIES
  PASS_REGULAR_EXPRESSION "function log\\(values\\.\\.\\.\\)\nfunction type\\(x\\)")

add_executable(testbuzzstrman testbuzzstrman.c)
target_link_libraries(testbuzzstrman buzz)

add_executable(testcallclosure testcallclosure.c)
target_link_libraries(testcallclosure buzz)

foreach(_test darray dict set strman)
  add_test(NAME capi/${_test} COMMAND testbuzz${_test})
endforeach(_test)

#
# Multi-robot simulator, for tests
#
add_executable(bzzsim sim/bzzsim.c)
target_link_libraries(bzzsim buzz buzzdbg)

if(ARGOS_FOUND)
  if(ARGOS_BUILD_FOR STREQUAL "simulator")
    include_directories(${ARGOS_INCLUDE_DIRS})
    link_directories(${ARGOS_LIBRARY_DIR})
    link_libraries(${ARGOS_LDFLAGS})
    add_library(testloopfunctions MODULE testloopfunctions.h testloopfunctions.cpp)
    target_link_libraries(testloopfunctions argos3plugin_${ARGOS_BUILD_FOR}_buzz buzz argos3core_${ARGOS_BUILD_FOR})
  endif(ARGOS_BUILD_FOR STREQUAL "simulator")
endif(ARGOS_FOUND)

#
# Test scripts
#

function(_buzz_make_test _script)
  if(ARGN)
    if(NOT ARGV1 STREQUAL "INCLUDES")
      message(FATAL_ERROR "Expected INCLUDES in _buzz_make_test(script INCLUDES ...), got ${ARGV1}")
    endif(NOT ARGV1 STREQUAL "INCLUDES")
    if(ARGC LESS 3)
      message(FATAL_ERROR "Expected scripts to include in _buzz_make_test(script INCLUDES ...)")
    endif(ARGC LESS 3)
    buzz_make(${_script} ${ARGN})
  else(ARGN)
    buzz_make(${_script})
  endif(ARGN)
  add_dependencies(${_script} bzzc)
endfunction(_buzz_make_test)

if(NOT CMAKE_CROSSCOMPILING)
  # Make sure only the locally compiled tools are used
  set(BUZZ_COMPILER $<TARGET_FILE:bzzc>)
  set(BUZZ_BZZ_INCLUDE_DIR
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/include)
  # Initialize Buzz CMake stuff
  set(CMAKE_MODULE_PATH ${CMAKE_SOURCE_DIR}/utility)
  include(UseBuzz)

  _buzz_make_test(test_takeoff_divide_flock.bzz)
  _buzz_make_test(testempty.bzz)
  _buzz_make_test(testif.bzz)
  _buzz_make_test(testdebug.bzz)
  _buzz_make_test(testdocstring.bzz)
  _buzz_make_test(testbehavior.bzz)
  _buzz_make_test(testclosure.bzz)
  _buzz_make_test(testhexagon.bzz)
  _buzz_make_test(testsquare.bzz)
  _buzz_make_test(testgradient.bzz)
  _buzz_make_test(testinclude1.bzz INCLUDES testinclude2.bzz)
  _buzz_make_test(testio.bzz)
  _buzz_make_test(testleds.bzz)
  _buzz_make_test(testmath.bzz)
  _buzz_make_test(testexpressions.bzz)
  _buzz_make_test(testmsg.bzz)
  _buzz_make_test(testneighbors.bzz)
  _buzz_make_test(testparsing.bzz)
  _buzz_make_test(teststigmergy.bzz)
  _buzz_make_test(teststring.bzz INCLUDES ${CMAKE_SOURCE_DIR}/include/string.bzz)
  _buzz_make_test(testswarm.bzz)
  _buzz_make_test(testtable.bzz)
  _buzz_make_test(testvec2.bzz INCLUDES ${CMAKE_SOURCE_DIR}/include/vec2.bzz)
  _buzz_make_test(testwhile.bzz)
  _buzz_make_test(testfor.bzz)
  _buzz_make_test(testmobilecode.bzz)
  _buzz_make_test(testbattery.bzz)
  _buzz_make_test(testtablelib.bzz INCLUDES ${CMAKE_SOURCE_DIR}/include/table.bzz)
  _buzz_make_test(testneighborsmapreduce.bzz INCLUDES ${CMAKE_SOURCE_DIR}/include/neighbors.bzz ${CMAKE_SOURCE_DIR}/include/table.bzz)
  _buzz_make_test(testtype.bzz)
  _buzz_make_test(testmatrix.bzz INCLUDES ${CMAKE_SOURCE_DIR}/include/matrix.bzz)
  _buzz_make_test(testqueue.bzz INCLUDES ${CMAKE_SOURCE_DIR}/include/string.bzz ${CMAKE_SOURCE_DIR}/include/table.bzz)
  _buzz_make_test(testkalman.bzz INCLUDES ${CMAKE_SOURCE_DIR}/include/kalman.bzz)

  add_test(NAME kalman
    COMMAND test_layer3_harness
    ${CMAKE_CURRENT_BINARY_DIR}/testkalman.bo
    ${CMAKE_CURRENT_BINARY_DIR}/testkalman.bdb)
  set_tests_properties(kalman PROPERTIES FAIL_REGULAR_EXPRESSION "\\[FAIL\\]")

  #
  # Tests of the C API
  #
  add_executable(test_capi test_capi.c)
  target_link_libraries(test_capi buzz buzzdbg)
  _buzz_make_test(test_capi.bzz)
  add_test(NAME capi/robots
    COMMAND test_capi
    ${CMAKE_CURRENT_BINARY_DIR}/test_capi.bo
    ${CMAKE_CURRENT_BINARY_DIR}/test_capi.bdb)

  #
  # Script tests: see runtest.py for the format of the files.
  # Names of tests: lang/<script> and swarm/<script>
  #
  find_program(BUZZ_PYTHON3 python3)
  if(BUZZ_PYTHON3)
    set(_tools --bzzc $<TARGET_FILE:bzzc>)
    set(_roundtrip
      --bzzparse $<TARGET_FILE:bzzparse>
      --bzzasm $<TARGET_FILE:bzzasm>)
    set(_sanitized "")
    if(BUZZ_SANITIZE)
      set(_sanitized --sanitized)
    endif(BUZZ_SANITIZE)
    file(GLOB _scripts RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} lang/*.bzz swarm/*.bzz)
    if(BUZZ_SANITIZE)
      # This one takes a minute without sanitizers, and more than ten with them
      list(REMOVE_ITEM _scripts swarm/shape_buzz.bzz)
    endif(BUZZ_SANITIZE)
    foreach(_script ${_scripts})
      string(REPLACE ".bzz" "" _name ${_script})
      add_test(NAME ${_name}
        COMMAND ${BUZZ_PYTHON3} ${CMAKE_CURRENT_SOURCE_DIR}/runtest.py
        ${_tools} ${_roundtrip} --bzzsim $<TARGET_FILE:bzzsim>
        --robot ${CMAKE_CURRENT_SOURCE_DIR}/sim/bzzsim.bzi
        -I ${CMAKE_SOURCE_DIR} ${_sanitized}
        ${CMAKE_CURRENT_SOURCE_DIR}/${_script})
    endforeach(_script)

    #
    # Fuzzers. The number of inputs is small, to keep the tests fast: to look for
    # bugs, run the same programs with more iterations and other seeds.
    #
    set(_knownbug ${BUZZ_PYTHON3} ${CMAKE_CURRENT_SOURCE_DIR}/knownbug.py)
    file(GLOB _scripts lang/*.bzz)
    file(GLOB _robots ${CMAKE_SOURCE_DIR}/robots/*.bzi)
    set(_robot_options --robot ${CMAKE_CURRENT_SOURCE_DIR}/sim/bzzsim.bzi)
    foreach(_robot ${_robots})
      list(APPEND _robot_options --robot ${_robot})
    endforeach()
    add_test(NAME fuzz/scripts
      COMMAND ${BUZZ_PYTHON3} ${CMAKE_CURRENT_SOURCE_DIR}/fuzz/fuzz_files.py
      --what script ${_tools} --bzzasm $<TARGET_FILE:bzzasm> -I ${CMAKE_SOURCE_DIR} -n 200
      ${_robot_options} ${_scripts})
    add_test(NAME fuzz/bytecode
      COMMAND ${_knownbug} "M3 bytecode is not checked"
      ${BUZZ_PYTHON3} ${CMAKE_CURRENT_SOURCE_DIR}/fuzz/fuzz_files.py
      --what bytecode ${_tools} --bzzsim $<TARGET_FILE:bzzsim> -I ${CMAKE_SOURCE_DIR} -n 200
      ${CMAKE_CURRENT_SOURCE_DIR}/lang/tables.bzz
      ${CMAKE_CURRENT_SOURCE_DIR}/lang/closures.bzz
      ${CMAKE_CURRENT_SOURCE_DIR}/lang/operators.bzz)
    add_executable(fuzz_messages fuzz/fuzz_messages.c)
    target_link_libraries(fuzz_messages buzz)
    _buzz_make_test(fuzz_messages.bzz)
    add_test(NAME fuzz/messages
      COMMAND ${_knownbug} "M5 messages are not checked"
      $<TARGET_FILE:fuzz_messages> ${CMAKE_CURRENT_BINARY_DIR}/fuzz_messages.bo 1 2000)
  endif(BUZZ_PYTHON3)
endif(NOT CMAKE_CROSSCOMPILING)

#
# The Emacs mode, when Emacs is installed
#
find_program(BUZZ_EMACS emacs)
if(BUZZ_EMACS AND NOT CMAKE_CROSSCOMPILING)
  add_test(NAME emacs/buzz-mode
    COMMAND ${BUZZ_EMACS} -Q --batch
    -l ${CMAKE_CURRENT_SOURCE_DIR}/emacs/buzz-mode-tests.el
    -f ert-run-tests-batch-and-exit)
  set_tests_properties(emacs/buzz-mode PROPERTIES ENVIRONMENT
    "BUZZ_MODE_FILE=${CMAKE_SOURCE_DIR}/utility/buzz-mode.el;BUZZ_TEST_BZZC=$<TARGET_FILE:bzzc>;BUZZ_TEST_ROBOTS=${CMAKE_SOURCE_DIR}/robots")
endif(BUZZ_EMACS AND NOT CMAKE_CROSSCOMPILING)
