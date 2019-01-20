#
# Find pkg-config
#
find_package(PkgConfig REQUIRED)

#
# Look for the optional ARGoS package
#
pkg_check_modules(ARGOS argos3_simulator)
if(ARGOS_FOUND)
  include_directories(${ARGOS_INCLUDE_DIRS})
  link_directories(${ARGOS_LIBRARY_DIRS})
  set(CMAKE_MODULE_PATH ${CMAKE_MODULE_PATH} ${ARGOS_PREFIX}/share/argos3/cmake)
  include(ARGoSCheckQTOpenGL)
  # Look for Lua52
  find_package(Lua52 REQUIRED)
  include_directories(${LUA_INCLUDE_DIR})
endif(ARGOS_FOUND)

#
# Look for the optional 'readline' library
#
message("-- Checking for the 'readline' library")
find_library(RL_LIBRARY
  readline
  PATHS /usr/local/opt/readline/lib)
if(RL_LIBRARY)
  message("--   Found 'readline' at " ${RL_LIBRARY})
else(RL_LIBRARY)
  message("--   'readline' library not found")
endif(RL_LIBRARY)
find_path(RL_INCLUDE
  readline/readline.h
  PATHS /usr/local/opt/readline/include)
if(RL_INCLUDE)
  message("--   Found " ${RL_INCLUDE})
else(RL_INCLUDE)
  message("--   'readline/readline.h' not found")
endif(RL_INCLUDE)
if(RL_LIBRARY AND RL_INCLUDE)
  set(RL_FOUND true)
  include_directories(${RL_INCLUDE})
endif(RL_LIBRARY AND RL_INCLUDE)

#
# Look for the optional 'history' library
#
message("-- Checking for the 'history' library")
find_library(HISTORY_LIBRARY
  history
  PATHS /usr/local/opt/readline/lib)
if(HISTORY_LIBRARY)
  message("--   Found " ${HISTORY_LIBRARY})
else(HISTORY_LIBRARY)
  message("--   'history' library not found")
endif(HISTORY_LIBRARY)
if(HISTORY_LIBRARY)
  set(HISTORY_FOUND true)
endif(HISTORY_LIBRARY)
