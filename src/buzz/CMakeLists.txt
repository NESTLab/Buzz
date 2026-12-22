#
# Create config file with settings that must be accessed from C
#
configure_file(
  ${CMAKE_SOURCE_DIR}/buzz/config.h.in
  ${CMAKE_BINARY_DIR}/buzz/config.h
  @ONLY)
install(FILES ${CMAKE_BINARY_DIR}/buzz/config.h DESTINATION include/buzz)

#
# Compile libbuzz
#
add_library(buzz SHARED
  buzzdarray.h buzzdarray.c
  buzzdict.h buzzdict.c
  buzzset.h buzzset.c
  buzztype.h buzztype.c
  buzztbl.c
  buzzheap.h buzzheap.c
  buzzmsg.h buzzmsg.c
  buzzinmsg.h buzzinmsg.c
  buzzoutmsg.h buzzoutmsg.c
  buzzvstig.h buzzvstig.c
  buzzswarm.h buzzswarm.c
  buzzneighbors.h buzzneighbors.c
  buzzstrman.h buzzstrman.c
  buzzmath.h buzzmath.c
  buzzgsl.h buzzgsl.c
  buzzlinalg.h buzzlinalg.c
  buzzio.h buzzio.c
  buzzstring.h buzzstring.c
  buzzutils.h buzzutils.c
  buzzvm.h buzzvm_int.h buzzvm.c
  buzzbcode.h buzzbcode.c)
target_link_libraries(buzz m GSL::gsl GSL::gslcblas)
install(TARGETS buzz LIBRARY DESTINATION lib)
install(DIRECTORY . DESTINATION include/buzz FILES_MATCHING PATTERN "*.h"
  PATTERN "buzzc_int.h" EXCLUDE
  PATTERN "buzzvm_int.h" EXCLUDE)

#
# Buzz debugging library
#
add_library(buzzdbg SHARED
  buzzasm.h buzzasm.c 
  buzzdebug.h buzzdebug.c)
target_link_libraries(buzzdbg buzz)
install(TARGETS buzzdbg LIBRARY DESTINATION lib)

#
# Buzz compiler library
#
add_library(buzzc SHARED
  buzzc.h buzzc_int.h
  buzzc.c
  buzzc_util.c
  buzzc_lex.c
  buzzc_parse.c
  buzzc_resolve.c
  buzzc_check.c
  buzzc_gen.c)
target_link_libraries(buzzc buzz buzzdbg)
install(TARGETS buzzc LIBRARY DESTINATION lib)

#
# Compile bzzc
#
add_executable(bzzc buzzc_main.c)
target_link_libraries(bzzc buzzc buzz buzzdbg)
install(TARGETS bzzc RUNTIME DESTINATION bin)

#
# Compile bzzasm
#
add_executable(bzzasm buzzasm_main.c)
target_link_libraries(bzzasm buzz buzzdbg)
install(TARGETS bzzasm RUNTIME DESTINATION bin)

#
# Compile bzzdeasm
#
add_executable(bzzdeasm buzzdeasm_main.c)
target_link_libraries(bzzdeasm buzz buzzdbg)
install(TARGETS bzzdeasm RUNTIME DESTINATION bin)

#
# Compile bzzparse
#
add_executable(bzzparse buzzparse.c)
target_link_libraries(bzzparse buzzc buzz buzzdbg)
install(TARGETS bzzparse RUNTIME DESTINATION bin)

#
# Compile bzzrun
#
add_executable(bzzrun buzzrun.c)
target_link_libraries(bzzrun buzz buzzdbg)
install(TARGETS bzzrun RUNTIME DESTINATION bin)

#
# Compile ARGoS-related stuff
#
if(ARGOS_FOUND)
  add_subdirectory(argos)
endif(ARGOS_FOUND)
