# Copyright 2026 Khalil Estell and the libhal contributors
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

# The error path benchmark: an image of exception cases for each runtime, and
# an image of return value cases, each at 8 MHz and 72 MHz. See README.md.

set(benchmark_linker_script ${CMAKE_CURRENT_SOURCE_DIR}/stm32f103c8.ld)

# The tests' startup code without a runtime, so each benchmark picks one
add_library(benchmark_startup OBJECT
  ${PROJECT_SOURCE_DIR}/tests/cortex_m/startup.cpp)
target_compile_features(benchmark_startup PUBLIC cxx_std_23)
target_compile_options(benchmark_startup PUBLIC
  -g -Werror -Wall -Wextra -Wshadow -fexceptions -fno-rtti
)
# libsemihost gives the C library its stdout, stderr and _exit, whatever
# the toolchain's use_semihosting option is.
target_link_options(benchmark_startup INTERFACE
  -nostartfiles
  -lsemihost
  -L${PROJECT_SOURCE_DIR}/tests/cortex_m
  -T${benchmark_linker_script}
)
set_target_properties(benchmark_startup PROPERTIES
  INTERFACE_LINK_DEPENDS
    "${benchmark_linker_script};${PROJECT_SOURCE_DIR}/tests/cortex_m/sections.ld"
)

function(add_benchmark p_name p_clock_mhz p_cases)
  add_executable(${p_name} harness.cpp ${p_cases})
  target_link_libraries(${p_name} PRIVATE benchmark_startup)
  target_compile_definitions(${p_name} PRIVATE
    LIBEXCEPT_BENCHMARK_CLOCK_MHZ=${p_clock_mhz})
endfunction()

# Code that uses return values instead of exceptions turns exceptions off
set_source_files_properties(return_values.cpp PROPERTIES
  COMPILE_OPTIONS -fno-exceptions)

foreach(clock 8 72)
  add_benchmark(benchmark_return_values_${clock}mhz ${clock} return_values.cpp)

  # The toolchain's runtime: libc++abi and libunwind
  add_benchmark(benchmark_toolchain_${clock}mhz ${clock} exceptions.cpp)

  add_benchmark(benchmark_libexcept_${clock}mhz ${clock} exceptions.cpp)
  target_link_libraries(benchmark_libexcept_${clock}mhz PRIVATE
    libexcept::libexcept)
  target_link_options(benchmark_libexcept_${clock}mhz PRIVATE
    ${LIBEXCEPT_LINK_FLAGS})

  if(COMMAND libexcept_nearpoint)
    add_benchmark(benchmark_nearpoint_${clock}mhz ${clock} exceptions.cpp)
    target_link_libraries(benchmark_nearpoint_${clock}mhz PRIVATE
      libexcept::libexcept)
    target_link_options(benchmark_nearpoint_${clock}mhz PRIVATE
      ${LIBEXCEPT_LINK_FLAGS})
    libexcept_nearpoint(benchmark_nearpoint_${clock}mhz)
  endif()
endforeach()

# Under QEMU, the 8 MHz images check that every run ends the way its path
# should. The 72 MHz images set the STM32F103's clock, which QEMU's machine
# doesn't have.
if(CMAKE_CROSSCOMPILING_EMULATOR)
  foreach(image return_values toolchain libexcept nearpoint)
    if(TARGET benchmark_${image}_8mhz)
      add_test(NAME benchmark_${image} COMMAND benchmark_${image}_8mhz)
      set_tests_properties(benchmark_${image} PROPERTIES TIMEOUT 60)
    endif()
  endforeach()
endif()
