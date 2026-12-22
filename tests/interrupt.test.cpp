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

// Throws inside an interrupt handler. An exception caught inside the handler
// works as it does anywhere else. One that escapes the handler calls
// std::terminate(), because unwinding can't continue into the code that the
// interrupt stopped. The interrupt is PendSV, which the program sets pending
// itself, so the test needs no peripherals.
//
// The runtime runs on a Cortex-M only, so this test runs under QEMU. See
// tests/cortex_m/startup.cpp.

#include <cstdint>
#include <exception>

void test_print(char const* p_text);
[[noreturn]] void test_exit(int p_code);

namespace {
struct interrupt_error
{
  int code;
};

[[gnu::noinline]] void throw_interrupt_error(int p_code)
{
  throw interrupt_error{ p_code };
}

bool caught_inside = false;

void catch_inside_the_handler()
{
  try {
    throw_interrupt_error(1);
  } catch (interrupt_error const& error) {
    caught_inside = (error.code == 1);
  }
}

void escape_the_handler()
{
  throw_interrupt_error(2);
}

// What the PendSV handler runs
void (*volatile pend_sv_work)() = nullptr;

void run_in_pend_sv(void (*p_work)())
{
  pend_sv_work = p_work;
  // ICSR, bit 28: PENDSVSET
  auto* icsr = reinterpret_cast<std::uint32_t volatile*>(0xE000'ED04);
  *icsr = 1U << 28U;
  // PendSV runs before the next instruction after these barriers.
  asm volatile("dsb\nisb" ::: "memory");
}

[[noreturn]] void terminate_after_escape()
{
  test_print("interrupt: all tests passed\n");
  test_exit(0);
}
}  // namespace

extern "C" void pend_sv_handler()
{
  pend_sv_work();
}

int main()
{
  run_in_pend_sv(catch_inside_the_handler);
  if (not caught_inside) {
    test_print("FAILED: catch_inside_the_handler: not caught\n");
    return 1;
  }

  std::set_terminate(terminate_after_escape);
  run_in_pend_sv(escape_the_handler);
  test_print("FAILED: escape_the_handler: std::terminate() wasn't called\n");
  return 1;
}
