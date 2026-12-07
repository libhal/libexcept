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

include_guard(GLOBAL)

set(LIBEXCEPT_NEARPOINT_SCRIPT ${CMAKE_CURRENT_LIST_DIR}/nearpoint_ld.py)

#[[
libexcept_nearpoint(<target> [BLOCK_SIZE <bytes>])

Links <target> through the nearpoint linker, nearpoint_ld.py, which runs
ld.lld and then adds the table that lets the runtime find a function's
exception index entry without a binary search. It also groups functions with
identical unwind entries, which shortens the index. See nearpoint_ld.py.

BLOCK_SIZE is the bytes of code that each 4-byte table word covers, a power
of two. Smaller blocks take more flash and make lookups a little faster. The
default is 512.

Needs Clang with ld.lld, and Python 3 on the build machine.
#]]
function(libexcept_nearpoint p_target)
  cmake_parse_arguments(PARSE_ARGV 1 arg "" "BLOCK_SIZE" "")
  if(NOT arg_BLOCK_SIZE)
    set(arg_BLOCK_SIZE 512)
  endif()

  if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    message(FATAL_ERROR "libexcept_nearpoint() needs Clang and ld.lld")
  endif()
  if(CMAKE_HOST_WIN32)
    message(FATAL_ERROR
      "libexcept_nearpoint() runs the linker through a shell script, which "
      "Windows hosts can't run")
  endif()

  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  cmake_path(GET CMAKE_CXX_COMPILER PARENT_PATH compiler_dir)
  find_program(LIBEXCEPT_LD_LLD ld.lld HINTS ${compiler_dir} REQUIRED)

  # Clang's --ld-path takes one program, so a launcher script holds the
  # Python interpreter and the path to ld.lld.
  set(launcher ${CMAKE_BINARY_DIR}/libexcept_nearpoint/nearpoint-ld)
  file(CONFIGURE OUTPUT ${launcher} @ONLY CONTENT [[
#!/bin/sh
exec "@Python3_EXECUTABLE@" "@LIBEXCEPT_NEARPOINT_SCRIPT@" \
  "--nearpoint-lld=@LIBEXCEPT_LD_LLD@" "$@"
]])
  file(CHMOD ${launcher} PERMISSIONS
    OWNER_READ OWNER_WRITE OWNER_EXECUTE
    GROUP_READ GROUP_EXECUTE
    WORLD_READ WORLD_EXECUTE
  )

  target_link_options(${p_target} PRIVATE
    --ld-path=${launcher}
    LINKER:--nearpoint-block-size=${arg_BLOCK_SIZE}
  )
  set_property(TARGET ${p_target} APPEND PROPERTY
    LINK_DEPENDS ${LIBEXCEPT_NEARPOINT_SCRIPT}
  )
endfunction()
