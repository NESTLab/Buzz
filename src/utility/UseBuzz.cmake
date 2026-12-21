# .rst:
# UseBuzz
# -------
#
# Use Module for Buzz
#
# This file provides functions for Buzz. It is assumed that
# FindBuzz.cmake has already been loaded. See FindBuzz.cmake for
# information on how to load Buzz into your CMake project.
#
# ::
#
#  buzz_make(script.bzz
#            [INCLUDES dep1.bzz [dep2.bzz ...]]
#            [ROBOTS robot1 [robot2 ...]])
#
# This command compiles script.bzz. If the script depends on other
# files that should trigger re-compilation if modified, the option
# INCLUDES should be used.
#
# ROBOTS gives the robot descriptions (.bzi files) to check the script
# against, as bzzc --robot does: a path, or a name such as footbot that
# bzzc looks for in the include path and in share/buzz/robots.
#
# The compilation process looks for include files using the path lists
# specified in these variables:
#
# 1. the environment variable BUZZ_INCLUDE_PATH
# 2. the CMake variable BUZZ_BZZ_INCLUDE_DIR
#
# The Buzz compiler is assumed already detected through
# FindBuzz.cmake. However, you can also manually set the following
# CMake variable:
#
# ::
#
#   BUZZ_COMPILER: the full path to bzzc
#
# Examples Usages:
#
# ::
#
#   find_package(Buzz)
#   if(BUZZ_FOUND)
#     include(UseBuzz)
#     buzz_make(script1.bzz)
#     buzz_make(script2.bzz INCLUDES inc1.bzz inc2.bzz)
#     buzz_make(script3.bzz ROBOTS footbot)
#   endif(BUZZ_FOUND)
#
#   find_package(Buzz REQUIRED)
#   include(UseBuzz)
#   buzz_make(script1.bzz)
#   buzz_make(script2.bzz INCLUDES inc1.bzz inc2.bzz)

#=============================================================================
# Copyright 2016 Carlo Pinciroli <carlo@pinciroli.net>
#=============================================================================

#
# buzz_make() function definition
#
function(buzz_make _SCRIPT)
  # Make sure tool paths have been set
  if("${BUZZ_COMPILER}" STREQUAL "")
    message(FATAL_ERROR "buzz_make('${_SCRIPT}'): use Find_Package(Buzz) to look for Buzz tools before calling buzz_make().")
  endif("${BUZZ_COMPILER}" STREQUAL "")
  # Make sure _SCRIPT ends with .bzz
  get_filename_component(_buzz_make_EXT "${_SCRIPT}" EXT)
  if(NOT _buzz_make_EXT STREQUAL ".bzz")
    message(FATAL_ERROR "buzz_make('${_SCRIPT}'): script name must end with .bzz")
  endif(NOT _buzz_make_EXT STREQUAL ".bzz")
  # Make _BYTECODE, _BASM and _DEBUG names with .bo, .basm, and .bdb instead of .bzz
  get_filename_component(_buzz_make_FNAME "${_SCRIPT}" NAME_WE)
  set(_buzz_make_BYTECODE "${_buzz_make_FNAME}.bo")
  set(_buzz_make_DEBUG "${_buzz_make_FNAME}.bdb")
  set(_buzz_make_BASM "${_buzz_make_FNAME}.basm")
  get_filename_component(_buzz_make_DIR "${_SCRIPT}" DIRECTORY)
  if(NOT "${_buzz_make_DIR}" STREQUAL "")
    set(_buzz_make_BYTECODE "${_buzz_make_DIR}${_buzz_make_BYTECODE}")
    set(_buzz_make_DEBUG "${_buzz_make_DIR}${_buzz_make_DEBUG}")
    set(_buzz_make_BASM "${_buzz_make_DIR}${_buzz_make_BASM}")
  endif(NOT "${_buzz_make_DIR}" STREQUAL "")
  # Parse function arguments
  cmake_parse_arguments(_buzz_make
    ""             # Options
    ""             # One-value parameters
    "INCLUDES;ROBOTS" # Multi-value parameters
    ${ARGN})
  # Robot descriptions; a file of the project also triggers re-compilation
  set(_buzz_make_ROBOT_OPTIONS)
  set(_buzz_make_ROBOT_FILES)
  foreach(_buzz_make_ROBOT ${_buzz_make_ROBOTS})
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${_buzz_make_ROBOT}")
      set(_buzz_make_ROBOT "${CMAKE_CURRENT_SOURCE_DIR}/${_buzz_make_ROBOT}")
      list(APPEND _buzz_make_ROBOT_FILES "${_buzz_make_ROBOT}")
    endif()
    list(APPEND _buzz_make_ROBOT_OPTIONS "--robot" "${_buzz_make_ROBOT}")
  endforeach()
  # Compose include path, putting : instead of ;
  set(_buzz_make_BUZZ_INCLUDE_PATH)
  if(NOT $ENV{BUZZ_INCLUDE_PATH} STREQUAL "")
    set(_buzz_make_BUZZ_INCLUDE_PATH "$ENV{BUZZ_INCLUDE_PATH}")
  endif(NOT $ENV{BUZZ_INCLUDE_PATH} STREQUAL "")
  if(NOT "${BUZZ_BZZ_INCLUDE_DIR}" STREQUAL "")
    set(_buzz_make_BUZZ_INCLUDE_PATH "${BUZZ_BZZ_INCLUDE_DIR}" "${_buzz_make_BUZZ_INCLUDE_PATH}")
  endif(NOT "${BUZZ_BZZ_INCLUDE_DIR}" STREQUAL "")
  string(REPLACE ";" ":" _buzz_make_BUZZ_INCLUDE_PATH "${_buzz_make_BUZZ_INCLUDE_PATH}")
  if(NOT _buzz_make_BUZZ_INCLUDE_PATH STREQUAL "")
    set(_buzz_make_BUZZ_INCLUDE_PATH "-I" "${_buzz_make_BUZZ_INCLUDE_PATH}")
  endif(NOT _buzz_make_BUZZ_INCLUDE_PATH STREQUAL "")
  # Define compilation command
  if(_buzz_make_INCLUDES)
    set(_buzz_make_INCLUDES_msg ", including \"${_buzz_make_INCLUDES}\"")
  endif(_buzz_make_INCLUDES)
  add_custom_command(
    OUTPUT "${_buzz_make_BYTECODE}" "${_buzz_make_BASM}" "${_buzz_make_DEBUG}"
    COMMAND "${BUZZ_COMPILER}"
    ${_buzz_make_BUZZ_INCLUDE_PATH}
    ${_buzz_make_ROBOT_OPTIONS}
    -b "${_buzz_make_BYTECODE}"
    -d "${_buzz_make_DEBUG}"
    -a "${_buzz_make_BASM}"
    "${CMAKE_CURRENT_SOURCE_DIR}/${_SCRIPT}"
    MAIN_DEPENDENCY "${CMAKE_CURRENT_SOURCE_DIR}/${_SCRIPT}"
    DEPENDS ${_buzz_make_INCLUDES} ${_buzz_make_ROBOT_FILES}
    COMMENT "Compiling Buzz script ${_SCRIPT}${_buzz_make_INCLUDES_msg}")
  # Add target, so compilation is executed
  add_custom_target("${_SCRIPT}" ALL DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${_SCRIPT}" "${_buzz_make_BYTECODE}" "${_buzz_make_DEBUG}" ${_buzz_make_INCLUDES})
endfunction(buzz_make)
