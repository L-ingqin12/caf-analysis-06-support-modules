cmake_minimum_required(VERSION 3.19)
project(caf-support-modules-demo LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# -------------------------------------------------------------------
# Fetch CAF (C++ Actor Framework) automatically.
# -------------------------------------------------------------------
include(FetchContent)
FetchContent_Declare(
  CAF
  GIT_REPOSITORY https://github.com/actor-framework/actor-framework.git
  GIT_TAG        main
  GIT_SHALLOW    TRUE
)

set(CAF_ENABLE_EXAMPLES OFF CACHE BOOL "" FORCE)
set(CAF_ENABLE_TESTING OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(CAF)

# -------------------------------------------------------------------
# Targets
# -------------------------------------------------------------------

# 1/3  libcaf_test demo (BDD-style TEST/GIVEN/WHEN/THEN)
add_executable(test_demo test_demo.cpp)
target_link_libraries(test_demo PRIVATE CAF::internal CAF::core CAF::test)

# 2/3  Telemetry / Metrics demo (counter / gauge / histogram)
add_executable(telemetry_demo telemetry_demo.cpp)
target_link_libraries(telemetry_demo PRIVATE CAF::core)

# 3/3  Logging demo (structured log events)
add_executable(logging_demo logging_demo.cpp)
target_link_libraries(logging_demo PRIVATE CAF::core)
