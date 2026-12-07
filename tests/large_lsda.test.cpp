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

// Tests throws through functions whose LSDA header holds values of 128 or
// more: the length of the call-site table, and the offset to the end of the
// type table. ULEB128 stores such values in two or more bytes. Each test
// checks the value that was caught and how many destructors ran.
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

int volatile throw_at = 0;

[[gnu::noinline]] void step(int p_step)
{
  if (p_step == throw_at) {
    throw error{ p_step };
  }
}

// Each call has one more guard alive than the call before it, so each call
// needs a call-site record of its own. 40 records take more than 128 bytes.
[[gnu::always_inline]] inline void forty_guarded_steps()
{
  guard guard0;
  step(0);
  guard guard1;
  step(1);
  guard guard2;
  step(2);
  guard guard3;
  step(3);
  guard guard4;
  step(4);
  guard guard5;
  step(5);
  guard guard6;
  step(6);
  guard guard7;
  step(7);
  guard guard8;
  step(8);
  guard guard9;
  step(9);
  guard guard10;
  step(10);
  guard guard11;
  step(11);
  guard guard12;
  step(12);
  guard guard13;
  step(13);
  guard guard14;
  step(14);
  guard guard15;
  step(15);
  guard guard16;
  step(16);
  guard guard17;
  step(17);
  guard guard18;
  step(18);
  guard guard19;
  step(19);
  guard guard20;
  step(20);
  guard guard21;
  step(21);
  guard guard22;
  step(22);
  guard guard23;
  step(23);
  guard guard24;
  step(24);
  guard guard25;
  step(25);
  guard guard26;
  step(26);
  guard guard27;
  step(27);
  guard guard28;
  step(28);
  guard guard29;
  step(29);
  guard guard30;
  step(30);
  guard guard31;
  step(31);
  guard guard32;
  step(32);
  guard guard33;
  step(33);
  guard guard34;
  step(34);
  guard guard35;
  step(35);
  guard guard36;
  step(36);
  guard guard37;
  step(37);
  guard guard38;
  step(38);
  guard guard39;
  step(39);
}

// An LSDA with a call-site table and no type table
[[gnu::noinline]] void cleanups_only()
{
  forty_guarded_steps();
}

// An LSDA with a call-site table and a type table
[[gnu::noinline]] int catch_inside()
{
  try {
    forty_guarded_steps();
  } catch (error const& p_error) {
    return p_error.value;
  }
  return -1;
}

void check_cleanups_only(char const* p_name, int p_step)
{
  destroyed = 0;
  throw_at = p_step;
  int caught = -1;
  try {
    cleanups_only();
  } catch (error const& p_error) {
    caught = p_error.value;
  }
  if (caught != p_step) {
    fail(p_name, "caught the wrong value");
  }
  if (destroyed != (p_step + 1)) {
    fail(p_name, "ran the wrong number of destructors");
  }
}

void check_catch_inside(char const* p_name, int p_step)
{
  destroyed = 0;
  throw_at = p_step;
  if (catch_inside() != p_step) {
    fail(p_name, "caught the wrong value");
  }
  if (destroyed != (p_step + 1)) {
    fail(p_name, "ran the wrong number of destructors");
  }
}
}  // namespace

int main()
{
  check_cleanups_only("cleanups_only_first_call", 0);
  check_cleanups_only("cleanups_only_last_call", 39);
  check_catch_inside("catch_inside_first_call", 0);
  check_catch_inside("catch_inside_last_call", 39);

  if (failures == 0) {
    test_print("large_lsda: all tests passed\n");
  }
  return failures;
}
