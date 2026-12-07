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

// Tests throws through a landing pad that only runs destructors, in a function
// that also has a try/catch block, so its LSDA has a type table. The handlers
// don't catch the thrown type. Each test checks the value that was caught and
// that the guard was destroyed exactly once.
//
// The runtime runs on a Cortex-M only, so these tests run under QEMU. See
// tests/cortex_m/startup.cpp.

void test_print(char const* p_text);

namespace {
int failures = 0;

void fail(char const* p_name, char const* p_reason)
{
  failures++;
  test_print("FAILED: ");
  test_print(p_name);
  test_print(": ");
  test_print(p_reason);
  test_print("\n");
}

int destroyed = 0;

// Counts its destructions
struct guard
{
  guard() = default;
  guard(guard const&) = delete;
  guard& operator=(guard const&) = delete;
  ~guard()
  {
    destroyed++;
  }
};

struct error
{
  int value;
};

struct other_error
{
  int value;
};

struct third_error
{
  int value;
};

int volatile throw_at = 0;
int volatile sink = 0;

[[gnu::noinline]] void step(int p_step)
{
  if (p_step == throw_at) {
    throw error{ p_step };
  }
}

// The cleanup comes before a try/catch block with one handler
[[gnu::noinline]] void cleanup_then_one_handler()
{
  guard cleanup;
  step(0);
  try {
    step(1);
  } catch (other_error const&) {
    sink = 1;
  }
}

// The cleanup comes before a try/catch block with two handlers
[[gnu::noinline]] void cleanup_then_two_handlers()
{
  guard cleanup;
  step(0);
  try {
    step(1);
  } catch (other_error const&) {
    sink = 1;
  } catch (third_error const&) {
    sink = 2;
  }
}

// The cleanup comes after a try/catch block
[[gnu::noinline]] void handlers_then_cleanup()
{
  try {
    step(1);
  } catch (other_error const&) {
    sink = 1;
  } catch (third_error const&) {
    sink = 2;
  }
  guard cleanup;
  step(0);
}

void check(char const* p_name, void (*p_function)())
{
  destroyed = 0;
  throw_at = 0;
  int caught = -1;
  try {
    p_function();
  } catch (error const& p_error) {
    caught = p_error.value;
  }
  if (caught != 0) {
    fail(p_name, "caught the wrong value");
  }
  if (destroyed != 1) {
    fail(p_name, "didn't destroy the guard exactly once");
  }
}
}  // namespace

int main()
{
  check("cleanup_then_one_handler", cleanup_then_one_handler);
  check("cleanup_then_two_handlers", cleanup_then_two_handlers);
  check("handlers_then_cleanup", handlers_then_cleanup);

  if (failures == 0) {
    test_print("cleanup: all tests passed\n");
  }
  return failures;
}
