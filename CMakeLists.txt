# Copyright 2024 - 2026 Khalil Estell and the libhal contributors
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#      http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

cmake_minimum_required(VERSION 3.21)

project(libexcept LANGUAGES CXX)

# libexcept_nearpoint(), for programs that use this project through
# FetchContent or add_subdirectory. The Conan package gives the same function
# to find_package() users.
include(${CMAKE_CURRENT_SOURCE_DIR}/nearpoint/LibexceptNearpoint.cmake)

# This file needs only CMake, so the library also works through
# FetchContent or add_subdirectory without Conan.

set(SOURCE_LIST
    runtime/armv7/exception.cpp
    runtime/armv7/libunwind_wrappers.cpp
)

# An OBJECT library, so every object file goes on the consumer's link line.
# Nothing references the __wrap_* symbols in exception.cpp until the linker
# applies --wrap, so a linker reading a static archive would skip them. The
# Conan package passes the same object files as link flags (see
# conanfile.py).
add_library(libexcept OBJECT ${SOURCE_LIST})
add_library(libexcept::libexcept ALIAS libexcept)

target_include_directories(libexcept PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(libexcept PUBLIC cxx_std_23)

target_compile_options(libexcept PRIVATE
  -g -Werror -Wall -Wextra -Wshadow -fexceptions -fno-rtti
  -save-temps=obj
  # exception.cpp's ARM unwinder uses a computed-goto jump table (GNU label-
  # as-value extension), which Clang warns on by default even without
  # -pedantic.
  $<$<CXX_COMPILER_ID:Clang,AppleClang>:-Wno-gnu-label-as-value>
)

include(GNUInstallDirs)
install(TARGETS libexcept OBJECTS DESTINATION ${CMAKE_INSTALL_LIBDIR})

# Only build tests when this is the top-level project, not when pulled in
# via FetchContent/add_subdirectory by someone else.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR AND NOT CMAKE_CROSSCOMPILING)
  find_package(ut REQUIRED)

  add_executable(test_main tests/main.test.cpp)
  target_link_libraries(test_main PRIVATE libexcept::libexcept Boost::ut)
  target_compile_features(test_main PRIVATE cxx_std_23)

  add_executable(test_new tests/new.test.cpp)
  target_link_libraries(test_new PRIVATE libexcept::libexcept Boost::ut)
  target_compile_features(test_new PRIVATE cxx_std_23)

  enable_testing()
  add_test(NAME test_main COMMAND test_main)
  add_test(NAME test_new COMMAND test_new)
endif()

# unwind_frame() and the rest of the runtime only run on a Cortex-M, so their
# tests are built when cross compiling for one. ctest runs each test program
# through CMAKE_CROSSCOMPILING_EMULATOR. When none is given, and
# qemu-system-arm is installed, QEMU runs them on LIBEXCEPT_QEMU_MACHINE, a
# QEMU machine with the target's core. LIBEXCEPT_LINK_FLAGS holds the link
# flags that consumers of the package get. conanfile.py sets both.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR AND CMAKE_CROSSCOMPILING
   AND (DEFINED LIBEXCEPT_QEMU_MACHINE OR CMAKE_CROSSCOMPILING_EMULATOR))
  set(LIBEXCEPT_TEST_LINKER_SCRIPT
      ${CMAKE_CURRENT_SOURCE_DIR}/tests/cortex_m/link.ld)

  if(NOT CMAKE_CROSSCOMPILING_EMULATOR AND DEFINED LIBEXCEPT_QEMU_MACHINE)
    find_program(QEMU_SYSTEM_ARM qemu-system-arm)
    if(QEMU_SYSTEM_ARM)
      # Output and the exit code go through semihosting. CMake appends the
      # test program's path, so the list ends with -kernel.
      set(CMAKE_CROSSCOMPILING_EMULATOR
        ${QEMU_SYSTEM_ARM} -M ${LIBEXCEPT_QEMU_MACHINE}
        -display none -monitor none -serial none
        -semihosting-config enable=on,target=native
        -kernel
      )
    endif()
  endif()
  if(CMAKE_CROSSCOMPILING_EMULATOR)
    enable_testing()
  else()
    message(STATUS
      "qemu-system-arm not found: the Cortex-M tests are built but not run")
  endif()

  # What every Cortex-M test program links against: the startup code, the
  # linker script, the runtime, and the consumers' link flags. An OBJECT
  # library, so startup.cpp is always linked: nothing calls its reset handler
  # or vector table, so a static library would leave them out.
  add_library(cortex_m_test_support OBJECT tests/cortex_m/startup.cpp)
  target_include_directories(cortex_m_test_support PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/runtime/armv7
  )
  target_compile_options(cortex_m_test_support PUBLIC
    -g -Werror -Wall -Wextra -Wshadow -fexceptions -fno-rtti
  )
  # An OBJECT library's objects only go into targets that link it directly,
  # so the runtime's objects are passed on explicitly.
  target_link_libraries(cortex_m_test_support
    PUBLIC libexcept::libexcept
    INTERFACE $<TARGET_OBJECTS:libexcept>
  )
  # -L lets the linker script find sections.ld, which it includes.
  # libsemihost is picolibc's semihosting library: it gives the C library
  # its stdout, stderr and _exit, whatever the toolchain's use_semihosting
  # option is.
  target_link_options(cortex_m_test_support INTERFACE
    -nostartfiles
    -lsemihost
    -L${CMAKE_CURRENT_SOURCE_DIR}/tests/cortex_m
    -T${LIBEXCEPT_TEST_LINKER_SCRIPT}
    ${LIBEXCEPT_LINK_FLAGS}
  )
  set_target_properties(cortex_m_test_support PROPERTIES
    INTERFACE_LINK_DEPENDS
      "${LIBEXCEPT_TEST_LINKER_SCRIPT};${CMAKE_CURRENT_SOURCE_DIR}/tests/cortex_m/sections.ld"
  )

  add_executable(test_unwind_frame tests/unwind_frame.test.cpp)
  target_link_libraries(test_unwind_frame PRIVATE cortex_m_test_support)
  add_test(NAME test_unwind_frame COMMAND test_unwind_frame)

  add_executable(test_type_table tests/type_table.test.cpp)
  target_link_libraries(test_type_table PRIVATE cortex_m_test_support)
  add_test(NAME test_type_table COMMAND test_type_table)

  add_executable(test_throw tests/throw.test.cpp tests/throw_frames.cpp)
  target_link_libraries(test_throw PRIVATE cortex_m_test_support)
  add_test(NAME test_throw COMMAND test_throw)

  add_executable(test_nested tests/nested.test.cpp)
  target_link_libraries(test_nested PRIVATE cortex_m_test_support)
  add_test(NAME test_nested COMMAND test_nested)

  add_executable(test_catch_type tests/catch_type.test.cpp)
  target_link_libraries(test_catch_type PRIVATE cortex_m_test_support)
  add_test(NAME test_catch_type COMMAND test_catch_type)

  add_executable(test_large_lsda tests/large_lsda.test.cpp)
  target_link_libraries(test_large_lsda PRIVATE cortex_m_test_support)
  add_test(NAME test_large_lsda COMMAND test_large_lsda)

  add_executable(test_cleanup tests/cleanup.test.cpp)
  target_link_libraries(test_cleanup PRIVATE cortex_m_test_support)
  add_test(NAME test_cleanup COMMAND test_cleanup)

  add_executable(test_interrupt tests/interrupt.test.cpp)
  target_link_libraries(test_interrupt PRIVATE cortex_m_test_support)
  add_test(NAME test_interrupt COMMAND test_interrupt)

  # The runtime finds index entries with the nearpoint table in these
  # programs. 64-byte blocks spread even these small programs over many
  # blocks. test_nearpoint checks that the table is in use, and the others
  # run the tests above with it.
  if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    add_executable(test_nearpoint
      tests/nearpoint.test.cpp
      tests/throw_frames.cpp
    )
    target_link_libraries(test_nearpoint PRIVATE cortex_m_test_support)
    libexcept_nearpoint(test_nearpoint BLOCK_SIZE 64)
    add_test(NAME test_nearpoint COMMAND test_nearpoint)

    foreach(test test_throw test_nested test_catch_type test_large_lsda
                 test_cleanup test_interrupt)
      get_target_property(sources ${test} SOURCES)
      add_executable(${test}_nearpoint ${sources})
      target_link_libraries(${test}_nearpoint PRIVATE cortex_m_test_support)
      libexcept_nearpoint(${test}_nearpoint BLOCK_SIZE 64)
      add_test(NAME ${test}_nearpoint COMMAND ${test}_nearpoint)
    endforeach()
  endif()

  # A GCC build can link objects that Clang compiled, and Clang emits unwind
  # instructions that GCC doesn't. test_throw_clang_frames builds
  # tests/throw_frames.cpp with Clang and links it into the GCC build of the
  # throw test. LIBEXCEPT_TEST_CLANG is the clang++ to use, found on PATH by
  # default. The target flags come from CMAKE_CXX_FLAGS, and -fshort-enums
  # matches GCC's enum size for arm-none-eabi.
  if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    find_program(LIBEXCEPT_TEST_CLANG NAMES clang++ clang)
    string(REGEX MATCHALL "-m(cpu|fpu|float-abi)=[^ ]+"
      LIBEXCEPT_TEST_TARGET_FLAGS "${CMAKE_CXX_FLAGS}")
    if(NOT LIBEXCEPT_TEST_CLANG)
      message(STATUS "Clang not found: test_throw_clang_frames is not built")
    elseif(NOT LIBEXCEPT_TEST_TARGET_FLAGS MATCHES "-mcpu=")
      message(STATUS
        "No -mcpu in CMAKE_CXX_FLAGS: test_throw_clang_frames is not built")
    else()
      set(LIBEXCEPT_CLANG_FRAMES
          ${CMAKE_CURRENT_BINARY_DIR}/throw_frames.clang.o)
      add_custom_command(
        OUTPUT ${LIBEXCEPT_CLANG_FRAMES}
        COMMAND ${LIBEXCEPT_TEST_CLANG} --target=arm-none-eabi -mthumb
          ${LIBEXCEPT_TEST_TARGET_FLAGS} -fshort-enums
          -std=c++23 -Os -g -fexceptions -fno-rtti -nostdinc
          -Werror -Wall -Wextra -Wshadow
          -c ${CMAKE_CURRENT_SOURCE_DIR}/tests/throw_frames.cpp
          -o ${LIBEXCEPT_CLANG_FRAMES}
        DEPENDS
          ${CMAKE_CURRENT_SOURCE_DIR}/tests/throw_frames.cpp
          ${CMAKE_CURRENT_SOURCE_DIR}/tests/throw_frames.hpp
        COMMENT "Building tests/throw_frames.cpp with Clang"
        VERBATIM
      )
      add_executable(test_throw_clang_frames
        tests/throw.test.cpp
        ${LIBEXCEPT_CLANG_FRAMES}
      )
      target_link_libraries(test_throw_clang_frames PRIVATE
        cortex_m_test_support
      )
      add_test(NAME test_throw_clang_frames COMMAND test_throw_clang_frames)
    endif()
  endif()

  # An unwinder bug can loop forever, so a hang fails the test.
  get_property(LIBEXCEPT_CORTEX_M_TESTS DIRECTORY PROPERTY TESTS)
  set_tests_properties(${LIBEXCEPT_CORTEX_M_TESTS} PROPERTIES TIMEOUT 30)

  # The benchmarks aren't part of the Conan package, so they're only built from a
  # checkout. Their images are sized for an STM32F103C8's 64 KB of flash, which
  # some Debug and Release builds don't fit in.
  if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/benchmarks/CMakeLists.txt)
    add_subdirectory(benchmarks)
  endif()
endif()
