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

// Tests with more than one exception alive at a time: a throw from inside a
// handler, a try/catch inside a handler, and a throw and catch inside a
// destructor that runs while another exception unwinds. Each test checks the
// value that was caught, that every exception was destroyed exactly once, and
// what std::uncaught_exceptions() reported.
//
// The runtime runs on a Cortex-M only, so these tests run under QEMU. See
// tests/cortex_m/startup.cpp.

#include <exception>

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

// An exception that carries a value and counts its destructions.
struct error
{
  explicit error(int p_value)
    : value(p_value)
  {
  }
  error(error const&) = default;
  error& operator=(error const&) = default;
  ~error()
  {
    destroyed++;
  }
  int value;
};

// A second type, so tests can catch one exception and not the other.
struct other_error : error
{
  using error::error;
};

[[gnu::noinline]] void throw_error(int p_value)
{
  throw error(p_value);
}

[[gnu::noinline]] void throw_other_error(int p_value)
{
  throw other_error(p_value);
}

// What the destructor of a guard saw while it ran.
int caught_in_destructor = 0;
int uncaught_in_destructor = 0;

// Throws and catches inside its destructor, which runs while the exception
// that unwinds its frame is still in flight.
struct throwing_guard
{
  throwing_guard() = default;
  throwing_guard(throwing_guard const&) = delete;
  throwing_guard& operator=(throwing_guard const&) = delete;
  ~throwing_guard()
  {
    uncaught_in_destructor = std::uncaught_exceptions();
    try {
      throw_other_error(2);
    } catch (other_error const& p_error) {
      caught_in_destructor = p_error.value;
    }
  }
};

// Like throwing_guard, but the destructor's handler rethrows its exception
// and catches it again.
struct rethrowing_guard
{
  rethrowing_guard() = default;
  rethrowing_guard(rethrowing_guard const&) = delete;
  rethrowing_guard& operator=(rethrowing_guard const&) = delete;
  ~rethrowing_guard()
  {
    try {
      throw_other_error(3);
    } catch (other_error const&) {
      try {
        throw;
      } catch (other_error const& p_error) {
        caught_in_destructor = p_error.value;
      }
    }
  }
};

// Rethrows the exception whose handler is running and catches it again,
// inside a destructor that runs while another exception leaves that handler.
struct handled_rethrowing_guard
{
  handled_rethrowing_guard() = default;
  handled_rethrowing_guard(handled_rethrowing_guard const&) = delete;
  handled_rethrowing_guard& operator=(handled_rethrowing_guard const&) = delete;
  ~handled_rethrowing_guard()
  {
    try {
      throw;
    } catch (error const& p_error) {
      caught_in_destructor = p_error.value;
    }
  }
};

[[gnu::noinline]] void unwind_through_throwing_guard()
{
  throwing_guard guard;
  throw_error(1);
}

[[gnu::noinline]] void unwind_through_rethrowing_guard()
{
  rethrowing_guard guard;
  throw_error(1);
}

// Runs p_run, which must let an error escape, and checks the value caught
// and the number of exceptions destroyed after the handler ends.
void check(char const* p_name, int p_value, int p_destroyed, void (*p_run)())
{
  destroyed = 0;
  try {
    p_run();
  } catch (error const& p_error) {
    if (p_error.value != p_value) {
      fail(p_name, "caught the wrong value");
    }
    if (std::uncaught_exceptions() != 0) {
      fail(p_name, "uncaught_exceptions() is not 0 in the handler");
    }
  }
  if (destroyed != p_destroyed) {
    fail(p_name, "wrong number of exceptions destroyed");
  }
}
}  // namespace

int main()
{
  // catch (A) { throw B; }: B escapes, A is destroyed as B leaves A's handler.
  check("throw_from_handler", 2, 2, [] {
    try {
      throw_error(1);
    } catch (error const&) {
      throw_other_error(2);
    }
  });

  // A whole try/catch inside a handler, then `throw;` rethrows the outer one.
  check("rethrow_after_inner_catch", 1, 2, [] {
    try {
      throw_error(1);
    } catch (error const&) {
      try {
        throw_other_error(2);
      } catch (other_error const&) {
      }
      throw;
    }
  });

  // A rethrow caught again inside the same handler.
  check("rethrow_caught_in_handler", 1, 1, [] {
    try {
      throw_error(1);
    } catch (error const& p_error) {
      try {
        throw;
      } catch (error const& p_inner) {
        if (&p_inner != &p_error) {
          fail("rethrow_caught_in_handler", "rethrew a different object");
        }
      }
      throw;
    }
  });

  // A destructor throws and catches while the outer exception unwinds.
  caught_in_destructor = 0;
  uncaught_in_destructor = 0;
  check("throw_in_destructor", 1, 2, unwind_through_throwing_guard);
  if (caught_in_destructor != 2) {
    fail("throw_in_destructor", "destructor caught the wrong value");
  }
  if (uncaught_in_destructor != 1) {
    fail("throw_in_destructor", "uncaught_exceptions() is not 1 in unwinding");
  }

  // The same, with a rethrow inside the destructor's handler.
  caught_in_destructor = 0;
  check("rethrow_in_destructor", 1, 2, unwind_through_rethrowing_guard);
  if (caught_in_destructor != 3) {
    fail("rethrow_in_destructor", "destructor caught the wrong value");
  }

  // catch (A) { guard; throw B; }: while B leaves A's handler, the guard's
  // destructor rethrows A, the exception being handled, and catches it.
  caught_in_destructor = 0;
  check("rethrow_handled_during_unwind", 2, 2, [] {
    try {
      throw_error(1);
    } catch (error const&) {
      handled_rethrowing_guard guard;
      throw_other_error(2);
    }
  });
  if (caught_in_destructor != 1) {
    fail("rethrow_handled_during_unwind", "destructor caught the wrong value");
  }

  if (failures == 0) {
    test_print("nested: all tests passed\n");
  }
  return failures;
}
