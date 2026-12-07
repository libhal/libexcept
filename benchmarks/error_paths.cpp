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

// Times how long an error takes to reach a caller 1 to 50 frames up, as a C++
// exception and as a std::expected or std::optional return value. Each frame
// is its own function that isn't inlined, keeps locals on the stack, and uses
// them after its call returns, so no call becomes a tail call.
//
// The DWT cycle counter times each case 64 times. The results go into
// libexcept_benchmark_results for run.py to read with a debugger. Under QEMU,
// which has no cycle counter, the program only checks that every error
// arrived.

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <optional>
#include <string>
#include <utility>

void test_print(char const* p_text);

#if not defined(LIBEXCEPT_BENCHMARK_CLOCK_MHZ)
#define LIBEXCEPT_BENCHMARK_CLOCK_MHZ 8
#endif

namespace {
constexpr std::uint32_t clock_mhz = LIBEXCEPT_BENCHMARK_CLOCK_MHZ;
constexpr std::uint32_t runs_per_case = 64;
using depths = std::integer_sequence<int, 1, 3, 5, 10, 25, 50>;
// 7 kinds of error path for each depth
constexpr std::size_t case_count = 7 * depths::size();
}  // namespace

/// One case's timings, in cycles
struct benchmark_result
{
  char const* name;
  std::uint32_t depth;
  /// How many of the runs got the error back
  std::uint32_t arrived;
  std::uint32_t min;
  std::uint32_t max;
  std::uint32_t total;
};
static_assert(sizeof(benchmark_result) == 24, "run.py reads 24-byte results");

// NOLINTBEGIN(readability-identifier-naming)
extern "C"
{
  /// run.py waits for this to hold `done_value`
  [[gnu::used]] std::uint32_t volatile libexcept_benchmark_done = 0;
  [[gnu::used]] std::uint32_t volatile libexcept_benchmark_clock_mhz = 0;
  [[gnu::used]] std::uint32_t libexcept_benchmark_result_count = 0;
  [[gnu::used]] std::array<benchmark_result, case_count>
    libexcept_benchmark_results{};
}
// NOLINTEND(readability-identifier-naming)

