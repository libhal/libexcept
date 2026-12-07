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

// Tests which handler catches an exception, for each kind of class type_info:
// a class with no bases, single inheritance, multiple inheritance, and
// virtual inheritance, plus a hierarchy that fills the runtime's list of
// types. Each test checks that the right handler ran and that
// it got the right sub-object, and that handlers for unrelated types and
// private bases are skipped. Nothing here throws or catches a non-class type:
// the C++ ABI library defines their type_info objects next to its
// dynamic_cast code, so one would link that code, which
// libexcept_vtables_test() checks is absent.
//
// The runtime runs on a Cortex-M only, so these tests run under QEMU. See
// tests/cortex_m/startup.cpp.

#include <cstdint>

void test_print(char const* p_text);

// NOLINTBEGIN(bugprone-reserved-identifier)
// NOLINTBEGIN(readability-identifier-naming)
extern "C"
{
  // vtable for __cxxabiv1::__si_class_type_info
  extern std::uintptr_t const _ZTVN10__cxxabiv120__si_class_type_infoE[2];
}
// NOLINTEND(readability-identifier-naming)
// NOLINTEND(bugprone-reserved-identifier)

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

// A class with no bases.
struct plain_error
{
  int value;
};

// A class with no bases and no relation to the others.
struct unrelated_error
{
  int value;
};

// Single inheritance, two levels deep.
struct base_error
{
  int base_value;
};
struct middle_error : base_error
{
  int middle_value;
};
struct leaf_error : middle_error
{
  int leaf_value;
};

// Multiple inheritance. right_part sits after left_part in both_error, so
// catching it must adjust the pointer.
struct left_part
{
  int left_value;
};
struct right_part
{
  int right_value;
};
struct both_error
  : left_part
  , right_part
{
  int both_value;
};

// Virtual inheritance: shared_part is one sub-object reached through both
// sides of the diamond.
struct shared_part
{
  int shared_value;
};
struct side_a : virtual shared_part
{
  int a_value;
};
struct side_b : virtual shared_part
{
  int b_value;
};
struct diamond_error
  : side_a
  , side_b
{
  int diamond_value;
};

// Seven classes in a chain. Throwing the last fills all 8 entries of the
// runtime's type list: catch (...), the thrown type, and its 6 bases.
struct level_0
{
  int value;
};
struct level_1 : level_0
{};
struct level_2 : level_1
{};
struct level_3 : level_2
{};
struct level_4 : level_3
{};
struct level_5 : level_4
{};
struct level_6 : level_5
{};

// A private base must not catch.
struct private_error : private left_part
{
  explicit private_error(int p_value)
    : left_part{ p_value }
  {
  }
};

[[gnu::noinline]] void throw_plain()
{
  throw plain_error{ 1 };
}

[[gnu::noinline]] void throw_unrelated()
{
  throw unrelated_error{ 2 };
}

[[gnu::noinline]] void throw_leaf()
{
  leaf_error error{};
  error.base_value = 3;
  error.middle_value = 4;
  error.leaf_value = 5;
  throw error;
}

[[gnu::noinline]] void throw_both()
{
  both_error error{};
  error.left_value = 6;
  error.right_value = 7;
  error.both_value = 8;
  throw error;
}

[[gnu::noinline]] void throw_diamond()
{
  diamond_error error{};
  error.shared_value = 9;
  error.a_value = 10;
  error.b_value = 11;
  error.diamond_value = 12;
  throw error;
}

[[gnu::noinline]] void throw_level_6()
{
  level_6 error{};
  error.value = 15;
  throw error;
}

[[gnu::noinline]] void throw_private()
{
  throw private_error(13);
}

void class_type_test()
{
  try {
    throw_plain();
  } catch (unrelated_error const&) {
    fail("class_type", "an unrelated handler caught it");
  } catch (plain_error const& p_error) {
    if (p_error.value != 1) {
      fail("class_type", "caught the wrong value");
    }
    return;
  }
  fail("class_type", "nothing caught it");
}

void unrelated_type_test()
{
  try {
    throw_unrelated();
  } catch (plain_error const&) {
    fail("unrelated_type", "a handler for another class caught it");
  } catch (base_error const&) {
    fail("unrelated_type", "a handler for another class caught it");
  } catch (unrelated_error const& p_error) {
    if (p_error.value != 2) {
      fail("unrelated_type", "caught the wrong value");
    }
    return;
  }
  fail("unrelated_type", "nothing caught it");
}

void single_inheritance_test()
{
  try {
    throw_leaf();
  } catch (base_error const& p_error) {
    if (p_error.base_value != 3) {
      fail("single_inheritance_base", "caught the wrong value");
    }
  }

  try {
    throw_leaf();
  } catch (middle_error const& p_error) {
    if (p_error.middle_value != 4) {
      fail("single_inheritance_middle", "caught the wrong value");
    }
  }
}

void multiple_inheritance_test()
{
  try {
    throw_both();
  } catch (right_part const& p_error) {
    if (p_error.right_value != 7) {
      fail("multiple_inheritance_right", "caught the wrong sub-object");
    }
  }

  try {
    throw_both();
  } catch (left_part const& p_error) {
    if (p_error.left_value != 6) {
      fail("multiple_inheritance_left", "caught the wrong sub-object");
    }
  }
}

void virtual_inheritance_test()
{
  try {
    throw_diamond();
  } catch (shared_part const& p_error) {
    if (p_error.shared_value != 9) {
      fail("virtual_inheritance_shared", "caught the wrong sub-object");
    }
  }

  try {
    throw_diamond();
  } catch (side_b const& p_error) {
    if (p_error.b_value != 11) {
      fail("virtual_inheritance_side_b", "caught the wrong sub-object");
    }
  }
}

void full_type_list_test()
{
  try {
    throw_level_6();
  } catch (level_0 const& p_error) {
    if (p_error.value != 15) {
      fail("full_type_list", "caught the wrong value");
    }
    return;
  }
  fail("full_type_list", "nothing caught it");
}

void private_base_test()
{
  try {
    throw_private();
  } catch (left_part const&) {
    fail("private_base", "a handler for a private base caught it");
  } catch (private_error const&) {
    return;
  }
  fail("private_base", "nothing caught it");
}

// libexcept defines the type_info vtables weakly. The C++ ABI library's
// definitions would replace them if anything linked its dynamic_cast code,
// which this program has no use for. libexcept's second word is 2.
void libexcept_vtables_test()
{
  if (_ZTVN10__cxxabiv120__si_class_type_infoE[1] != 2) {
    fail("libexcept_vtables", "the C++ ABI library's vtables were linked");
  }
}
}  // namespace

int main()
{
  class_type_test();
  unrelated_type_test();
  single_inheritance_test();
  multiple_inheritance_test();
  virtual_inheritance_test();
  full_type_list_test();
  private_base_test();
  libexcept_vtables_test();

  if (failures == 0) {
    test_print("catch_type: all tests passed\n");
  }
  return failures;
}
