// Copyright 2026 Khalil Estell and the libhal contributors
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//      http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

// Linked with libexcept_nearpoint(), so the runtime finds index entries with
// the nearpoint table. Checks that the linker filled the table in, then
// throws through the frames in throw_frames.cpp. The other tests also run
// with nearpoint as <test>_nearpoint, see CMakeLists.txt.

#include <cstdint>
#include <span>

#include "throw_frames.hpp"

void test_print(char const* p_text);

// NOLINTBEGIN(bugprone-reserved-identifier)
// NOLINTBEGIN(readability-identifier-naming)
namespace except::__except_abi::inline v1 {
extern std::span<std::uint32_t const> near_point_descriptor;
extern std::span<std::uint32_t const> normal_table;
}  // namespace except::__except_abi::inline v1
// NOLINTEND(readability-identifier-naming)
// NOLINTEND(bugprone-reserved-identifier)

namespace {
int failures = 0;

void fail(char const* p_reason)
{
  failures++;
  test_print("FAILED: ");
  test_print(p_reason);
  test_print("\n");
}

// The block size that CMakeLists.txt passes to libexcept_nearpoint()
constexpr std::uint32_t block_power = 6;
}  // namespace

int main()
{
  using namespace except::__except_abi;
  if (near_point_descriptor.size() != 2) {
    fail("the descriptor isn't two words");
  } else if (near_point_descriptor[0] != block_power) {
    fail("the descriptor has the wrong block size");
  }
  if (normal_table.empty()) {
    fail("the table is empty, so the runtime uses its binary search");
  }

  // Throw from functions spread over many blocks
  for (int code = 1; code <= 3; code++) {
    destroyed_guards = 0;
    try {
      nested_frame(code, 8);
      fail("nothing was thrown");
    } catch (test_error const& error) {
      if (error.code != code) {
        fail("caught the wrong code");
      }
      if (destroyed_guards != 2) {
        fail("wrong number of guards destroyed");
      }
    }
  }

  if (failures == 0) {
    test_print("nearpoint: all tests passed\n");
  }
  return failures;
}