namespace {
constexpr std::uint32_t done_value = 0xB0BA'CAFE;

std::int32_t volatile side_effect = 0;
// Always 0, but the compiler can't know that, so it can't tell which frames
// return an error
std::int32_t volatile error_input = 0;

struct thrown_error
{
  std::uint32_t code;
};

// The try/catch frames catch this type, which nothing throws
struct unrelated_error
{
  std::uint32_t code;
};

// The trivial error type for std::expected
struct error_code
{
  std::uint32_t code;
};

// The strings stay empty, so they never allocate. Passing them up the stack
// only costs moving and destroying them.
struct two_strings
{
  std::string first;
  std::string second;
};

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

using frame_locals = std::array<std::int32_t volatile, 4>;

std::size_t slot(std::int32_t p_value)
{
  return static_cast<std::uint32_t>(p_value) & 0b11U;
}

template<int Depth>
[[gnu::noinline]] int throw_frame(std::int32_t p_value)
{
  frame_locals locals{};
  locals[slot(p_value)] = p_value;
  if constexpr (Depth == 1) {
    if (p_value >= 0) {
      throw thrown_error{ .code = 1 };
    }
    return locals[0];
  } else {
    int const result = throw_frame<Depth - 1>(p_value + 1);
    return result + locals[1];
  }
}

template<int Depth>
[[gnu::noinline]] int cleanup_frame(std::int32_t p_value)
{
  counted_cleanup const cleanup;
  frame_locals locals{};
  locals[slot(p_value)] = p_value;
  if constexpr (Depth == 1) {
    if (p_value >= 0) {
      throw thrown_error{ .code = 1 };
    }
    return locals[0];
  } else {
    int const result = cleanup_frame<Depth - 1>(p_value + 1);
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

template<int Depth, class Error>
[[gnu::noinline]] std::expected<int, Error> expected_frame(std::int32_t p_value)
{
  frame_locals locals{};
  locals[slot(p_value)] = p_value;
  if constexpr (Depth == 1) {
    if (p_value >= 0) {
      return std::unexpected(Error{});
    }
    return locals[0];
  } else {
    auto result = expected_frame<Depth - 1, Error>(p_value + 1);
    if (not result) {
      return std::unexpected(std::move(result.error()));
    }
    return *result + locals[1];
  }
}

template<int Depth>
[[gnu::noinline]] std::optional<int> optional_frame(std::int32_t p_value)
{
  frame_locals locals{};
  locals[slot(p_value)] = p_value;
  if constexpr (Depth == 1) {
    if (p_value >= 0) {
      return std::nullopt;
    }
    return locals[0];
  } else {
    auto const result = optional_frame<Depth - 1>(p_value + 1);
    if (not result) {
      return std::nullopt;
    }
    return *result + locals[1];
  }
}

std::uint32_t volatile& cycle_counter()
{
  constexpr std::uintptr_t dwt_cyccnt = 0xE000'1004;
  return *reinterpret_cast<std::uint32_t volatile*>(dwt_cyccnt);
}

void start_cycle_counter()
{
  constexpr std::uintptr_t demcr_address = 0xE000'EDFC;
  constexpr std::uintptr_t dwt_ctrl_address = 0xE000'1000;
  constexpr std::uint32_t trace_enable = 1U << 24U;
  constexpr std::uint32_t cycle_count_enable = 1U << 0U;
  auto& demcr = *reinterpret_cast<std::uint32_t volatile*>(demcr_address);
  auto& dwt_ctrl = *reinterpret_cast<std::uint32_t volatile*>(dwt_ctrl_address);
  demcr = demcr | trace_enable;
  dwt_ctrl = dwt_ctrl | cycle_count_enable;
}

// Runs the STM32F103 from its PLL at 72 MHz, its maximum: the board's 8 MHz
// crystal times 9
void set_clock_to_72mhz()
{
  constexpr std::uintptr_t rcc_cr_address = 0x4002'1000;
  constexpr std::uintptr_t rcc_cfgr_address = 0x4002'1004;
  constexpr std::uintptr_t flash_acr_address = 0x4002'2000;
  auto& rcc_cr = *reinterpret_cast<std::uint32_t volatile*>(rcc_cr_address);
  auto& rcc_cfgr = *reinterpret_cast<std::uint32_t volatile*>(rcc_cfgr_address);
  auto& flash_acr =
    *reinterpret_cast<std::uint32_t volatile*>(flash_acr_address);

  constexpr std::uint32_t hse_on = 1U << 16U;
  constexpr std::uint32_t hse_ready = 1U << 17U;
  constexpr std::uint32_t pll_on = 1U << 24U;
  constexpr std::uint32_t pll_ready = 1U << 25U;
  constexpr std::uint32_t pll_source_hse = 1U << 16U;
  constexpr std::uint32_t pll_multiply_by_9 = 0b0111U << 18U;
  // APB1 runs at most at 36 MHz
  constexpr std::uint32_t apb1_divide_by_2 = 0b100U << 8U;
  constexpr std::uint32_t system_clock_pll = 0b10U;
  constexpr std::uint32_t system_clock_status_mask = 0b11U << 2U;
  constexpr std::uint32_t system_clock_status_pll = 0b10U << 2U;
  constexpr std::uint32_t flash_latency_mask = 0b111U;
  // Above 48 MHz, flash needs two wait states
  constexpr std::uint32_t flash_two_wait_states = 0b010U;

  rcc_cr = rcc_cr | hse_on;
  while ((rcc_cr & hse_ready) == 0) {
  }
  flash_acr = (flash_acr & ~flash_latency_mask) | flash_two_wait_states;
  rcc_cfgr = pll_source_hse | pll_multiply_by_9 | apb1_divide_by_2;
  rcc_cr = rcc_cr | pll_on;
  while ((rcc_cr & pll_ready) == 0) {
  }
  rcc_cfgr = rcc_cfgr | system_clock_pll;
  while ((rcc_cfgr & system_clock_status_mask) != system_clock_status_pll) {
  }
}

/**
 * @brief Times p_call, which returns true if the error arrived
 */
template<class Call>
void measure(char const* p_name, std::uint32_t p_depth, Call p_call)
{
  auto& entry =
    libexcept_benchmark_results.at(libexcept_benchmark_result_count);
  libexcept_benchmark_result_count = libexcept_benchmark_result_count + 1;
  entry = benchmark_result{
    .name = p_name,
    .depth = p_depth,
    .arrived = 0,
    .min = std::numeric_limits<std::uint32_t>::max(),
    .max = 0,
    .total = 0,
  };
  for (std::uint32_t run = 0; run < runs_per_case; run++) {
    std::uint32_t const start = cycle_counter();
    bool const error_arrived = p_call();
    std::uint32_t const cycles = cycle_counter() - start;
    if (not error_arrived) {
      continue;
    }
    entry.arrived = entry.arrived + 1;
    entry.total = entry.total + cycles;
    if (cycles < entry.min) {
      entry.min = cycles;
    }
    if (cycles > entry.max) {
      entry.max = cycles;
    }
  }
}

template<int... Depths>
void run_all(std::integer_sequence<int, Depths...>)
{
  (measure("throw",
           Depths,
           [] {
             try {
               side_effect = throw_frame<Depths>(error_input);
             } catch (thrown_error const&) {
               return true;
             }
             return false;
           }),
   ...);
  (measure("throw, a destructor in every frame",
           Depths,
           [] {
             try {
               side_effect = cleanup_frame<Depths>(error_input);
             } catch (thrown_error const&) {
               return true;
             }
             return false;
           }),
   ...);
  (measure("throw, a try/catch in every frame",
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
  (measure("std::expected<int, error_code>",
           Depths,
           [] { return not expected_frame<Depths, error_code>(error_input); }),
   ...);
  (measure("std::expected<int, std::string>",
           Depths,
           [] { return not expected_frame<Depths, std::string>(error_input); }),
   ...);
  (measure("std::expected<int, two_strings>",
           Depths,
           [] { return not expected_frame<Depths, two_strings>(error_input); }),
   ...);
  (measure("std::optional<int>",
           Depths,
           [] { return not optional_frame<Depths>(error_input); }),
   ...);
}

void print_number(std::uint32_t p_value)
{
  std::array<char, 11> text{};
  std::size_t position = text.size() - 1;
  do {
    position--;
    text.at(position) = static_cast<char>('0' + (p_value % 10));
    p_value = p_value / 10;
  } while (p_value != 0);
  test_print(&text.at(position));
}
}  // namespace

int main()
{
  if (clock_mhz == 72) {
    set_clock_to_72mhz();
  }
  libexcept_benchmark_clock_mhz = clock_mhz;
  start_cycle_counter();
  run_all(depths{});
  libexcept_benchmark_done = done_value;

  int failures = 0;
  for (std::uint32_t i = 0; i < libexcept_benchmark_result_count; i++) {
    auto const& entry = libexcept_benchmark_results.at(i);
    if (entry.arrived != runs_per_case) {
      failures++;
      test_print("FAILED: ");
      test_print(entry.name);
      test_print(", ");
      print_number(entry.depth);
      test_print(" frames: the error didn't arrive\n");
    }
  }
  if (failures == 0) {
    test_print("error_paths: every error arrived\n");
  }
  return failures;
}
