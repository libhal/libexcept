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

// What the benchmark's cases share: the frames' building blocks and the
// timing loop. harness.cpp holds main(), and each case file defines
// run_cases().

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <type_traits>
#include <utility>

/// Prints through semihosting, from the tests' startup code
void test_print(char const* p_text);

/// One timed case, in cycles
struct benchmark_result
{
  char const* name;
  std::uint32_t depth;
  /// 0 when the frames return an error, 1 when they all succeed
  std::uint32_t success_path;
  /// How many runs ended the way the path should: with the error, or without
  std::uint32_t correct;
  std::uint32_t min;
  std::uint32_t max;
  std::uint32_t total;
};
static_assert(sizeof(benchmark_result) == 28, "run.py reads 28-byte results");

// NOLINTBEGIN(readability-identifier-naming)
extern "C"
{
  extern std::uint32_t libexcept_benchmark_result_count;
  extern std::array<benchmark_result, 96> libexcept_benchmark_results;
}
// NOLINTEND(readability-identifier-naming)

namespace benchmark {
using depths = std::integer_sequence<int, 1, 3, 5, 10, 25, 50>;
constexpr std::uint32_t runs_per_case = 64;

// The bottom frame returns an error if the value it gets is 0 or more. Each
// frame adds 1 on the way down, so 0 gives an error and a large negative
// value lets every frame succeed. The compiler can't tell which.
extern std::int32_t volatile error_input;
extern std::int32_t volatile side_effect;

/// Runs a destructor in its frame
struct counted_cleanup
{
  counted_cleanup() = default;
  counted_cleanup(counted_cleanup const&) = delete;
  counted_cleanup& operator=(counted_cleanup const&) = delete;
  counted_cleanup(counted_cleanup&&) = delete;
  counted_cleanup& operator=(counted_cleanup&&) = delete;
  ~counted_cleanup()
  {
    side_effect = side_effect + 1;
  }
};

struct no_cleanup
{};

/// A local with a destructor if Cleanup is true, otherwise an empty one
template<bool Cleanup>
using frame_cleanup = std::conditional_t<Cleanup, counted_cleanup, no_cleanup>;

// Each frame keeps these on the stack and reads one after its call returns,
// so the call can't become a tail call
using frame_locals = std::array<std::int32_t volatile, 4>;

inline std::size_t slot(std::int32_t p_value)
{
  return static_cast<std::uint32_t>(p_value) & 0b11U;
}

inline std::uint32_t cycle_count()
{
  constexpr std::uintptr_t dwt_cyccnt = 0xE000'1004;
  return *reinterpret_cast<std::uint32_t volatile*>(dwt_cyccnt);
}

template<class Call>
void time_path(char const* p_name,
               std::uint32_t p_depth,
               bool p_success_path,
               Call p_call)
{
  constexpr std::int32_t succeeding_input = -1000;
  error_input = p_success_path ? succeeding_input : 0;
  auto& entry =
    libexcept_benchmark_results.at(libexcept_benchmark_result_count);
  libexcept_benchmark_result_count = libexcept_benchmark_result_count + 1;
  entry = benchmark_result{
    .name = p_name,
    .depth = p_depth,
    .success_path = p_success_path ? 1U : 0U,
    .correct = 0,
    .min = std::numeric_limits<std::uint32_t>::max(),
    .max = 0,
    .total = 0,
  };
  for (std::uint32_t run = 0; run < runs_per_case; run++) {
    std::uint32_t const start = cycle_count();
    bool const error_arrived = p_call();
    std::uint32_t const cycles = cycle_count() - start;
    if (error_arrived == p_success_path) {
      continue;
    }
    entry.correct = entry.correct + 1;
    entry.total = entry.total + cycles;
    if (cycles < entry.min) {
      entry.min = cycles;
    }
    if (cycles > entry.max) {
      entry.max = cycles;
    }
  }
}

/**
 * @brief Times p_call when the frames return an error, then when they succeed
 *
 * @param p_call - runs the frames, and returns true if the error arrived
 */
template<class Call>
void measure(char const* p_name, std::uint32_t p_depth, Call p_call)
{
  time_path(p_name, p_depth, false, p_call);
  time_path(p_name, p_depth, true, p_call);
}

/// Each case file runs its cases with measure()
void run_cases();
}  // namespace benchmark
