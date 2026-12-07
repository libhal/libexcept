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

// The return value cases: an error returned from the bottom frame as a
// std::expected or std::optional, which every frame checks and passes up, and
// the same frames when nothing fails. Built with -fno-exceptions, like code
// that uses return values instead of exceptions.

#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <utility>

#include "harness.hpp"

namespace benchmark {
namespace {
// The trivial error type
struct error_code
{
  std::uint32_t code;
};

// The strings stay empty, so they never allocate. Passing them up the stack
// only costs making, moving and destroying them.
struct two_strings
{
  std::string first;
  std::string second;
};

template<int Depth, class Error, bool Cleanup>
[[gnu::noinline]] std::expected<int, Error> expected_frame(std::int32_t p_value)
{
  [[maybe_unused]] frame_cleanup<Cleanup> cleanup{};
  frame_locals locals{};
  locals[slot(p_value)] = p_value;
  if constexpr (Depth == 1) {
    if (p_value >= 0) {
      return std::unexpected(Error{});
    }
    return locals[0];
  } else {
    auto result = expected_frame<Depth - 1, Error, Cleanup>(p_value + 1);
    if (not result) {
      return std::unexpected(std::move(result.error()));
    }
    return *result + locals[1];
  }
}

template<int Depth, bool Cleanup>
[[gnu::noinline]] std::optional<int> optional_frame(std::int32_t p_value)
{
  [[maybe_unused]] frame_cleanup<Cleanup> cleanup{};
  frame_locals locals{};
  locals[slot(p_value)] = p_value;
  if constexpr (Depth == 1) {
    if (p_value >= 0) {
      return std::nullopt;
    }
    return locals[0];
  } else {
    auto const result = optional_frame<Depth - 1, Cleanup>(p_value + 1);
    if (not result) {
      return std::nullopt;
    }
    return *result + locals[1];
  }
}

template<class Error, bool Cleanup, int... Depths>
void run_expected(char const* p_name, std::integer_sequence<int, Depths...>)
{
  (measure(p_name,
           Depths,
           [] {
             auto const result =
               expected_frame<Depths, Error, Cleanup>(error_input);
             if (result) {
               side_effect = *result;
             }
             return not result;
           }),
   ...);
}

template<bool Cleanup, int... Depths>
void run_optional(char const* p_name, std::integer_sequence<int, Depths...>)
{
  (measure(p_name,
           Depths,
           [] {
             auto const result = optional_frame<Depths, Cleanup>(error_input);
             if (result) {
               side_effect = *result;
             }
             return not result;
           }),
   ...);
}
}  // namespace

void run_cases()
{
  run_expected<error_code, false>("expected<int, error_code>", depths{});
  run_expected<error_code, true>("expected<int, error_code> + destructor",
                                 depths{});
  run_expected<std::string, false>("expected<int, string>", depths{});
  run_expected<std::string, true>("expected<int, string> + destructor",
                                  depths{});
  run_expected<two_strings, false>("expected<int, two_strings>", depths{});
  run_expected<two_strings, true>("expected<int, two_strings> + destructor",
                                  depths{});
  run_optional<false>("optional<int>", depths{});
  run_optional<true>("optional<int> + destructor", depths{});
}
}  // namespace benchmark
