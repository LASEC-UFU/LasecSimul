cmake_minimum_required(VERSION 3.20)
project(checked_memory_read_bench LANGUAGES C CXX)

if(NOT DEFINED LASEC_ROOT)
  message(FATAL_ERROR "Pass -DLASEC_ROOT=<LasecSimul checkout>")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_executable(checked_memory_read_bench
  bench.cpp
  "${LASEC_ROOT}/core/src/mcu/lqemu/CheckedMemoryBus.cpp"
  "${LASEC_ROOT}/engine/core/src/memory.c")
target_include_directories(checked_memory_read_bench PRIVATE
  "${LASEC_ROOT}/core/include"
  "${LASEC_ROOT}/core/src"
  "${LASEC_ROOT}/engine/core/include"
  "${LASEC_ROOT}/engine/cpu/include")
