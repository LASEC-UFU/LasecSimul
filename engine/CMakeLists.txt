# LQEMU: o motor de emulação de microcontroladores do LasecSimul (engine/README.md). C11, sem dependências.
cmake_minimum_required(VERSION 3.20)
project(lqemu C)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
if(MSVC)
  add_compile_options(/W4 /permissive-)
else()
  add_compile_options(-Wall -Wextra)
endif()
enable_testing()

# A interface de CPU e o registro dos mecanismos desta compilação
add_library(lqemu_cpu STATIC cpu/src/engines.c cpu/test/lqemu_test_cpu.c)
target_include_directories(lqemu_cpu PUBLIC cpu/include)
target_compile_definitions(lqemu_cpu PUBLIC LQEMU_WITH_TEST_CPU)

add_executable(cpu_api_test tests/cpu_api_test.c)
target_link_libraries(cpu_api_test PRIVATE lqemu_cpu)
add_test(NAME cpu_api_test COMMAND cpu_api_test)

# P5a: custo de uma troca de vez entre o Core e um MCU em cada forma de integração (docs/85, etapa 4)
if(WIN32)
  add_executable(sync_bench integration/bench/sync_bench.c)
  target_link_libraries(sync_bench PRIVATE winmm synchronization)
endif()
