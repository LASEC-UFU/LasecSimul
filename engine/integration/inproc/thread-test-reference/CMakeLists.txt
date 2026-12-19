# Build the current regression against a preserved pre-join Core component.
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)
project(LegacyInprocLifecycle CXX)
if(NOT WIN32 OR NOT MSVC)
  message(FATAL_ERROR "The native-thread TLS regression uses Windows/MSVC")
endif()
if(NOT EXISTS "${LQEMU_LEGACY_SOURCE}" OR NOT IS_DIRECTORY "${LQEMU_FAKE_DLL_DIR}")
  message(FATAL_ERROR "Set LQEMU_LEGACY_SOURCE and LQEMU_FAKE_DLL_DIR to the preserved source and built fake DLL directory")
endif()
get_filename_component(LASECSIMUL_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../../.." ABSOLUTE)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_executable(legacy_lifecycle_test "${LQEMU_LEGACY_SOURCE}"
  "${LASECSIMUL_ROOT}/core/test/core/mcu/QemuProcessManagerTest.cpp")
target_include_directories(legacy_lifecycle_test PRIVATE "${LASECSIMUL_ROOT}/core/include"
  "${LASECSIMUL_ROOT}/core/src" "${LASECSIMUL_ROOT}/core/src/mcu/qemu")
target_compile_options(legacy_lifecycle_test PRIVATE /EHsc)
target_compile_definitions(legacy_lifecycle_test PRIVATE _CRT_SECURE_NO_WARNINGS
  INPROC_LIFECYCLE_FAKE_DIR="${LQEMU_FAKE_DLL_DIR}")
