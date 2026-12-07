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

// The exception cases: an error thrown from the bottom frame and caught 1 to
// 50 frames up, and the same frames when nothing throws

#include <cstdint>

#include "harness.hpp"

namespace benchmark {
namespace {
struct thrown_error
{
  std::uint32_t code;
};

// The try/catch frames catch this type, which nothing throws
struct unrelated_error
{
  std::uint32_t code;
};

template<int Depth, bool Cleanup>
[[gnu::noinline]] int throw_frame(std::int32_t p_value)
{
  [[maybe_unused]] frame_cleanup<Cleanup> cleanup{};
  frame_locals locals{};
  locals[slot(p_value)] = p_value;
  if constexpr (Depth == 1) {
    if (p_value >= 0) {
      throw thrown_error{ .code = 1 };
    }
    return locals[0];
  } else {
    int const result = throw_frame<Depth - 1, Cleanup>(p_value + 1);
    return result + locals[1];
  }
}

template<int Depth>
[[gnu::noinline]] int try_catch_frame(std::int32_t p_value)
{
  frame_locals locals{};
  locals[slot(p_value)] = p_value;
  if constexpr (Depth == 1) {
    if (p_value >= 0) {
      throw thrown_error{ .code = 1 };
    }
    return locals[0];
  } else {
    int result = 0;
    try {
      result = try_catch_frame<Depth - 1>(p_value + 1);
    } catch (unrelated_error const&) {
      side_effect = side_effect + 1;
    }
    return result + locals[1];
  }
}

template<int... Depths>
void run(std::integer_sequence<int, Depths...>)
{
  (measure("throw",
           Depths,
           [] {
             try {
               side_effect = throw_frame<Depths, false>(error_input);
             } catch (thrown_error const&) {
               return true;
             }
             return false;
           }),
   ...);
  (measure("throw + destructor",
           Depths,
           [] {
             try {
               side_effect = throw_frame<Depths, true>(error_input);
             } catch (thrown_error const&) {
               return true;
             }
             return false;
           }),
   ...);
  (measure("throw + try/catch",
           Depths,
           [] {
             try {
               side_effect = try_catch_frame<Depths>(error_input);
             } catch (thrown_error const&) {
               return true;
             }
             return false;
           }),
   ...);
}
}  // namespace

void run_cases()
{
  run(depths{});
}
}  // namespace benchmark
