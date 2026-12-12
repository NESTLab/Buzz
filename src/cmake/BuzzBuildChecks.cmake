# Use C++17
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Find the ARGoS package, make sure to save the ARGoS prefix
# ARGoS cannot load plugins built with sanitizers
if(NOT BUZZ_SANITIZE)
  find_package(ARGoS COMPONENTS footbot eyebot spiri)
endif(NOT BUZZ_SANITIZE)

# Find GSL
find_package(GSL REQUIRED)
