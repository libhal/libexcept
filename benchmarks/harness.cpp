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

// Sets the clock, starts the DWT cycle counter and runs the cases. The results
// go into libexcept_benchmark_results for run.py to read with a debugger.
// Under QEMU, which has no cycle counter, the program only checks that every
// run ended the way its path should.

#include <array>
#include <cstdint>

#include "harness.hpp"

#if not defined(LIBEXCEPT_BENCHMARK_CLOCK_MHZ)
#define LIBEXCEPT_BENCHMARK_CLOCK_MHZ 8
#endif

// NOLINTBEGIN(readability-identifier-naming)
extern "C"
{
  /// run.py waits for this to hold 0xB0BA'CAFE
  [[gnu::used]] std::uint32_t volatile libexcept_benchmark_done = 0;
  [[gnu::used]] std::uint32_t volatile libexcept_benchmark_clock_mhz = 0;
  [[gnu::used]] std::uint32_t libexcept_benchmark_result_count = 0;
  [[gnu::used]] std::array<benchmark_result, 96> libexcept_benchmark_results{};
}
// NOLINTEND(readability-identifier-naming)

namespace benchmark {
std::int32_t volatile error_input = 0;
std::int32_t volatile side_effect = 0;
}  // namespace benchmark

namespace {
constexpr std::uint32_t clock_mhz = LIBEXCEPT_BENCHMARK_CLOCK_MHZ;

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
  benchmark::run_cases();
  libexcept_benchmark_done = 0xB0BA'CAFE;

  int failures = 0;
  for (std::uint32_t i = 0; i < libexcept_benchmark_result_count; i++) {
    auto const& entry = libexcept_benchmark_results.at(i);
    if (entry.correct != benchmark::runs_per_case) {
      failures++;
      test_print("FAILED: ");
      test_print(entry.name);
      test_print(", ");
      print_number(entry.depth);
      test_print(entry.success_path != 0
                   ? " frames: an error arrived on the success path\n"
                   : " frames: the error didn't arrive\n");
    }
  }
  if (failures == 0) {
    test_print("benchmark: every run ended the way its path should\n");
  }
  return failures;
}
