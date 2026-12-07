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

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>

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

/// Makes the calling frame save 2 × Pairs callee-saved registers
template<int Pairs>
[[gnu::always_inline]] inline void save_registers()
{
  if constexpr (Pairs == 1) {
    asm volatile("" ::: "r4", "r5");
  } else if constexpr (Pairs == 2) {
    asm volatile("" ::: "r4", "r5", "r6", "r8");
  } else if constexpr (Pairs == 3) {
    asm volatile("" ::: "r4", "r5", "r6", "r8", "r9", "r10");
  }
}

// Each depth saves a different set of registers or keeps a different amount
// of stack: one of 4 register sets and one of 13 stack sizes, a different
// pair for each depth. No two of the 50 frames unwind the same way, so
// neither the linker nor nearpoint can merge their index entries. Both grow
// in 8-byte steps, because frames are padded to 8 bytes.
template<int Depth>
[[gnu::noinline]] int varied_frame(std::int32_t p_value)
{
  constexpr std::size_t stack_pairs = ((Depth / 4) % 13) + 1;
  save_registers<Depth % 4>();
  // Left uninitialized, because zeroing it calls bzero(). The frame reads
  // back only the element it wrote.
  std::array<std::int64_t volatile, stack_pairs> locals;
  std::size_t const written = slot(p_value) % stack_pairs;
  locals[written] = p_value;
  if constexpr (Depth == 1) {
    if (p_value >= 0) {
      throw thrown_error{ .code = 1 };
    }
    return static_cast<int>(locals[written]);
  } else {
    int const result = varied_frame<Depth - 1>(p_value + 1);
    return result + static_cast<int>(locals[written]);
  }
}

// The filler functions grow the exception index toward the size of a real
// application's. They never throw, but the compiler can't tell, so each one
// keeps its index entry. Each keeps a different amount of stack, more than
// any varied frame, so no two entries match and none matches a varied frame.
constexpr int filler_count = 256;

[[gnu::noinline]] void may_throw(std::int64_t* p_stack)
{
  p_stack[0] = error_input;
  if (error_input == std::numeric_limits<std::int32_t>::min()) {
    throw thrown_error{ .code = 2 };
  }
}

template<int Index>
[[gnu::noinline]] void filler()
{
  std::array<std::int64_t, Index + 16> stack;
  may_throw(stack.data());
}

template<int... Indexes>
void run_fillers(std::integer_sequence<int, Indexes...>)
{
  (filler<Indexes>(), ...);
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
  (measure("throw + varied frames",
           Depths,
           [] {
             try {
               side_effect = varied_frame<Depths>(error_input);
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
  run_fillers(std::make_integer_sequence<int, filler_count>{});
  run(depths{});
}
}  // namespace benchmark
