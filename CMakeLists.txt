cmake_minimum_required(VERSION 3.16)
project(limegpsng VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

find_package(Threads REQUIRED)

find_package(limesuiteng CONFIG QUIET)
if(limesuiteng_FOUND)
  message(STATUS "LimeSuiteNG: CMake config in ${limesuiteng_DIR}")
  set(LIMESUITENG_TARGET limesuiteng::limesuiteng)
else()
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(LIMESUITENG REQUIRED IMPORTED_TARGET limesuiteng)
  message(STATUS "LimeSuiteNG: pkg-config ${LIMESUITENG_VERSION}")
  set(LIMESUITENG_TARGET PkgConfig::LIMESUITENG)
endif()

option(LIMEGPSNG_TSAN "Build with ThreadSanitizer" OFF)
set(WARN_FLAGS -Wall -Wextra)

# Signal generator (C) and host glue shared by both programs.
add_library(gpssim STATIC
  src/gpssim.c
  src/SampleFifo.cpp
  src/GpssimHost.cpp
  src/Options.cpp
)
target_include_directories(gpssim PUBLIC src)
target_compile_options(gpssim PRIVATE ${WARN_FLAGS})
# Options.hpp includes LimeTx.hpp (LimeTxConfig), so the headers are needed.
target_link_libraries(gpssim PUBLIC ${LIMESUITENG_TARGET} Threads::Threads m)

add_executable(limegpsng
  src/main.cpp
  src/LimeTx.cpp
)
target_compile_options(limegpsng PRIVATE ${WARN_FLAGS})
target_link_libraries(limegpsng PRIVATE gpssim)

set(SANITIZE_TARGETS gpssim limegpsng)

if(LIMEGPSNG_TSAN)
  foreach(t ${SANITIZE_TARGETS})
    target_compile_options(${t} PRIVATE -fsanitize=thread -g -O1)
    target_link_options(${t} PRIVATE -fsanitize=thread)
  endforeach()
endif()

install(TARGETS limegpsng RUNTIME DESTINATION bin)
