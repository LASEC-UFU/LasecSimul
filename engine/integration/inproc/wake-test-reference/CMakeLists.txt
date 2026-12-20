# Reproduce wake-admission regression with the retained pre-fix Core source.
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)
project(LegacyWakeAdmission CXX)
if(NOT WIN32 OR NOT MSVC)
  message(FATAL_ERROR "The controlled callback regression requires Windows/MSVC")
endif()
if(NOT EXISTS "${LQEMU_REFERENCE_SOURCE}" OR NOT IS_DIRECTORY "${LQEMU_FAKE_DLL_DIR}")
  message(FATAL_ERROR "Set LQEMU_REFERENCE_SOURCE and LQEMU_FAKE_DLL_DIR")
endif()
get_filename_component(LASECSIMUL_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../../.." ABSOLUTE)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_executable(legacy_wake_test
  "${LASECSIMUL_ROOT}/core/test/core/mcu/QemuProcessManagerInstrumented.cpp"
  "${LASECSIMUL_ROOT}/core/test/core/mcu/QemuProcessManagerTest.cpp")
target_include_directories(legacy_wake_test PRIVATE "${LASECSIMUL_ROOT}/core/include"
  "${LASECSIMUL_ROOT}/core/src" "${LASECSIMUL_ROOT}/core/src/mcu/qemu")
target_compile_options(legacy_wake_test PRIVATE /EHsc)
target_compile_definitions(legacy_wake_test PRIVATE _CRT_SECURE_NO_WARNINGS
  LQEMU_PROCESS_MANAGER_SOURCE="${LQEMU_REFERENCE_SOURCE}"
  INPROC_LIFECYCLE_FAKE_DIR="${LQEMU_FAKE_DLL_DIR}")
if(IS_DIRECTORY "${LQEMU_QUIESCENT_FAKE_DIR}")
  target_compile_definitions(legacy_wake_test PRIVATE
    INPROC_QUIESCENT_FAKE_DIR="${LQEMU_QUIESCENT_FAKE_DIR}")
endif()
