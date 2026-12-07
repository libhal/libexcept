// Copyright 2024 - 2025 Khalil Estell and the libhal contributors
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

#include <cstddef>
#include <cstdlib>

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <span>
#include <typeinfo>

#include <libexcept/allocator.hpp>

#include "internal.hpp"

void start_sub();
void end_sub();

// NOLINTBEGIN(bugprone-reserved-identifier)
// NOLINTBEGIN(readability-identifier-naming)
extern "C"
{
  void _exit([[maybe_unused]] int rc);
  void* __wrap___cxa_allocate_exception(size_t);
  void __wrap___cxa_free_exception(void*);
  void __wrap___cxa_call_unexpected(void*);
  void __wrap___cxa_end_catch();
  void* __wrap___cxa_begin_catch(void*);
  void __wrap___cxa_end_cleanup();
  void __wrap__Unwind_Resume(void*);
  unsigned int __wrap___cxa_uncaught_exceptions() noexcept;
  void __wrap___cxa_rethrow() noexcept(false);
  void __wrap___cxa_throw(except::exception_ptr p_thrown_exception,
                          std::type_info* p_type_info,
                          except::destructor_t p_destructor) noexcept(false);
}  // extern "C"
// NOLINTEND(readability-identifier-naming)
// NOLINTEND(bugprone-reserved-identifier)

namespace except {

// One control block per thread: each holds the exception that thread is
// throwing or handling. Without threads, picolibc's startup sets up the one
// TLS block and this behaves like a global.
thread_local exception_control_block control_block{};

su16_t* get_su16(void* p_ptr)
{
  return reinterpret_cast<su16_t*>(p_ptr);
}
lu_t* get_lu(void* p_ptr)
{
  return reinterpret_cast<lu_t*>(p_ptr);
}

/**
 * @brief Captures the registers a callee must preserve
 *
 * Captures R4 to R11, SP and, with an FPU, D8 to D15. The LR (link) register is
 * copied into the PC register of the `except::cortex_m_cpu&`. The LR member
 * variable is left as is and will be updated as the unwinding proceeds. R12 is
 * not captured: it isn't preserved across a call, so nothing reads it.
 */
[[gnu::naked, gnu::noinline]] void capture_cpu_core(except::cortex_m_cpu&)
{
  // ARM calling conventions states that arguments are passed into R0-R3.
  // The single reference parameter p_cpu_core is in R0.
  asm volatile(
#if defined(__ARM_FP)
    // Store D8 to D15 into `except::cortex_m_cpu::d8_to_d15`, the first
    // member. R0 now points to `except::cortex_m_cpu::r0`.
    "vstmia r0!, {d8-d15}\n"
#endif
    // Add 16 bytes to the address within R0 to skip over R0-R3. We assume
    // `__cxa_throw` & `__cxa_rethrow` will never utilize the `sp = r[nnnn]`
    // instruction, meaning that the non-callee preserved registers can be
    // skipped. R0 now points to `except::cortex_m_cpu::r4`
    "add   r0, #16\n"
    // Store R4 to R11 into `except::cortex_m_cpu::r4` to
    // `except::cortex_m_cpu::r11`. The ! means, increment R<N> by the number of
    // words stored. R0 now points at `except::cortex_m_cpu::ip`.
    "stmia r0!, {r4-r11}\n"
    // Store SP into `except::cortex_m_cpu::sp`, one word past IP
    "str sp, [r0, #4]\n"
    // Store LR into `except::cortex_m_cpu::pc`, three words past IP
    "str lr, [r0, #12]\n"
    "bx lr\n"
    "\n");
}

#if defined(__ARM_FP)
static_assert(offsetof(except::cortex_m_cpu, d8_to_d15) == 0);
static_assert(offsetof(except::cortex_m_cpu, r0) ==
              (16 * sizeof(except::register_t)));
#else
static_assert(offsetof(except::cortex_m_cpu, r0) == 0);
#endif
static_assert((offsetof(except::cortex_m_cpu, sp) -
               offsetof(except::cortex_m_cpu, ip)) == 4);
static_assert((offsetof(except::cortex_m_cpu, pc) -
               offsetof(except::cortex_m_cpu, ip)) == 12);

struct index_less_than
{
  bool operator()(index_entry_t const& left, index_entry_t const& right)
  {
    return left.function() < right.function();
  }
  bool operator()(index_entry_t const& left, std::uint32_t right)
  {
    // De Morgan's laws to flip the < sign. Otherwise I have to cast.
    return right >= left.function();
  }
  bool operator()(std::uint32_t left, index_entry_t const& right)
  {
    return left < right.function();
  }
  bool operator()(std::uint32_t left, std::uint32_t right)
  {
    return left < right;
  }
};

std::span<index_entry_t const> get_arm_exception_index()
{
  return { &__exidx_start, &__exidx_end };
}

// NOLINTBEGIN(bugprone-reserved-identifier)
// NOLINTBEGIN(readability-identifier-naming)
namespace __except_abi::inline v1 {
// This is here for documentation purposes. This will change and should not be
// considered to be stable.
struct nearpoint_descriptor
{
  std::uint32_t normal_block_size = 0;
  std::uint32_t text_starting_address = 0;
  std::uint32_t small_block_size = 0;
  std::uint32_t small_starting_address = 0;
};
[[gnu::weak]] std::span<std::uint32_t const> near_point_descriptor{};
[[gnu::weak]] std::span<std::uint32_t const> normal_table{};
[[gnu::weak]] std::span<std::uint32_t const> small_table{};
}  // namespace __except_abi::inline v1
// NOLINTEND(readability-identifier-naming)
// NOLINTEND(bugprone-reserved-identifier)

index_entry_t const& get_index_entry_near_point(std::uint32_t p_program_counter)
{
  auto const index_table = get_arm_exception_index();

  auto const block_power = except::__except_abi::near_point_descriptor[0];
  auto const program_offset = except::__except_abi::near_point_descriptor[1];
  auto const pc = p_program_counter - program_offset;

  auto const block_index = pc >> block_power;
  auto const linear_info = except::__except_abi::normal_table[block_index];
  auto const entry_start = linear_info >> block_power;

  auto const inter_block_mask = (1U << block_power) - 1U;
  auto const entry_count = linear_info & inter_block_mask;
  auto const inter_block_location = pc & inter_block_mask;

  auto const scaled = inter_block_location * entry_count;
  auto const guess_offset = scaled >> block_power;
  auto const initial_guess = static_cast<ptrdiff_t>(entry_start + guess_offset);

  auto guess = index_table.begin() + initial_guess;

  if (p_program_counter < guess->function()) {
    do {
      --guess;
    } while (guess->function() > p_program_counter);
  } else {
    do {
      ++guess;
    } while (guess->function() <= p_program_counter);
    --guess;
  }

  return *guess;
}

index_entry_t const& get_index_entry(std::uint32_t p_program_counter)
{
  auto const index_table = get_arm_exception_index();
  auto const& index =
    std::ranges::upper_bound(index_table, p_program_counter, index_less_than{});

  if (index == index_table.begin()) {
    return *index;
  }
  return *(index - 1);
}

std::uintptr_t near_point_guess_index(std::uintptr_t p_program_counter)
{
  auto const block_power = except::__except_abi::near_point_descriptor[0];
  auto const program_offset = except::__except_abi::near_point_descriptor[1];
  auto const pc = p_program_counter - program_offset;

  auto const inter_block_mask = (1U << block_power) - 1U;
  auto const inter_block_location = pc & inter_block_mask;
  auto const block_index = pc >> block_power;
  auto const linear_info = except::__except_abi::normal_table[block_index];

  auto const average_size = linear_info & inter_block_mask;
  auto const entry_start = linear_info >> block_power;
  if (average_size == 0) {
    return entry_start;
  }
  auto const guess_offset = inter_block_location / average_size;
  auto const location = entry_start + guess_offset;

  return location;
}

[[gnu::always_inline]] inline constexpr std::uint32_t read_uleb128(
  std::uint8_t const** p_ptr)
{
  std::uint32_t result = 0;
  std::uint8_t shift_amount = 0;

  while (true) {
    std::uint8_t const uleb128 = **p_ptr;

    result |= (uleb128 & 0x7F) << shift_amount;
    (*p_ptr)++;

    if ((uleb128 == 0x80) == 0x00) {
      break;
    }

    shift_amount += 7;
  }

  return result;
}

[[gnu::always_inline]] inline constexpr std::int32_t read_sleb128(
  std::uint8_t const** p_ptr)
{
  constexpr std::uint8_t leb128_bits = 7;
  std::int32_t result = 0;
  std::uint32_t shift_amount = 0;

  // No number we deal with on the 32-bit system will or should exceed 31-bits
  // of information
  for (std::size_t i = 0; i < sizeof(std::int32_t); i++) {
    std::uint8_t const sleb128 = **p_ptr;

    result |= (sleb128 & 0x7F) << shift_amount;
    (*p_ptr)++;

    if ((sleb128 & 0x80) == 0x00) {
      auto const bytes_consumed = i + 1;
      auto const loaded_bits = bytes_consumed * leb128_bits;
      auto const ext_shift_amount =
        static_cast<std::int32_t>(32L - loaded_bits);
      // Shift to the left up to the signed MSB bit
      result <<= ext_shift_amount;
      // Arithmetic shift right to sign extend number
      result >>= ext_shift_amount;
      break;
    }

    shift_amount += 7;
  }

  return result;
}

template<size_t DecodedCount>
struct decoded_uleb128_t
{
  // Not zeroed: multi_read_uleb128() writes every element. Zeroing 20 bytes
  // made GCC call memset at -Os, a byte at a time, for every frame with a
  // cleanup.
  std::array<std::uint32_t, DecodedCount> data;
  std::uint8_t const* last_read;
};

template<size_t N>
inline constexpr decoded_uleb128_t<N> multi_read_uleb128(
  std::uint8_t const* p_ptr)
{
  decoded_uleb128_t<N> result;

  // Each value's bytes hold 7 bits each, least significant first, and every
  // byte but the last has its top bit set.
  for (auto& value : result.data) {
    std::uint32_t decoded = 0;
    std::uint32_t shift_amount = 0;
    std::uint8_t uleb128 = 0;
    do {
      uleb128 = *(p_ptr++);
      decoded |= (uleb128 & 0x7FU) << shift_amount;
      shift_amount += 7;
    } while ((uleb128 & 0x80U) != 0);
    value = decoded;
  }

  result.last_read = p_ptr;

  return result;
}

template<typename T>
T const* as(void const* p_ptr)
{
  return reinterpret_cast<T const*>(p_ptr);
}

/**
 * @brief Dwarf exception handling personality encodings
 *
 * Spec:
 * https://refspecs.linuxfoundation.org/LSB_1.3.0/gLSB/gLSB/ehframehdr.html
 */
enum class lsda_encoding : std::uint8_t
{
  absptr = 0x00,
  uleb128 = 0x01,
  udata2 = 0x02,
  udata4 = 0x03,
  udata8 = 0x04,
  sleb128 = 0x09,
  sdata2 = 0x0A,
  sdata4 = 0x0B,
  sdata8 = 0x0C,

  pcrel = 0x10,
  textrel = 0x20,
  datarel = 0x30,
  funcrel = 0x40,
  aligned = 0x50,

  // no data follows
  omit = 0xff,
};

constexpr lsda_encoding operator&(lsda_encoding const& p_encoding,
                                  std::uint8_t const& p_byte)
{
  return static_cast<lsda_encoding>(static_cast<std::uint8_t>(p_encoding) &
                                    p_byte);
}
constexpr lsda_encoding operator&(lsda_encoding const& p_encoding,
                                  lsda_encoding const& p_byte)
{
  return static_cast<lsda_encoding>(static_cast<std::uint8_t>(p_encoding) &
                                    static_cast<std::uint8_t>(p_byte));
}

template<lsda_encoding encoding>
[[gnu::always_inline]] inline std::uintptr_t read_encoded_data(
  std::uint8_t const** p_data)
{
  std::uint8_t const* ptr = *p_data;
  std::uintptr_t result = 0;

  if constexpr (encoding == lsda_encoding::omit) {
    return 0;
  }

  static constexpr auto encoding_type = encoding & 0x0F;

  if constexpr (encoding_type == lsda_encoding::absptr) {
    result = *as<uintptr_t>(ptr);
    ptr += sizeof(uintptr_t);
  }
  if constexpr (encoding_type == lsda_encoding::uleb128) {
    result = read_uleb128(&ptr);
  }
  if constexpr (encoding_type == lsda_encoding::udata2) {
    result = *as<uint16_t>(ptr);
    ptr += sizeof(uint16_t);
  }
  if constexpr (encoding_type == lsda_encoding::udata4) {
    result = *as<uint32_t>(ptr);
    ptr += sizeof(uint32_t);
  }
  if constexpr (encoding_type == lsda_encoding::sdata2) {
    result = *as<int16_t>(ptr);
    ptr += sizeof(int16_t);
  }
  if constexpr (encoding_type == lsda_encoding::sdata4) {
    result = *as<int32_t>(ptr);
    ptr += sizeof(int32_t);
  }
  if constexpr (encoding_type == lsda_encoding::sdata8) {
    result = *as<int64_t>(ptr);
    ptr += sizeof(int64_t);
  }
  if constexpr (encoding_type == lsda_encoding::udata8) {
    result = *as<uint64_t>(ptr);
    ptr += sizeof(uint64_t);
  }
  if constexpr (encoding_type == lsda_encoding::sleb128) {
    result = read_sleb128(&ptr);
  }

  // Handle indirection GCC extension
  if constexpr (static_cast<bool>(encoding & 0x80)) {
    // NOLINTNEXTLINE(performance-no-int-to-ptr)
    result = *reinterpret_cast<std::uintptr_t const*>(result);
  }

  *p_data = ptr;

  return result;
}

[[gnu::always_inline]] inline std::uintptr_t read_encoded_data(
  std::uint8_t const** p_data,
  lsda_encoding p_encoding)
{
  std::uintptr_t result = 0;

  if (p_encoding == lsda_encoding::omit) {
    return 0;
  }

  auto const encoding_type = p_encoding & 0x0F;

  switch (encoding_type) {
    case lsda_encoding::absptr:
      result = read_encoded_data<lsda_encoding::absptr>(p_data);
      break;
    case lsda_encoding::uleb128:
      result = read_encoded_data<lsda_encoding::uleb128>(p_data);
      break;
    case lsda_encoding::udata2:
      result = read_encoded_data<lsda_encoding::udata2>(p_data);
      break;
    case lsda_encoding::udata4:
      result = read_encoded_data<lsda_encoding::udata4>(p_data);
      break;
    case lsda_encoding::sdata2:
      result = read_encoded_data<lsda_encoding::sdata2>(p_data);
      break;
    case lsda_encoding::sdata4:
      result = read_encoded_data<lsda_encoding::sdata4>(p_data);
      break;
    case lsda_encoding::sdata8:
      result = read_encoded_data<lsda_encoding::sdata8>(p_data);
      break;
    case lsda_encoding::udata8:
      result = read_encoded_data<lsda_encoding::udata8>(p_data);
      break;
    case lsda_encoding::sleb128:
      result = read_encoded_data<lsda_encoding::sleb128>(p_data);
      break;
    default:
      std::terminate();
      break;
  }

  // Handle indirection GCC extension
  if (static_cast<bool>(p_encoding & 0x80)) {
    // NOLINTNEXTLINE(performance-no-int-to-ptr)
    result = *reinterpret_cast<std::uintptr_t const*>(result);
  }

  return result;
}

/**
 * @brief Loads the captured registers and jumps to the landing pad in PC
 *
 * Loads R0 and R1 (the exception object and the handler's filter), R4 to R11,
 * SP and, with an FPU, D8 to D15. LR and R12 are not loaded: a landing pad is
 * only entered from a call site, where neither is preserved, so nothing reads
 * them.
 */
[[gnu::naked]] [[noreturn]] inline void restore_cpu_core(cortex_m_cpu&)
{
  // ARM calling conventions states that arguments are passed into R0-R3.
  // The single reference parameter p_cpu_core is in R0.
  asm volatile(
#if defined(__ARM_FP)
    // R2 points to `cortex_m_cpu::r4`, past d8_to_d15 and R0-R3
    "add      r2, r0, #80\n"
    // Load D8 to D15 from `cortex_m_cpu::d8_to_d15`, the first member. R0 now
    // points to `cortex_m_cpu::r0`.
    "vldmia   r0!, {d8-d15}\n"
#else
    // R2 points to `cortex_m_cpu::r4`, past R0-R3
    "add      r2, r0, #16\n"
#endif
    // Load R4 to R11 from `cortex_m_cpu`
    "ldmia.w  r2, {r4, r5, r6, r7, r8, r9, r10, r11}\n"
    // Load R0 and R1 with the exception object's address and the filter
    // number. R0 is both the base and loaded, which is allowed without
    // write-back.
    "ldmia    r0, {r0, r1}\n"
    // SP cannot be in an LDM list, so it is loaded on its own, 9 words past R4
    "ldr      sp, [r2, #36]\n"
    // Load PC, 11 words past R4, which jumps to the landing pad
    "ldr      pc, [r2, #44]\n"
    "");
}

#if defined(__ARM_FP)
static_assert(offsetof(cortex_m_cpu, r4) == 80);
#else
static_assert(offsetof(cortex_m_cpu, r4) == 16);
#endif
static_assert((offsetof(cortex_m_cpu, sp) - offsetof(cortex_m_cpu, r4)) == 36);
static_assert((offsetof(cortex_m_cpu, pc) - offsetof(cortex_m_cpu, r4)) == 44);

inline void skip_dwarf_info(std::uint8_t const** p_lsda)
{
  auto const* lsda = *p_lsda;
  auto const format = lsda_encoding{ *(lsda++) };
  if (format != lsda_encoding::omit) {
    // Ignore this because we don't need it for unwinding.
    read_encoded_data(&lsda, format);
  }
  *p_lsda = lsda;
}

struct lsda_header_info
{
  std::uint8_t const* call_site_end = nullptr;
  /// If this pointer is behind the call_site end, then there is no type table
  /// available.
  std::uint8_t const* type_table_end = nullptr;
  lsda_encoding type_table_encoding;
  lsda_encoding call_site_encoding;
};

inline lsda_header_info parse_header(std::uint8_t const** p_lsda)
{
  lsda_header_info info{};

  skip_dwarf_info(p_lsda);

  // Capture type table end. Will be before call_site_end if it did not exist
  auto const* lsda = *p_lsda;
  info.type_table_encoding = lsda_encoding{ *(lsda++) };
  if (info.type_table_encoding != lsda_encoding::omit) {
    auto const offset = read_uleb128(&lsda);
    info.type_table_end = lsda + offset;
  } else {
    info.type_table_end = lsda;
  }

  info.call_site_encoding = lsda_encoding{ *(lsda++) };
  auto const offset = read_uleb128(&lsda);
  info.call_site_end = lsda + offset;

  *p_lsda = lsda;

  return info;
}

inline auto const* to_lsda(exception_control_block& p_exception_object)
{
  return reinterpret_cast<std::uint8_t const*>(
    index_entry_t::lsda_data(p_exception_object.cache.personality));
}

inline auto calculate_relative_pc(exception_control_block& p_exception_object)
{
  return p_exception_object.cache.relative_address() & ~1;
}

struct call_site_info
{
  std::uint32_t landing_pad = 0;
  std::uint32_t action = 0;
  bool unwind = false;
};

template<lsda_encoding encoding>
inline call_site_info parse_call_site(std::uint8_t const** p_lsda,
                                      std::uint32_t p_rel_pc,
                                      std::uint8_t const* p_call_site_end)
{
  call_site_info info;

  do {
    auto start = read_encoded_data<encoding>(p_lsda);
    auto length = read_encoded_data<encoding>(p_lsda);
    info.landing_pad = read_encoded_data<encoding>(p_lsda);
    info.action = read_encoded_data<encoding>(p_lsda);

    if (start <= p_rel_pc && p_rel_pc <= start + length) {
      if (info.landing_pad == 0) {
        info.unwind = true;
      }
      break;
    }
  } while (*p_lsda < p_call_site_end);

  return info;
}

inline call_site_info parse_uleb128_call_site(
  std::uint8_t const* p_lsda,
  std::uint32_t p_rel_pc,
  std::uint8_t const* p_call_site_end)
{
  call_site_info info;

  do {
    auto const values = multi_read_uleb128<4>(p_lsda);
    auto const& start = values.data[0];
    auto const& length = values.data[1];
    auto const& landing_pad = values.data[2];
    auto const& action = values.data[3];
    if (start <= p_rel_pc && p_rel_pc <= start + length) {
      if (landing_pad == 0) {
        info.unwind = true;
      } else {
        info.landing_pad = landing_pad;
        info.action = action;
      }
      break;
    }
    p_lsda = values.last_read;
  } while (p_lsda < p_call_site_end);

  return info;
}

class action_decoder
{
public:
  // NOLINTBEGIN(bugprone-easily-swappable-parameters)
  action_decoder(std::uint8_t const* p_type_table_end,
                 std::uint8_t const* p_end_of_callsite,
                 std::uint32_t p_action)
    // NOLINTEND(bugprone-easily-swappable-parameters)
    : m_type_table_end(p_type_table_end)
    , m_action_position(p_end_of_callsite + (p_action - 1))
  {
  }

  static std::type_info const* catch_all()
  {
    return reinterpret_cast<std::type_info const*>(0xFFFF'FFFF);
  }

  std::type_info const* get_current_type_info_from_filter()
  {
    auto const* type_table = as<std::uintptr_t const*>(m_type_table_end);

    // Each entry is pc-relative, whatever the LSDA's type table encoding
    // says. Compilers emit the entries as R_ARM_TARGET2 relocations, and the
    // linker picks their form, so the encoding byte doesn't describe them:
    // GCC writes 0x10 (pcrel) and Clang writes 0x00 (absptr) for the same
    // entries. libexcept's link flags pass --target2=rel to the linker, which
    // makes them pc-relative.
    auto const* current_type = &type_table[-m_filter];

    if (*current_type == nullptr) {
      return catch_all();
    }

    // NOLINTNEXTLINE(performance-no-int-to-ptr)
    return reinterpret_cast<std::type_info const*>(
      type_table_entry_address(current_type));
  }

  [[nodiscard]] std::type_info const* get_next_catch_type()
  {
    if (m_action_position == nullptr) {
      return nullptr;
    }

    do {
      m_filter = read_sleb128(&m_action_position);
      auto const previous_next_offset_position = m_action_position;
      auto const next_action_offset = read_sleb128(&m_action_position);

      if (next_action_offset == 0) {
        m_action_position = nullptr;
      } else {
        m_action_position = previous_next_offset_position + next_action_offset;
      }
      // Negative numbers are for the deprecated `throws()` specifier that we do
      // not support. We throw those away and continue looking through the
      // action table.
    } while (m_filter < 0);

    if (m_filter == 0) {
      return catch_all();
    }

    return get_current_type_info_from_filter();
  }

  [[nodiscard]] constexpr auto filter() const
  {
    return m_filter;
  }

private:
  std::uint8_t const* m_type_table_end = nullptr;
  std::uint8_t const* m_action_position = nullptr;
  std::int32_t m_filter = 0;
};

inline void enter_function(exception_control_block& p_exception_object)
{
  auto const* lsda = to_lsda(p_exception_object);
  auto info = parse_header(&lsda);
  auto const rel_pc = calculate_relative_pc(p_exception_object);

  call_site_info site_info{};

  switch (info.call_site_encoding) {
    case lsda_encoding::uleb128: {
      site_info = parse_uleb128_call_site(lsda, rel_pc, info.call_site_end);
      break;
    }
    case lsda_encoding::udata2: {
      site_info = parse_call_site<lsda_encoding::udata2>(
        &lsda, rel_pc, info.call_site_end);
      break;
    }
    case lsda_encoding::udata4: {
      site_info = parse_call_site<lsda_encoding::udata4>(
        &lsda, rel_pc, info.call_site_end);
      break;
    }
    case lsda_encoding::udata8: {
      site_info = parse_call_site<lsda_encoding::udata8>(
        &lsda, rel_pc, info.call_site_end);
      break;
    }
    case lsda_encoding::sdata2: {
      site_info = parse_call_site<lsda_encoding::sdata2>(
        &lsda, rel_pc, info.call_site_end);
      break;
    }
    case lsda_encoding::sdata4: {
      site_info = parse_call_site<lsda_encoding::sdata4>(
        &lsda, rel_pc, info.call_site_end);
      break;
    }
    case lsda_encoding::sdata8: {
      site_info = parse_call_site<lsda_encoding::sdata8>(
        &lsda, rel_pc, info.call_site_end);
      break;
    }
    case lsda_encoding::sleb128: {
      site_info = parse_call_site<lsda_encoding::sleb128>(
        &lsda, rel_pc, info.call_site_end);
      break;
    }
    default: {
      std::terminate();
    }
  }

  if (site_info.unwind) {
    p_exception_object.cache.state(runtime_state::unwind_frame);
    return;
  }

  auto& cpu = p_exception_object.cpu;
  auto* entry_ptr = p_exception_object.cache.entry_ptr;

  // This occurs when a frame has destructors that need cleaning up but no
  // try/catch blocks resulting in there being no action table or type table. In
  // such a case, then the scope found should be entered immediately!
  if (info.type_table_end < info.call_site_end) {
    // LSB must be set to 1 to jump to an address
    auto const final_destination =
      (entry_ptr->function() + site_info.landing_pad) | 0b1;

    // Set PC to the cleanup destination
    cpu.pc = final_destination;

    // Install CPU state
    restore_cpu_core(cpu);
  }

  action_decoder a_decoder(
    info.type_table_end, info.call_site_end, site_info.action);

  for (auto const* catch_type = a_decoder.get_next_catch_type();
       catch_type != nullptr;
       catch_type = a_decoder.get_next_catch_type()) {

    for (auto const& type_entry : p_exception_object.type_info) {
      if (type_entry.type_info == catch_type) {
        p_exception_object.choosen_type_offset = type_entry.offset;
        // ====== Prepare to Install context!! =====
        cpu[0] = &p_exception_object;
        cpu[1] = a_decoder.filter();

        // LSB must be set to 1 to jump to an address
        auto const final_destination =
          (entry_ptr->function() + site_info.landing_pad) | 0b1;

        // Set PC to the cleanup destination
        cpu.pc = final_destination;

        // Install CPU state
        restore_cpu_core(cpu);
      }
    }
  }
}

enum class pop_lr : std::uint8_t
{
  skip = 0,
  do_it = 1,
};

template<size_t PopCount, pop_lr PopLinkRegister = pop_lr::skip>
[[nodiscard("You MUST set the unwind function's stack pointer to this "
            "value after executing it!")]]
inline std::uintptr_t const* pop_register_range(std::uintptr_t const* sp_ptr,
                                                cortex_m_cpu& p_cpu)
{
  // We pull these pointers out in order to access them incrementally, which
  // will give the hint to the compiler to convert them into a sequence of
  // immediate load and stores.
  auto* r4_pointer = &p_cpu.r4.data;

  static_assert(PopCount <= 7, "Pop Count cannot be above 7");

  // NOTE: A for loop has the same cycle count, and is more compact

  if constexpr (PopCount == 0) {
    *r4_pointer = *sp_ptr;
  } else {
    for (std::size_t i = 0; i < PopCount + 1; i++) {
      r4_pointer[i] = sp_ptr[i];
    }
  }

  if constexpr (PopLinkRegister == pop_lr::do_it) {
    p_cpu.lr = sp_ptr[PopCount + 1];
  }

  return sp_ptr + PopCount + 1 + unsigned{ PopLinkRegister == pop_lr::do_it };
}

#if defined(__ARM_FP)
/**
 * @brief Pops consecutive double-precision registers off the virtual stack
 *
 * Each register is two words, lowest-numbered register at the lowest address.
 * Only d8 to d15 are kept, the registers a callee must preserve. d0 to d7 are
 * not preserved across a call, and Cortex-M floating-point units have no d16
 * to d31, so their words are skipped.
 *
 * @param p_sp - the virtual stack pointer
 * @param p_first - the number of the first register
 * @param p_count - the number of registers
 * @param p_cpu - receives d8 to d15
 * @return std::uintptr_t const* - the virtual stack pointer past the registers
 */
inline std::uintptr_t const* pop_vfp_registers(std::uintptr_t const* p_sp,
                                               std::uint32_t p_first,
                                               std::uint32_t p_count,
                                               cortex_m_cpu& p_cpu)
{
  for (std::uint32_t index = 0; index < p_count; index++) {
    auto const number = p_first + index;
    if ((number >= 8) and (number <= 15)) {
      auto const word = 2 * (number - 8);
      p_cpu.d8_to_d15[word] = p_sp[2 * index];
      p_cpu.d8_to_d15[word + 1] = p_sp[(2 * index) + 1];
    }
  }
  return p_sp + (2 * p_count);
}
#endif

void unwind_frame(instructions_t const& p_instructions, cortex_m_cpu& p_cpu)
{
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-label-as-value"
#endif
  // The code that runs each unwind instruction. opcode_handler maps each
  // opcode to one of these, and handler_label holds where its code starts.
  // The VFP handlers are last, since only builds with an FPU have their code.
  enum class handler : std::uint8_t
  {
    vsp_add,
    vsp_subtract,
    refuse_unwind_or_pop,
    pop_under_mask,
    assign_to_vsp_to_reg_nnnn,
    reserved_or_spare_thus_terminate,
    pop_off_stack_r4_to_r4,
    pop_off_stack_r4_to_r5,
    pop_off_stack_r4_to_r6,
    pop_off_stack_r4_to_r7,
    pop_off_stack_r4_to_r8,
    pop_off_stack_r4_to_r9,
    pop_off_stack_r4_to_r10,
    pop_off_stack_r4_to_r11,
    pop_off_stack_r4_to_r4_and_lr,
    pop_off_stack_r4_to_r5_and_lr,
    pop_off_stack_r4_to_r6_and_lr,
    pop_off_stack_r4_to_r7_and_lr,
    pop_off_stack_r4_to_r8_and_lr,
    pop_off_stack_r4_to_r9_and_lr,
    pop_off_stack_r4_to_r10_and_lr,
    pop_off_stack_r4_to_r11_and_lr,
    finish_unwind,
    pop_integer_registers_under_mask_r3_r2_r1_r0,
    subtract_vsp_using_uleb128,
    skip_authentication_code,
    use_vsp_as_authentication_modifier,
    pop_vfp_registers_saved_by_fstmfdx,
    pop_vfp_d8_and_up_saved_by_fstmfdx,
    pop_vfp_d16_and_up_saved_by_vpush,
    pop_vfp_registers_saved_by_vpush,
    pop_vfp_d8_and_up_saved_by_vpush,
  };

  // The handler of each opcode. One byte per opcode, rather than the address of
  // its code, keeps this table to 256 B. Its section puts it in RAM, which
  // reads without the flash's wait states. The startup code copies it there.
  [[gnu::section(".data.except_opcode_handler")]] static constexpr std::array<
    handler,
    256> opcode_handler{
    handler::vsp_add,  // [0]
    handler::vsp_add,  // [1]
    handler::vsp_add,  // [2]
    handler::vsp_add,  // [3]
    handler::vsp_add,  // [4]
    handler::vsp_add,  // [5]
    handler::vsp_add,  // [6]
    handler::vsp_add,  // [7]
    handler::vsp_add,  // [8]
    handler::vsp_add,  // [9]
    handler::vsp_add,  // [10]
    handler::vsp_add,  // [11]
    handler::vsp_add,  // [12]
    handler::vsp_add,  // [13]
    handler::vsp_add,  // [14]
    handler::vsp_add,  // [15]
    handler::vsp_add,  // [16]
    handler::vsp_add,  // [17]
    handler::vsp_add,  // [18]
    handler::vsp_add,  // [19]
    handler::vsp_add,  // [20]
    handler::vsp_add,  // [21]
    handler::vsp_add,  // [22]
    handler::vsp_add,  // [23]
    handler::vsp_add,  // [24]
    handler::vsp_add,  // [25]
    handler::vsp_add,  // [26]
    handler::vsp_add,  // [27]
    handler::vsp_add,  // [28]
    handler::vsp_add,  // [29]
    handler::vsp_add,  // [30]
    handler::vsp_add,  // [31]
    handler::vsp_add,  // [32]
    handler::vsp_add,  // [33]
    handler::vsp_add,  // [34]
    handler::vsp_add,  // [35]
    handler::vsp_add,  // [36]
    handler::vsp_add,  // [37]
    handler::vsp_add,  // [38]
    handler::vsp_add,  // [39]
    handler::vsp_add,  // [40]
    handler::vsp_add,  // [41]
    handler::vsp_add,  // [42]
    handler::vsp_add,  // [43]
    handler::vsp_add,  // [44]
    handler::vsp_add,  // [45]
    handler::vsp_add,  // [46]
    handler::vsp_add,  // [47]
    handler::vsp_add,  // [48]
    handler::vsp_add,  // [49]
    handler::vsp_add,  // [50]
    handler::vsp_add,  // [51]
    handler::vsp_add,  // [52]
    handler::vsp_add,  // [53]
    handler::vsp_add,  // [54]
    handler::vsp_add,  // [55]
    handler::vsp_add,  // [56]
    handler::vsp_add,  // [57]
    handler::vsp_add,  // [58]
    handler::vsp_add,  // [59]
    handler::vsp_add,  // [60]
    handler::vsp_add,  // [61]
    handler::vsp_add,  // [62]
    handler::vsp_add,  // [63]

    handler::vsp_subtract,  // [64]
    handler::vsp_subtract,  // [65]
    handler::vsp_subtract,  // [66]
    handler::vsp_subtract,  // [67]
    handler::vsp_subtract,  // [68]
    handler::vsp_subtract,  // [69]
    handler::vsp_subtract,  // [70]
    handler::vsp_subtract,  // [71]
    handler::vsp_subtract,  // [72]
    handler::vsp_subtract,  // [73]
    handler::vsp_subtract,  // [74]
    handler::vsp_subtract,  // [75]
    handler::vsp_subtract,  // [76]
    handler::vsp_subtract,  // [77]
    handler::vsp_subtract,  // [78]
    handler::vsp_subtract,  // [79]
    handler::vsp_subtract,  // [80]
    handler::vsp_subtract,  // [81]
    handler::vsp_subtract,  // [82]
    handler::vsp_subtract,  // [83]
    handler::vsp_subtract,  // [84]
    handler::vsp_subtract,  // [85]
    handler::vsp_subtract,  // [86]
    handler::vsp_subtract,  // [87]
    handler::vsp_subtract,  // [88]
    handler::vsp_subtract,  // [89]
    handler::vsp_subtract,  // [90]
    handler::vsp_subtract,  // [91]
    handler::vsp_subtract,  // [92]
    handler::vsp_subtract,  // [93]
    handler::vsp_subtract,  // [94]
    handler::vsp_subtract,  // [95]
    handler::vsp_subtract,  // [96]
    handler::vsp_subtract,  // [97]
    handler::vsp_subtract,  // [98]
    handler::vsp_subtract,  // [99]
    handler::vsp_subtract,  // [100]
    handler::vsp_subtract,  // [101]
    handler::vsp_subtract,  // [102]
    handler::vsp_subtract,  // [103]
    handler::vsp_subtract,  // [104]
    handler::vsp_subtract,  // [105]
    handler::vsp_subtract,  // [106]
    handler::vsp_subtract,  // [107]
    handler::vsp_subtract,  // [108]
    handler::vsp_subtract,  // [109]
    handler::vsp_subtract,  // [110]
    handler::vsp_subtract,  // [111]
    handler::vsp_subtract,  // [112]
    handler::vsp_subtract,  // [113]
    handler::vsp_subtract,  // [114]
    handler::vsp_subtract,  // [115]
    handler::vsp_subtract,  // [116]
    handler::vsp_subtract,  // [117]
    handler::vsp_subtract,  // [118]
    handler::vsp_subtract,  // [119]
    handler::vsp_subtract,  // [120]
    handler::vsp_subtract,  // [121]
    handler::vsp_subtract,  // [122]
    handler::vsp_subtract,  // [123]
    handler::vsp_subtract,  // [124]
    handler::vsp_subtract,  // [125]
    handler::vsp_subtract,  // [126]
    handler::vsp_subtract,  // [127]

    // 10000000
    handler::refuse_unwind_or_pop,  // [0b1000'0000 = 128]

    // 1000iiii ...
    handler::pop_under_mask,  // [0b1000'0001 = 129]
    handler::pop_under_mask,  // [0b1000'0010 = 130]
    handler::pop_under_mask,  // [0b1000'0011 = 131]
    handler::pop_under_mask,  // [0b1000'0100 = 132]
    handler::pop_under_mask,  // [0b1000'0101 = 133]
    handler::pop_under_mask,  // [0b1000'0110 = 134]
    handler::pop_under_mask,  // [0b1000'0111 = 135]
    handler::pop_under_mask,  // [0b1000'1000 = 136]
    handler::pop_under_mask,  // [0b1000'1001 = 137]
    handler::pop_under_mask,  // [0b1000'1010 = 138]
    handler::pop_under_mask,  // [0b1000'1011 = 139]
    handler::pop_under_mask,  // [0b1000'1100 = 140]
    handler::pop_under_mask,  // [0b1000'1101 = 141]
    handler::pop_under_mask,  // [0b1000'1110 = 142]
    handler::pop_under_mask,  // [0b1000'1111 = 143] (128 + 15)

    // 1001nnnn
    // NOTE: Consider split up assignments to make them faster. We can remove
    // the need to actually compute the register and then assign it to vsp when
    // the register number is encoded in the instruction. This would add more
    // space cost though. It is an option. But this particular instruction
    // should be very rare and typically never used in almost any code so making
    // this faster is not a priority. Only do this if there is a client need for
    // such a feature.
    handler::assign_to_vsp_to_reg_nnnn,  // [0b1001'0000 = 144]
    handler::assign_to_vsp_to_reg_nnnn,  // [0b1001'0001 = 145]
    handler::assign_to_vsp_to_reg_nnnn,  // [0b1001'0010 = 146]
    handler::assign_to_vsp_to_reg_nnnn,  // [0b1001'0011 = 147]
    handler::assign_to_vsp_to_reg_nnnn,  // [0b1001'0100 = 148]
    handler::assign_to_vsp_to_reg_nnnn,  // [0b1001'0101 = 149]
    handler::assign_to_vsp_to_reg_nnnn,  // [0b1001'0110 = 150]
    handler::assign_to_vsp_to_reg_nnnn,  // [0b1001'0111 = 151]
    handler::assign_to_vsp_to_reg_nnnn,  // [0b1001'1000 = 152]
    handler::assign_to_vsp_to_reg_nnnn,  // [0b1001'1001 = 153]
    handler::assign_to_vsp_to_reg_nnnn,  // [0b1001'1010 = 154]
    handler::assign_to_vsp_to_reg_nnnn,  // [0b1001'1011 = 155]
    handler::assign_to_vsp_to_reg_nnnn,  // [0b1001'1100 = 156]
    // Reserved as prefix for Arm register to register moves
    handler::reserved_or_spare_thus_terminate,  // [0b1001'1101 = 157]
    // Reserved as prefix for Intel Wireless MMX register to register moves
    handler::assign_to_vsp_to_reg_nnnn,         // [0b1001'1110 = 158]
    handler::reserved_or_spare_thus_terminate,  // [0b1001'1111 = 159 reg 15
                                                // reserved]

    // 10100nnn
    handler::pop_off_stack_r4_to_r4,   // 0b10100'000 [160]
    handler::pop_off_stack_r4_to_r5,   // 0b10100'001 [161]
    handler::pop_off_stack_r4_to_r6,   // 0b10100'010 [162]
    handler::pop_off_stack_r4_to_r7,   // 0b10100'011 [163]
    handler::pop_off_stack_r4_to_r8,   // 0b10100'100 [164]
    handler::pop_off_stack_r4_to_r9,   // 0b10100'101 [165]
    handler::pop_off_stack_r4_to_r10,  // 0b10100'110 [166]
    handler::pop_off_stack_r4_to_r11,  // 0b10100'111 [167]

    // 10101nnn
    handler::pop_off_stack_r4_to_r4_and_lr,   // 0b10101'000 [168]
    handler::pop_off_stack_r4_to_r5_and_lr,   // 0b10101'001 [169]
    handler::pop_off_stack_r4_to_r6_and_lr,   // 0b10101'010 [170]
    handler::pop_off_stack_r4_to_r7_and_lr,   // 0b10101'011 [171]
    handler::pop_off_stack_r4_to_r8_and_lr,   // 0b10101'100 [172]
    handler::pop_off_stack_r4_to_r9_and_lr,   // 0b10101'101 [173]
    handler::pop_off_stack_r4_to_r10_and_lr,  // 0b10101'110 [174]
    handler::pop_off_stack_r4_to_r11_and_lr,  // 0b10101'111 [175]

    // Finish (0xB0)
    handler::finish_unwind,  // 10110000 [176]

    // Spare (refuse unwind)
    handler::pop_integer_registers_under_mask_r3_r2_r1_r0,  // 10110001 [177]

    // Subtract VSP using uleb128
    handler::subtract_vsp_using_uleb128,  // 10110010 [178]

#if defined(__ARM_FP)
    // Pop VFP double-precision registers
    handler::pop_vfp_registers_saved_by_fstmfdx,  // 10110011 [179]
#else
    handler::reserved_or_spare_thus_terminate,  // 10110011 [179]
#endif

    // Pop Return Address Authentication Code pseudo-register. The code is one
    // word, and the runtime doesn't authenticate return addresses, so this
    // skips the word, the same as `vsp = vsp + 4`.
    handler::skip_authentication_code,  // 10110100 [180]

    // Use current vsp as modifier in Return Address Authentication. The
    // runtime doesn't authenticate return addresses, so nothing to do.
    handler::use_vsp_as_authentication_modifier,  // 10110101 [181]

    // Spare (was Pop FPA) 1011011n
    handler::reserved_or_spare_thus_terminate,  // 10110110 [182]
    handler::reserved_or_spare_thus_terminate,  // 10110111 [183]

#if defined(__ARM_FP)
    // Pop VFP double-precision registers D[8]-D[8+nnn] saved 10111nnn
    handler::pop_vfp_d8_and_up_saved_by_fstmfdx,  // 10111'000 [184]
    handler::pop_vfp_d8_and_up_saved_by_fstmfdx,  // 10111'001 [185]
    handler::pop_vfp_d8_and_up_saved_by_fstmfdx,  // 10111'010 [186]
    handler::pop_vfp_d8_and_up_saved_by_fstmfdx,  // 10111'011 [187]
    handler::pop_vfp_d8_and_up_saved_by_fstmfdx,  // 10111'100 [188]
    handler::pop_vfp_d8_and_up_saved_by_fstmfdx,  // 10111'101 [189]
    handler::pop_vfp_d8_and_up_saved_by_fstmfdx,  // 10111'110 [190]
    handler::pop_vfp_d8_and_up_saved_by_fstmfdx,  // 10111'111 [191]
#else
    handler::reserved_or_spare_thus_terminate,  // 10111'000 [184]
    handler::reserved_or_spare_thus_terminate,  // 10111'001 [185]
    handler::reserved_or_spare_thus_terminate,  // 10111'010 [186]
    handler::reserved_or_spare_thus_terminate,  // 10111'011 [187]
    handler::reserved_or_spare_thus_terminate,  // 10111'100 [188]
    handler::reserved_or_spare_thus_terminate,  // 10111'101 [189]
    handler::reserved_or_spare_thus_terminate,  // 10111'110 [190]
    handler::reserved_or_spare_thus_terminate,  // 10111'111 [191]
#endif

    // Intel Wireless MMX pop wR[10]-wR[10+nnn] 11000nnn
    // NOTE: We will probably never support these. No modern ARM device is still
    // using the Intel MMX registers. We will only consider adding support for
    // this if a user/client/developer specifically requests it and has a dire
    // need for it.
    handler::reserved_or_spare_thus_terminate,  // 11000'000 [192]
    handler::reserved_or_spare_thus_terminate,  // 11000'001 [193]
    handler::reserved_or_spare_thus_terminate,  // 11000'010 [194]
    handler::reserved_or_spare_thus_terminate,  // 11000'011 [195]
    handler::reserved_or_spare_thus_terminate,  // 11000'100 [196]
    handler::reserved_or_spare_thus_terminate,  // 11000'101 [197]

    // Intel Wireless MMX pop wR[ssss]-wR[ssss+cccc]
    // See NOTE in above section...
    handler::reserved_or_spare_thus_terminate,  // 11000'110 [198]

    // Spare (11000111)
    handler::reserved_or_spare_thus_terminate,  // 11000'111 [199]

#if defined(__ARM_FP)
    // Pop VFP double precision registers D[ssss]-D[ssss+cccc] saved (as if) by
    // VPUSH (11001000)
    handler::pop_vfp_d16_and_up_saved_by_vpush,  // 11001000 [200]
#else
    handler::reserved_or_spare_thus_terminate,  // 11001000 [200]
#endif

#if defined(__ARM_FP)
    // Pop VFP double precision registers D[ssss]-D[ssss+cccc] saved (as if) by
    // VPUSH (11001001)
    handler::pop_vfp_registers_saved_by_vpush,  // 11001001 [201]
#else
    handler::reserved_or_spare_thus_terminate,  // 11001001 [201]
#endif

    // Spare (yyy != 000, 001) 11001yyy
    handler::reserved_or_spare_thus_terminate,  // 11001'010 [202]
    handler::reserved_or_spare_thus_terminate,  // 11001'011 [203]
    handler::reserved_or_spare_thus_terminate,  // 11001'100 [204]
    handler::reserved_or_spare_thus_terminate,  // 11001'101 [205]
    handler::reserved_or_spare_thus_terminate,  // 11001'110 [206]
    handler::reserved_or_spare_thus_terminate,  // 11001'111 [207]

#if defined(__ARM_FP)
    // Pop VFP double-precision registers D[8]-D[8+nnn] saved by VPUSH 11010nnn
    handler::pop_vfp_d8_and_up_saved_by_vpush,  // 11010'000 [208]
    handler::pop_vfp_d8_and_up_saved_by_vpush,  // 11010'001 [209]
    handler::pop_vfp_d8_and_up_saved_by_vpush,  // 11010'010 [210]
    handler::pop_vfp_d8_and_up_saved_by_vpush,  // 11010'011 [211]
    handler::pop_vfp_d8_and_up_saved_by_vpush,  // 11010'100 [212]
    handler::pop_vfp_d8_and_up_saved_by_vpush,  // 11010'101 [213]
    handler::pop_vfp_d8_and_up_saved_by_vpush,  // 11010'110 [214]
    handler::pop_vfp_d8_and_up_saved_by_vpush,  // 11010'111 [215]
#else
    handler::reserved_or_spare_thus_terminate,  // 11010'000 [208]
    handler::reserved_or_spare_thus_terminate,  // 11010'001 [209]
    handler::reserved_or_spare_thus_terminate,  // 11010'010 [210]
    handler::reserved_or_spare_thus_terminate,  // 11010'011 [211]
    handler::reserved_or_spare_thus_terminate,  // 11010'100 [212]
    handler::reserved_or_spare_thus_terminate,  // 11010'101 [213]
    handler::reserved_or_spare_thus_terminate,  // 11010'110 [214]
    handler::reserved_or_spare_thus_terminate,  // 11010'111 [215]
#endif

    // Spare (xxx != 000, 001, 010) 11xxxyyy

    handler::reserved_or_spare_thus_terminate,  // 11011'000 [216]
    handler::reserved_or_spare_thus_terminate,  // 11011'001 []
    handler::reserved_or_spare_thus_terminate,  // 11011'010 []
    handler::reserved_or_spare_thus_terminate,  // 11011'011 []
    handler::reserved_or_spare_thus_terminate,  // 11011'100 []
    handler::reserved_or_spare_thus_terminate,  // 11011'101 []
    handler::reserved_or_spare_thus_terminate,  // 11011'110 []
    handler::reserved_or_spare_thus_terminate,  // 11011'111 []
    handler::reserved_or_spare_thus_terminate,  // 11011'000 []
    handler::reserved_or_spare_thus_terminate,  // 11011'001 []
    handler::reserved_or_spare_thus_terminate,  // 11011'010 []
    handler::reserved_or_spare_thus_terminate,  // 11011'011 []
    handler::reserved_or_spare_thus_terminate,  // 11011'100 []
    handler::reserved_or_spare_thus_terminate,  // 11011'101 []
    handler::reserved_or_spare_thus_terminate,  // 11011'110 []
    handler::reserved_or_spare_thus_terminate,  // 11011'111 [231]
    handler::reserved_or_spare_thus_terminate,  // 11011'000 []
    handler::reserved_or_spare_thus_terminate,  // 11011'001 []
    handler::reserved_or_spare_thus_terminate,  // 11011'010 []
    handler::reserved_or_spare_thus_terminate,  // 11011'011 []
    handler::reserved_or_spare_thus_terminate,  // 11011'100 []
    handler::reserved_or_spare_thus_terminate,  // 11011'101 []
    handler::reserved_or_spare_thus_terminate,  // 11011'110 []
    handler::reserved_or_spare_thus_terminate,  // 11011'111 []
    handler::reserved_or_spare_thus_terminate,  // 11011'000 []
    handler::reserved_or_spare_thus_terminate,  // 11011'001 []
    handler::reserved_or_spare_thus_terminate,  // 11011'010 []
    handler::reserved_or_spare_thus_terminate,  // 11011'011 []
    handler::reserved_or_spare_thus_terminate,  // 11011'100 []
    handler::reserved_or_spare_thus_terminate,  // 11011'101 []
    handler::reserved_or_spare_thus_terminate,  // 11011'110 []
    handler::reserved_or_spare_thus_terminate,  // 11011'111 [247]

    handler::reserved_or_spare_thus_terminate,  // 11011'000 [248]
    handler::reserved_or_spare_thus_terminate,  // 11011'001 []
    handler::reserved_or_spare_thus_terminate,  // 11011'010 []
    handler::reserved_or_spare_thus_terminate,  // 11011'011 []
    handler::reserved_or_spare_thus_terminate,  // 11011'100 []
    handler::reserved_or_spare_thus_terminate,  // 11011'101 []
    handler::reserved_or_spare_thus_terminate,  // 11011'110 []
    handler::reserved_or_spare_thus_terminate,  // 11111'111 [255]
  };

  // Where each handler's code starts, in the order of `handler`. In RAM, like
  // opcode_handler.
  [[gnu::section(
    ".data.except_handler_label")]] static constexpr std::array handler_label{
    &&vsp_add,
    &&vsp_subtract,
    &&refuse_unwind_or_pop,
    &&pop_under_mask,
    &&assign_to_vsp_to_reg_nnnn,
    &&reserved_or_spare_thus_terminate,
    &&pop_off_stack_r4_to_r4,
    &&pop_off_stack_r4_to_r5,
    &&pop_off_stack_r4_to_r6,
    &&pop_off_stack_r4_to_r7,
    &&pop_off_stack_r4_to_r8,
    &&pop_off_stack_r4_to_r9,
    &&pop_off_stack_r4_to_r10,
    &&pop_off_stack_r4_to_r11,
    &&pop_off_stack_r4_to_r4_and_lr,
    &&pop_off_stack_r4_to_r5_and_lr,
    &&pop_off_stack_r4_to_r6_and_lr,
    &&pop_off_stack_r4_to_r7_and_lr,
    &&pop_off_stack_r4_to_r8_and_lr,
    &&pop_off_stack_r4_to_r9_and_lr,
    &&pop_off_stack_r4_to_r10_and_lr,
    &&pop_off_stack_r4_to_r11_and_lr,
    &&finish_unwind,
    &&pop_integer_registers_under_mask_r3_r2_r1_r0,
    &&subtract_vsp_using_uleb128,
    &&skip_authentication_code,
    &&use_vsp_as_authentication_modifier,
#if defined(__ARM_FP)
    &&pop_vfp_registers_saved_by_fstmfdx,
    &&pop_vfp_d8_and_up_saved_by_fstmfdx,
    &&pop_vfp_d16_and_up_saved_by_vpush,
    &&pop_vfp_registers_saved_by_vpush,
    &&pop_vfp_d8_and_up_saved_by_vpush,
#endif
  };
#if defined(__clang__)
#pragma clang diagnostic pop
#endif

  bool move_lr_to_pc = true;
  std::uint32_t u32_storage = 0;
  auto const* instruction_ptr = p_instructions.data.data();
  auto const* sp_ptr = *p_cpu.sp;

  while (true) {
    auto const handler_index =
      static_cast<std::uint8_t>(opcode_handler[*instruction_ptr]);
    auto const* instruction_handler = handler_label[handler_index];
    instruction_ptr++;
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-label-as-value"
#endif
    goto* instruction_handler;
#if defined(__clang__)
#pragma clang diagnostic pop
#endif

  // +=========================================================================+
  // |                                 Finish!                                 |
  // +=========================================================================+
  finish_unwind:
    p_cpu.sp = sp_ptr;
    [[likely]] if (move_lr_to_pc) {
      p_cpu.pc = p_cpu.lr;
    }
    break;

  reserved_or_spare_thus_terminate:
    std::terminate();
    break;

  use_vsp_as_authentication_modifier:
    continue;

  subtract_vsp_using_uleb128:
    static constexpr auto uleb128_offset = 0x204 / sizeof(std::uint32_t);
    sp_ptr += read_uleb128(&instruction_ptr) + uleb128_offset;
    continue;

  pop_integer_registers_under_mask_r3_r2_r1_r0:
    // If the next unwind instruction equals 0, or if the bits from 4 or 7
    // contains any 1s, then its time to terminate
    if (*instruction_ptr == 0b0000'0000 || (*instruction_ptr & 0xF0) != 0) {
      goto reserved_or_spare_thus_terminate;
    }

    u32_storage = *instruction_ptr;

    while (u32_storage) {
      // The first bit corresponds to the R0
      std::uint32_t lsb_bit_position = std::countr_zero(u32_storage);
      // Copy value from the stack, increment stack pointer.
      p_cpu[lsb_bit_position] = *(sp_ptr++);
      // Clear the bit for the lsb_bit_position
      u32_storage = u32_storage & ~(1 << lsb_bit_position);
    }
    instruction_ptr++;
    continue;

  refuse_unwind_or_pop:
    // If the next unwind instruction equals 0, then its time to terminate
    if (*instruction_ptr == 0b0000'0000) {
      goto reserved_or_spare_thus_terminate;
    }

    // *************************************************************************
    //                            !!!! WARNING !!!!
    //
    //     `refuse_unwind_or_pop` MUST BE directly above `pop_under_mask`
    //
    //      refuse_unwind_or_pop ---> [[fallthrough]] --> pop_under_mask
    // *************************************************************************

  pop_under_mask:
    // Because this unwind instruction is meant to be rare, we will use a while
    // loop here rather than unroll this loop. Unless there is some incentive to
    // improve the performance for this instruction.

    // Save the lower 4-bits of the previous instruction and the 8-bits of the
    // current instruction and combine them.
    u32_storage = *(instruction_ptr - 1) & 0xF;
    u32_storage <<= 8;
    u32_storage |= *(instruction_ptr);

    // Bit 0 of the mask is r4, so r15 is bit 11. When r15 is popped, the
    // popped value is the return address, and `lr` must not replace it.
    if ((u32_storage & (1U << (15U - 4U))) != 0U) {
      move_lr_to_pc = false;
    }

    {
      // Remark b of the EHABI's frame unwinding instructions (section 10.3):
      // ======================================================================
      // > ‘Pop’ generally denotes removal from the stack commencing at current
      // > vsp, with subsequent increment of vsp to beyond the removed
      // > quantities. The sole exception to this rule is popping r13, when the
      // > writeback of the loaded value to vsp is delayed until after the
      // > whole instruction has completed. When multiple registers are popped
      // > by a single instruction they are taken as lowest numbered register
      // > at lowest stack address.
      // ======================================================================
      // So r14 and r15 still come from the old vsp, and the popped r13
      // becomes vsp at the end.
      bool const pops_sp = (u32_storage & (1U << (13U - 4U))) != 0U;

      while (u32_storage) {
        // Get the first 1's distance from the right. We add 4 because the
        // mask's first bit represents r4 and increases from there. The first
        // byte, the instruction byte, only contains the registers from 12
        // to 15.
        std::uint32_t lsb_bit_position = std::countr_zero(u32_storage);
        // Clear the bit for the lsb_bit_position
        u32_storage = u32_storage & ~(1 << lsb_bit_position);
        // Copy value from the stack, increment stack pointer.
        p_cpu[lsb_bit_position + 4U] = *(sp_ptr++);
      }

      if (pops_sp) {
        sp_ptr = *p_cpu.sp;
      }
    }

    instruction_ptr++;
    continue;

#if defined(__ARM_FP)
  // +=========================================================================+
  // |                Pop VFP double-precision registers                       |
  // +=========================================================================+
  // FSTMFDX saves one more word than the registers, so those forms skip it.
  // Without a floating-point unit, these instructions can't appear, and their
  // table entries terminate.
  pop_vfp_registers_saved_by_vpush:
    // sssscccc: D[ssss] to D[ssss+cccc]
    sp_ptr = pop_vfp_registers(
      sp_ptr, *instruction_ptr >> 4U, (*instruction_ptr & 0xFU) + 1U, p_cpu);
    instruction_ptr++;
    continue;

  pop_vfp_d16_and_up_saved_by_vpush:
    // sssscccc: D[16+ssss] to D[16+ssss+cccc]
    sp_ptr = pop_vfp_registers(sp_ptr,
                               16U + (*instruction_ptr >> 4U),
                               (*instruction_ptr & 0xFU) + 1U,
                               p_cpu);
    instruction_ptr++;
    continue;

  pop_vfp_d8_and_up_saved_by_vpush:
    // 11010nnn: D[8] to D[8+nnn]
    sp_ptr = pop_vfp_registers(
      sp_ptr, 8U, (*(instruction_ptr - 1U) & 0b111U) + 1U, p_cpu);
    continue;

  pop_vfp_registers_saved_by_fstmfdx:
    // sssscccc: D[ssss] to D[ssss+cccc]
    sp_ptr = pop_vfp_registers(
      sp_ptr, *instruction_ptr >> 4U, (*instruction_ptr & 0xFU) + 1U, p_cpu);
    sp_ptr++;
    instruction_ptr++;
    continue;

  pop_vfp_d8_and_up_saved_by_fstmfdx:
    // 10111nnn: D[8] to D[8+nnn]
    sp_ptr = pop_vfp_registers(
      sp_ptr, 8U, (*(instruction_ptr - 1U) & 0b111U) + 1U, p_cpu);
    sp_ptr++;
    continue;
#endif

  // +=========================================================================+
  // |                            VSP = R[nnnn]                                |
  // +=========================================================================+
  assign_to_vsp_to_reg_nnnn:
    // Get the current instruction and get all lower 4-bits
    u32_storage = *(instruction_ptr - 1U) & 0xF;
    sp_ptr = *p_cpu[u32_storage];
    continue;

  // +=========================================================================+
  // |                     Sequentially Pop Registers + LR                     |
  // +=========================================================================+
  pop_off_stack_r4_to_r11_and_lr:
    sp_ptr = pop_register_range<7, pop_lr::do_it>(sp_ptr, p_cpu);
    continue;
  pop_off_stack_r4_to_r10_and_lr:
    sp_ptr = pop_register_range<6, pop_lr::do_it>(sp_ptr, p_cpu);
    continue;
  pop_off_stack_r4_to_r9_and_lr:
    sp_ptr = pop_register_range<5, pop_lr::do_it>(sp_ptr, p_cpu);
    continue;
  pop_off_stack_r4_to_r8_and_lr:
    sp_ptr = pop_register_range<4, pop_lr::do_it>(sp_ptr, p_cpu);
    continue;
  pop_off_stack_r4_to_r7_and_lr:
    sp_ptr = pop_register_range<3, pop_lr::do_it>(sp_ptr, p_cpu);
    continue;
  pop_off_stack_r4_to_r6_and_lr:
    sp_ptr = pop_register_range<2, pop_lr::do_it>(sp_ptr, p_cpu);
    continue;
  pop_off_stack_r4_to_r5_and_lr:
    sp_ptr = pop_register_range<1, pop_lr::do_it>(sp_ptr, p_cpu);
    continue;
  pop_off_stack_r4_to_r4_and_lr:
    sp_ptr = pop_register_range<0, pop_lr::do_it>(sp_ptr, p_cpu);
    continue;

  // +=========================================================================+
  // |                      Sequentially Pop Registers                         |
  // +=========================================================================+
  pop_off_stack_r4_to_r11:
    sp_ptr = pop_register_range<7>(sp_ptr, p_cpu);
    continue;
  pop_off_stack_r4_to_r10:
    sp_ptr = pop_register_range<6>(sp_ptr, p_cpu);
    continue;
  pop_off_stack_r4_to_r9:
    sp_ptr = pop_register_range<5>(sp_ptr, p_cpu);
    continue;
  pop_off_stack_r4_to_r8:
    sp_ptr = pop_register_range<4>(sp_ptr, p_cpu);
    continue;
  pop_off_stack_r4_to_r7:
    sp_ptr = pop_register_range<3>(sp_ptr, p_cpu);
    continue;
  pop_off_stack_r4_to_r6:
    sp_ptr = pop_register_range<2>(sp_ptr, p_cpu);
    continue;
  pop_off_stack_r4_to_r5:
    sp_ptr = pop_register_range<1>(sp_ptr, p_cpu);
    continue;
  pop_off_stack_r4_to_r4:
    sp_ptr = pop_register_range<0>(sp_ptr, p_cpu);
    continue;

  // +=========================================================================+
  // |                                Add VSP                                  |
  // +=========================================================================+
  // 00xxxxxx: vsp = vsp + (xxxxxx << 2) + 4, in words: xxxxxx + 1. The top
  // two bits are 0, so the opcode is xxxxxx.
  vsp_add:
    sp_ptr = sp_ptr + (*(instruction_ptr - 1U) + 1U);
    continue;

  // 10110100: pops the return address authentication code, which the runtime
  // doesn't check, so it skips the code's one word.
  skip_authentication_code:
    sp_ptr = sp_ptr + 1;
    continue;

  // +=========================================================================+
  // |                                Sub VSP                                  |
  // +=========================================================================+
  // 01xxxxxx: vsp = vsp - (xxxxxx << 2) - 4, in words: xxxxxx + 1
  vsp_subtract:
    sp_ptr = sp_ptr - ((*(instruction_ptr - 1U) & 0b0011'1111U) + 1U);
    continue;
  }
}

consteval instructions_t spare_instruction()
{
  instructions_t spare{};
  // This is the SPARE instruction directly after the FINISH instruction within
  // the ARM EH ABI.
  spare.data[0] = 0b10110001;
  spare.data[1] = 0b00000000;
  return spare;
}

/**
 * @brief Decodes a function's unwind instructions from its exception table
 * entry
 *
 * An entry's instructions are the header's low bytes, then four from each
 * extra word, most significant byte first, and the bytes after the last
 * instruction, up to the end of the last word, are finish. The header holds:
 *
 * - Compact model, personality routine 0 (top byte 0x80): three instructions.
 * - Compact model, routines 1 and 2 (top byte 0x81, 0x82): the extra word
 *   count in bits 23:16, then two instructions.
 * - Generic model (top byte below 0x80): the extra word count in bits 31:24,
 *   then three instructions.
 *
 * Each layout is read out field by field below. instructions_t holds 7
 * instructions. A function with more, or with an unknown personality routine,
 * gets the spare instruction, which terminates, rather than unwinding with
 * some of its instructions missing.
 *
 * @param p_handler_data - the first word of the unwind instructions: the
 * index entry's second word, a compact model entry, or the word after a
 * generic model entry's personality routine address.
 * @return instructions_t - the unwind instructions, ending with finish
 */
[[gnu::always_inline]]
constexpr instructions_t personality_to_unwind_instructions(
  std::uint32_t const* p_handler_data)
{
  constexpr auto personality_index = bit_mask::from<24, 27>();
  constexpr auto index_and_count = bit_mask::from<24, 30>();
  constexpr auto generic_count = bit_mask::from<24, 31>();

  // Every instruction starts out as finish. One object, filled in place and
  // returned once: with several return statements GCC builds the result in a
  // temporary and copies it.
  instructions_t unwind;
  std::uint32_t const header = p_handler_data[0];

  if (bit_extract<index_and_count>(header) == 0) {
    // Nearly every function: compact personality routine 0, or the generic
    // model with no extra words. Both keep three instructions in the header.
    unwind.data[0] = bit_extract<su16::instruction0>(header);
    unwind.data[1] = bit_extract<su16::instruction1>(header);
    unwind.data[2] = bit_extract<su16::instruction2>(header);
  } else if (is_compact_model(header)) {
    // Compact personality routines 1 and 2: two instructions in the header,
    // then the extra words.
    std::uint32_t const first_word = p_handler_data[1];
    auto const length = bit_extract<lu16_32::length>(header);
    if (bit_extract<personality_index>(header) > 2) {
      unwind = spare_instruction();
    } else if (length == 0) {
      unwind.data[0] = bit_extract<lu16_32::instruction0>(header);
      unwind.data[1] = bit_extract<lu16_32::instruction1>(header);
    } else if (length == 1) {
      unwind.data[0] = bit_extract<lu16_32::instruction0>(header);
      unwind.data[1] = bit_extract<lu16_32::instruction1>(header);
      unwind.data[2] = bit_extract<lu16_32::instruction2>(first_word);
      unwind.data[3] = bit_extract<lu16_32::instruction3>(first_word);
      unwind.data[4] = bit_extract<lu16_32::instruction4>(first_word);
      unwind.data[5] = bit_extract<lu16_32::instruction5>(first_word);
    } else {
      // Two or more extra words hold at least ten bytes. The 8th must be
      // finish, or the function has more than 7 instructions.
      std::uint32_t const last_word = p_handler_data[2];
      if (bit_extract<lu16_32::instruction7>(last_word) == arm_ehabi::finish) {
        unwind.data[0] = bit_extract<lu16_32::instruction0>(header);
        unwind.data[1] = bit_extract<lu16_32::instruction1>(header);
        unwind.data[2] = bit_extract<lu16_32::instruction2>(first_word);
        unwind.data[3] = bit_extract<lu16_32::instruction3>(first_word);
        unwind.data[4] = bit_extract<lu16_32::instruction4>(first_word);
        unwind.data[5] = bit_extract<lu16_32::instruction5>(first_word);
        unwind.data[6] = bit_extract<lu16_32::instruction6>(last_word);
      } else {
        unwind = spare_instruction();
      }
    }
  } else {
    // Generic model with extra words: three instructions in the header, then
    // four in the first extra word. A second extra word may only hold
    // padding; otherwise the function has more than 7 instructions.
    std::uint32_t const first_word = p_handler_data[1];
    bool const fits = (bit_extract<generic_count>(header) == 1) or
                      (bit_extract<lu16_32::instruction2>(p_handler_data[2]) ==
                       arm_ehabi::finish);
    if (fits) {
      unwind.data[0] = bit_extract<su16::instruction0>(header);
      unwind.data[1] = bit_extract<su16::instruction1>(header);
      unwind.data[2] = bit_extract<su16::instruction2>(header);
      unwind.data[3] = bit_extract<lu16_32::instruction2>(first_word);
      unwind.data[4] = bit_extract<lu16_32::instruction3>(first_word);
      unwind.data[5] = bit_extract<lu16_32::instruction4>(first_word);
      unwind.data[6] = bit_extract<lu16_32::instruction5>(first_word);
    } else {
      unwind = spare_instruction();
    }
  }
  return unwind;
}

// Compile-time checks of the decode and of where the LSDA starts (#35). The
// entries with 0x01, 0x02 or 0x97 first come from GCC 14.3 and Clang 23 builds
// for the Cortex-M3 and Cortex-M4F.
namespace decode_checks {
constexpr auto f = arm_ehabi::finish;
constexpr std::array<std::uint8_t, 8> spare = { 0xb1, 0x00, f, f, f, f, f, f };

constexpr bool decodes_to(std::array<std::uint32_t, 3> p_words,
                          std::array<std::uint8_t, 8> p_instructions)
{
  return personality_to_unwind_instructions(p_words.data()).data ==
         p_instructions;
}

// Compact model, personality routine 0
static_assert(decodes_to({ 0x800a'afb0 }, { 0x0a, 0xaf, f, f, f, f, f, f }));
// Generic model, no extra words
static_assert(decodes_to({ 0x000a'afb0 }, { 0x0a, 0xaf, f, f, f, f, f, f }));
// Generic model, one extra word, `vsp = r7` first (frame pointer)
static_assert(decodes_to({ 0x0197'4680, 0xf0ab'b0b0 },
                         { 0x97, 0x46, 0x80, 0xf0, 0xab, f, f, f }));
// Generic model, one extra word, `vsp += 8` first (GCC, variadic function)
static_assert(decodes_to({ 0x0101'a8b1, 0x0fb0'b0b0 },
                         { 0x01, 0xa8, 0xb1, 0x0f, f, f, f, f }));
// Generic model, one extra word, `vsp += 12` first (Clang, variadic function)
static_assert(decodes_to({ 0x0102'8408, 0x02b0'b0b0 },
                         { 0x02, 0x84, 0x08, 0x02, f, f, f, f }));
// Generic model, one extra word, `vsp += 8` first (Cortex-M4F, vpush {d8})
static_assert(decodes_to({ 0x0101'c980, 0x8408'b0b0 },
                         { 0x01, 0xc9, 0x80, 0x84, 0x08, f, f, f }));
// Generic model, seven instructions
static_assert(decodes_to({ 0x0101'0203, 0x0405'0607 },
                         { 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, f }));
// Compact model, personality routine 1, one extra word
static_assert(decodes_to({ 0x8101'8408, 0x02b0'b0b0 },
                         { 0x84, 0x08, 0x02, f, f, f, f, f }));
// Compact model, personality routine 2, seven instructions in two extra words
static_assert(decodes_to({ 0x8202'0102, 0x0304'0506, 0x07b0'b0b0 },
                         { 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, f }));
// More than seven instructions terminate instead of unwinding without some
static_assert(decodes_to({ 0x0201'0203, 0x0405'0607, 0x08b0'b0b0 }, spare));
// An unknown personality routine terminates
static_assert(decodes_to({ 0x8300'0000 }, spare));

// The LSDA follows a generic entry's personality routine address and its
// unwind instruction words.
constexpr std::array<std::uint32_t, 4> one_extra_word = { 0x7fff'f000,
                                                          0x0102'8408,
                                                          0x02b0'b0b0,
                                                          0xffff'0108 };
static_assert(index_entry_t::lsda_data(one_extra_word.data()) ==
              (one_extra_word.data() + 3));
constexpr std::array<std::uint32_t, 3> no_extra_words = { 0x7fff'f000,
                                                          0x000a'afb0,
                                                          0xffff'0108 };
static_assert(index_entry_t::lsda_data(no_extra_words.data()) ==
              (no_extra_words.data() + 2));
// Compact model descriptors follow the unwind instruction words.
constexpr std::array<std::uint32_t, 3> compact_one_extra_word = { 0x8101'8408,
                                                                  0x02b0'b0b0,
                                                                  0x0000'0000 };
static_assert(index_entry_t::descriptor_start(compact_one_extra_word.data()) ==
              (compact_one_extra_word.data() + 2));
}  // namespace decode_checks

[[gnu::always_inline]]
constexpr instructions_t create_instructions_from_entry(
  exception_control_block const& p_exception_object)
{
  constexpr auto generic = bit_mask::from<31>();

  std::uint32_t const* handler_data = nullptr;
  auto const& entry = *p_exception_object.cache.entry_ptr;
  if (entry.has_inlined_personality()) {
    handler_data = &entry.personality_offset;
  } else {
    auto const* personality = p_exception_object.cache.personality;
    if (bit_extract<generic>(personality[0])) {
      handler_data = &personality[0];
    } else {
      handler_data = &personality[1];
    }
  }

  return personality_to_unwind_instructions(handler_data);
}

// The index entry of the function that p_cpu is in.
index_entry_t const& index_entry_for(cortex_m_cpu const& p_cpu)
{
  // pc is a return address, which follows the call. When a function ends with
  // a call that never returns, such as a call to __cxa_throw(), the return
  // address is the start of the next function. Subtracting 2 puts it inside
  // the call instruction, as libgcc's get_eit_entry() does.
  auto const call_address = p_cpu.pc - 2U;
  if (__except_abi::normal_table.empty()) {
    return get_index_entry(call_address);
  }
  return get_index_entry_near_point(call_address);
}

void raise_exception(exception_control_block& p_exception_object)
{
  while (true) {
    switch (p_exception_object.cache.state()) {
      [[unlikely]]
      case runtime_state::handled_state: {
        std::terminate();
      }
      case runtime_state::get_next_frame: {
        auto const& index_entry = index_entry_for(p_exception_object.cpu);

        p_exception_object.cache.entry_ptr = &index_entry;
        // SU16 data
        if (index_entry.has_inlined_personality()) {
          p_exception_object.cache.state(runtime_state::unwind_frame);
          break;
        }
        if (index_entry.personality_offset == 0x1) {
          return;
        }
        p_exception_object.cache.personality = index_entry.personality();
        auto const* descriptor_start =
          index_entry_t::descriptor_start(p_exception_object.cache.personality);
        // The descriptor start value can only be 0x0 if there is LU16 data and
        // no LSDA. In such cases, simply unwind the frame.
        if (*descriptor_start == 0x0000'0000) {
          p_exception_object.cache.state(runtime_state::unwind_frame);
          break;
        }
        // LSDA is present!
        p_exception_object.cache.relative_address(
          (p_exception_object.cpu.pc - index_entry.function()));
        p_exception_object.cache.state(runtime_state::enter_function);
        [[fallthrough]];
      }
      case runtime_state::enter_function: {
        enter_function(p_exception_object);
        // enter function returns normally if it determines that there was no
        // reason to enter the function, thus the function should be unwound.
        [[fallthrough]];
      }
      case runtime_state::unwind_frame: {
        auto const instructions =
          create_instructions_from_entry(p_exception_object);
        unwind_frame(instructions, p_exception_object.cpu);
        p_exception_object.cache.state(runtime_state::get_next_frame);
      }
    }
  }
}

// Not a template, so the decoder is built once for both cached functions.
[[gnu::noinline]] instructions_t cache_address(
  std::uintptr_t p_function_address)
{
  except::control_block.cache.state(runtime_state::handled_state);

  auto const& entry = except::get_index_entry(p_function_address);
  if (entry.is_noexcept()) {
    // EXIDX_CANTUNWIND: the function has no unwind instructions. Cache the
    // spare instruction (the one right after FINISH in the ARM EH-ABI), so a
    // throw terminates. This runs during static initialization, where we
    // can't throw, and the application hasn't installed a terminate handler
    // yet, so terminating here isn't an option either.
    return spare_instruction();
  }

  // Short entries are inlined in the index table. Longer ones, such as GCC's
  // at -O0 or with a frame pointer, are in the exception table: a compact
  // model entry starts with its instructions, and a generic model entry
  // starts with the personality routine's address.
  std::uint32_t const* handler_data = &entry.personality_offset;
  if (not entry.has_inlined_personality()) {
    handler_data = entry.personality();
    if (not is_compact_model(*handler_data)) {
      handler_data++;
    }
  }
  return personality_to_unwind_instructions(handler_data);
}

template<typename F>
instructions_t cache(F* p_function_to_be_cached)
{
  return cache_address(
    reinterpret_cast<std::uintptr_t>(p_function_to_be_cached));
}

auto const cxa_throw_unwind_instructions = cache(&__wrap___cxa_throw);
auto const cxa_rethrow_unwind_instructions = cache(&__wrap___cxa_rethrow);
auto const cxa_end_cleanup_unwind_instructions =
  cache(&__wrap___cxa_end_cleanup);
auto const unwind_resume_unwind_instructions = cache(&__wrap__Unwind_Resume);

}  // namespace except

// NOLINTBEGIN(bugprone-reserved-identifier)
// NOLINTBEGIN(readability-identifier-naming)
// The vtables of the three type_info classes that describe a class. The
// runtime tells a type_info's kind by the address of its vtable and never
// calls through it, so these hold no functions. A program that uses the C++
// ABI library's versions instead, for dynamic_cast or typeid, links its strong
// definitions, which replace these weak ones. Otherwise these keep the linker
// from pulling in the ABI library's dynamic_cast code, about 3 KB on a
// Cortex-M3. That code is still linked if the program throws or catches a
// non-class type, such as an int or a pointer, because the ABI library
// defines those types' type_info objects in the same object file. A type_info
// points 8 bytes into its vtable, past the offset to top and the type_info
// pointer, which is why each has two words. The second words differ so that the
// linker can't merge the three into one address.
extern "C"
{
  // vtable for __cxxabiv1::__class_type_info
  [[gnu::weak]] extern std::uintptr_t const
    _ZTVN10__cxxabiv117__class_type_infoE[2] = { 0, 1 };
  // vtable for __cxxabiv1::__si_class_type_info
  [[gnu::weak]] extern std::uintptr_t const
    _ZTVN10__cxxabiv120__si_class_type_infoE[2] = { 0, 2 };
  // vtable for __cxxabiv1::__vmi_class_type_info
  [[gnu::weak]] extern std::uintptr_t const
    _ZTVN10__cxxabiv121__vmi_class_type_infoE[2] = { 0, 3 };
}
// NOLINTEND(readability-identifier-naming)
// NOLINTEND(bugprone-reserved-identifier)

namespace except {
enum class rtti_type : std::uint8_t
{
  class_type,
  single_inheritance,
  virtual_or_multi_inheritance,
  anything_else,
};

rtti_type get_rtti_type(void const* p_type_info)
{
  auto const* word_pointer =
    reinterpret_cast<std::uint32_t const*>(p_type_info);
  auto const vtable_method_location = word_pointer[0];
  auto const vtable_start = vtable_method_location - 8;
  // NOLINTNEXTLINE(performance-no-int-to-ptr)
  auto const* vtable_address = reinterpret_cast<void const*>(vtable_start);

  if (vtable_address == &_ZTVN10__cxxabiv117__class_type_infoE) {
    return rtti_type::class_type;
  } else if (vtable_address == &_ZTVN10__cxxabiv120__si_class_type_infoE) {
    return rtti_type::single_inheritance;
  } else if (vtable_address == &_ZTVN10__cxxabiv121__vmi_class_type_infoE) {
    return rtti_type::virtual_or_multi_inheritance;
  } else {
    return rtti_type::anything_else;
  }
}

std::type_info const* extract_si_parent_info(void const* p_info)
{
  [[maybe_unused]] constexpr std::size_t vtable_entry = 0;
  [[maybe_unused]] constexpr std::size_t name = 1;
  [[maybe_unused]] constexpr std::size_t parent_info_address = 2;

  auto const* word_pointer = reinterpret_cast<std::uint32_t const*>(p_info);
  auto const address = word_pointer[parent_info_address];

  // NOLINTNEXTLINE(performance-no-int-to-ptr)
  return reinterpret_cast<std::type_info const*>(address);
}

template<std::size_t map_length>
void push_vmi_info(exception_ptr p_thrown_exception,
                   base_class_type_info& p_info,
                   flattened_hierarchy<map_length>& p_map)
{
  [[maybe_unused]] constexpr std::size_t vtable_entry = 0;
  [[maybe_unused]] constexpr std::size_t name = 1;
  [[maybe_unused]] constexpr std::size_t flags = 2;
  [[maybe_unused]] constexpr std::size_t vla_length = 3;
  [[maybe_unused]] constexpr std::size_t vla_start = 4;

  auto const* word_pointer =
    reinterpret_cast<std::uint32_t const*>(p_info.type_info);
  auto const length = static_cast<std::size_t>(word_pointer[vla_length]);
  for (std::size_t i = vla_start; i < (vla_start + (length * 2)); i += 2) {
    base_class_type_info parent_info{};
    auto const parent_address = word_pointer[i];
    // Shift by 8 to remove the first byte which is just flags
    auto const offset_flags = static_cast<std::int32_t>(word_pointer[i + 1]);

    constexpr auto public_mask = 0x2;
    bool const public_parent = offset_flags & public_mask;

    if (not public_parent) {
      continue;
    }

    auto const offset = offset_flags >> 8;
    // NOLINTNEXTLINE(performance-no-int-to-ptr)
    parent_info.type_info = reinterpret_cast<void*>(parent_address);
    if (offset >= 0) {
      // Shift the lower 8-bits of flag information
      parent_info.offset = p_info.offset + offset;
    } else {
      // Use a byte array to allow pointer arithmetic
      constexpr std::ptrdiff_t ptr_diff_size = sizeof(std::ptrdiff_t);
      auto const* byte_accessor = as<uint8_t const>(p_thrown_exception);
      // Get the address of the child object with this virtual parent
      auto const* child_object = byte_accessor + p_info.offset;
      // The first word is a pointer to the child object's vtable, so lets
      // access it.
      auto const* vtable = *as<std::intptr_t const*>(child_object);
      // The location of the virtual parent relative to this object is found
      // behind the vtable, which is why the offset is negative. Because we are
      // indexing by word (pointer) lengths, we need to divide the offset by the
      // size of a intptr_t. ARM objects are word aligned so this works safely.
      auto const index_of_parent_offset_in_vtable = offset / ptr_diff_size;
      // Because the offset is negative, look behind the object's vtable to find
      // the offset to the start of the virtual class.
      auto const offset_to_virtual = vtable[index_of_parent_offset_in_vtable];
      // The virtual base of the child does not include the full offset from the
      // start of the thrown object. We need to add the offset from the
      // sub-object to get the correct location.
      parent_info.offset = offset_to_virtual + p_info.offset;
    }
    p_map.push_back(parent_info);
  }
}

template<std::size_t length>
void flatten_rtti(exception_ptr p_thrown_exception,
                  flattened_hierarchy<length>& p_map,
                  std::type_info const* p_type_info)
{
  // OPTIMIZATION: Add `catch_all` to list of allowed types so we don't need a
  // separate branch in `enter_function()`.
  p_map.push_back({ .type_info = action_decoder::catch_all(), .offset = 0 });
  // Add first element to the list
  p_map.push_back({ .type_info = p_type_info, .offset = 0 });
  // Skip the catch all type
  auto iter = p_map.begin() + 1;
  auto info = get_rtti_type(p_type_info);

  // If this is a non-class type, then there is no hierarchy and the first
  // element we pushed onto the list is the only one that exists.
  if (info == rtti_type::anything_else) {
    return;
  }

  for (; iter != p_map.begin() + p_map.size(); iter++) {
    info = get_rtti_type(iter->type_info);

    if (info == rtti_type::class_type) {
      // There is nothing to do in this case. This entry is are already in the
      // list from being something else's parent either via VMI or SI.
      continue;
    } else if (info == rtti_type::single_inheritance) {
      base_class_type_info parent_info{};
      parent_info.type_info = extract_si_parent_info(iter->type_info);
      // Assign your offset to your direct parent because their memory is within
      // you.
      parent_info.offset += iter->offset;
      p_map.push_back(parent_info);
    } else if (info == rtti_type::virtual_or_multi_inheritance) {
      push_vmi_info(p_thrown_exception, *iter, p_map);
    }
  }
}

exception_header& header_of(void* p_thrown_object)
{
  return get_allocation_from_exception(p_thrown_object)->header;
}

void* object_of(exception_header& p_header)
{
  // The header is the first member of its allocation.
  return &reinterpret_cast<exception_allocation<>*>(&p_header)->data;
}

// Makes p_header the exception that the control block's unwind state
// describes.
void take_ownership(exception_control_block& p_control_block,
                    exception_header& p_header)
{
  p_control_block.owner = &p_header;
  p_control_block.type_info.reset();
  flatten_rtti(object_of(p_header), p_control_block.type_info, p_header.type);
}

// Makes p_header the newest exception and the owner of the unwind state.
void start_propagating(exception_control_block& p_control_block,
                       exception_header& p_header)
{
  p_header.next = p_control_block.exceptions;
  p_control_block.exceptions = &p_header;
  p_control_block.uncaught++;
  take_ownership(p_control_block, p_header);
}

// The link to the newest exception with a running handler. That's the newest
// exception, unless exceptions thrown inside its handler are still
// propagating.
exception_header** handled_link(exception_control_block& p_control_block)
{
  auto** link = &p_control_block.exceptions;
  while (*link != nullptr and (*link)->handler_count == 0) {
    link = &(*link)->next;
  }
  return link;
}

// Called when a cleanup ends after throwing and catching its own exception,
// so the unwind state describes that exception instead of the one to resume.
// The caller has already captured the registers in the cleanup's frame. This
// rebuilds the rest of the state for the propagating exception.
[[gnu::noinline]] void resume_other_exception(
  exception_control_block& p_control_block)
{
  auto& header = *p_control_block.exceptions;
  take_ownership(p_control_block, header);
  auto const& entry = index_entry_for(p_control_block.cpu);
  p_control_block.cache.entry_ptr = &entry;
  if (not entry.has_inlined_personality()) {
    p_control_block.cache.personality = entry.personality();
  }
}
}  // namespace except

namespace {
bool const volatile libhal_convince_compiler_to_emit_metadata = false;
}

#if defined(__clang__)
#define LIBHAL_WEAK __attribute__((weak))
#elif defined(__GNUC__)
#define LIBHAL_WEAK [[gnu::weak]]
#else
#define LIBHAL_WEAK
#endif

LIBHAL_WEAK
void* operator new(std::size_t p_size,
                   std::align_val_t p_align,
                   except::allocation_tag)
{
  return ::operator new(p_size, p_align);
}

LIBHAL_WEAK
void operator delete(void* p_ptr,
                     std::size_t p_size,
                     std::align_val_t p_align,
                     except::allocation_tag)
{
  ::operator delete(p_ptr, p_size, p_align);
}

#undef LIBHAL_WEAK

// NOLINTBEGIN(bugprone-reserved-identifier)
extern "C"
{
  void _exit([[maybe_unused]] int rc)  // NOLINT
  {
    while (true) {
      // Halt here. Calling std::terminate() would recurse: the default
      // terminate handler calls abort(), which calls _exit() again, until the
      // stack overflows.
    }
  }

  // NOLINTNEXTLINE(readability-identifier-naming)
  void* __wrap___cxa_allocate_exception(size_t p_thrown_size)
  {
    // The state is get_next_frame only between allocating an exception and
    // throwing it. Being here again means the allocator, or the thrown
    // object's constructor, threw.
    if (except::control_block.cache.state() ==
        except::runtime_state::get_next_frame) {
      std::terminate();
    }

    // We set the state to `get_next_frame` to prep the control block state but
    // more importantly, in order to detect if the allocator throws bad alloc
    // and we re-enter this function, we can detect that and terminate.
    except::control_block.cache.state(except::runtime_state::get_next_frame);

    constexpr auto exception_wrapper_size =
      offsetof(except::exception_allocation<>, data);
    auto const allocation_amount = exception_wrapper_size + p_thrown_size;
    // using alloc_tag = except::allocation_tag;

    // Currently: always max_align_t since we don't know better
    [[maybe_unused]] constexpr auto align = alignof(std::max_align_t);

    auto* exception_address = ::operator new(
      allocation_amount, std::align_val_t{ align }, except::allocation_tag{});
    auto* object =
      static_cast<except::exception_allocation<>*>(exception_address);

    // __wrap___cxa_throw() sets the rest of the header.
    object->header.size = allocation_amount;

    return &object->data;
  }

  // NOLINTNEXTLINE(readability-identifier-naming)
  void __wrap___cxa_free_exception(void* p_thrown_exception)
  {
    auto object = except::get_allocation_from_exception(p_thrown_exception);

    // Match the allocation
    constexpr auto align = alignof(std::max_align_t);
    ::operator delete(object,
                      object->header.size,
                      std::align_val_t{ align },
                      except::allocation_tag{});
  }

  // NOLINTBEGIN(readability-identifier-naming)
  [[gnu::used]]
  void __wrap___cxa_call_unexpected(void*)
  // NOLINTEND(readability-identifier-naming)
  {
    std::terminate();
  }

  // NOLINTNEXTLINE(readability-identifier-naming)
  void __wrap___cxa_end_catch()
  {
    auto& control_block = except::control_block;
    auto** const link = except::handled_link(control_block);
    auto& header = **link;
    if (header.handler_count < 0) {
      // The handler that rethrew this exception ended. The exception is still
      // propagating, so it isn't destroyed.
      header.handler_count++;
      return;
    }
    header.handler_count--;
    if (header.handler_count != 0) {
      return;
    }
    // Unlink it first: the destructor may throw and catch its own exception.
    *link = header.next;
    auto* const thrown_object = except::object_of(header);
    if (header.destructor != nullptr) {
      header.destructor(thrown_object);
    }
    __wrap___cxa_free_exception(thrown_object);
  }

  // NOLINTNEXTLINE(readability-identifier-naming)
  void* __wrap___cxa_begin_catch(void*)
  {
    auto& control_block = except::control_block;
    auto& header = *control_block.exceptions;
    control_block.uncaught--;
    // A rethrown exception caught before the handler that rethrew it ended
    // has a negative count, and that handler still counts.
    if (header.handler_count < 0) {
      header.handler_count = -header.handler_count;
    }
    header.handler_count++;
    control_block.cache.state(except::runtime_state::handled_state);
    // The handler gets the base class it catches, which can start partway
    // into the thrown object.
    return static_cast<std::byte*>(except::object_of(header)) +
           control_block.choosen_type_offset;
  }

  // NOLINTNEXTLINE(readability-identifier-naming)
  void __wrap___cxa_end_cleanup()
  {
    auto& control_block = except::control_block;
    if (control_block.owner != control_block.exceptions) [[unlikely]] {
      except::capture_cpu_core(control_block.cpu);
      // Always false. It gives this function unwind instructions, which the
      // next line uses to unwind this function's own frame.
      if (libhal_convince_compiler_to_emit_metadata) {
        throw std::bad_alloc();
      }
      except::unwind_frame(except::cxa_end_cleanup_unwind_instructions,
                           control_block.cpu);
      except::resume_other_exception(control_block);
    }
    control_block.cache.state(except::runtime_state::unwind_frame);
    // Raise exception returns when an error or call to terminate has been found
    except::raise_exception(control_block);
    std::terminate();
  }

  // NOLINTBEGIN(readability-identifier-naming)
  [[gnu::used]]
  void __wrap__Unwind_Resume(void*)
  // NOLINTEND(readability-identifier-naming)
  {
    auto& control_block = except::control_block;
    if (control_block.owner != control_block.exceptions) [[unlikely]] {
      except::capture_cpu_core(control_block.cpu);
      // Always false. It gives this function unwind instructions, which the
      // next line uses to unwind this function's own frame.
      if (libhal_convince_compiler_to_emit_metadata) {
        throw std::bad_alloc();
      }
      except::unwind_frame(except::unwind_resume_unwind_instructions,
                           control_block.cpu);
      except::resume_other_exception(control_block);
    }
    control_block.cache.state(except::runtime_state::unwind_frame);
    // Raise exception returns when an error or call to terminate has been found
    except::raise_exception(control_block);
    std::terminate();
  }

  // NOLINTNEXTLINE(readability-identifier-naming)
  unsigned int __wrap___cxa_uncaught_exceptions() noexcept
  {
    return except::control_block.uncaught;
  }

  // NOLINTNEXTLINE(readability-identifier-naming)
  void __wrap___cxa_rethrow() noexcept(false)
  {
    auto& control_block = except::control_block;

    except::capture_cpu_core(control_block.cpu);

    auto** const link = except::handled_link(control_block);
    auto* const header = *link;
    if (header == nullptr) {
      std::terminate();
    }
    // Negative until the handler that rethrew it ends. See
    // __wrap___cxa_end_catch().
    if (header->handler_count > 0) {
      header->handler_count = -header->handler_count;
    }
    // It becomes the newest exception again.
    *link = header->next;
    except::start_propagating(control_block, *header);
    control_block.cache.state(except::runtime_state::get_next_frame);

    // This must ALWAYS evaluate to false. But since the variable is volatile,
    // the compiler will not optimize it away and thus, __wrap___cxa_throw will
    // require unwind information. This prevents the compiler from optimizing
    // the data away.
    if (libhal_convince_compiler_to_emit_metadata) {
      throw std::bad_alloc();  // What is thrown is not important, just that we
                               // throw something and since bad_alloc is a MUST
                               // have in the C++ throw RTTI list, might as well
                               // reuse it here.
    }
    except::unwind_frame(except::cxa_rethrow_unwind_instructions,
                         control_block.cpu);
    // Raise exception returns when an error or call to terminate has been found
    except::raise_exception(control_block);

    // If raise exception returns it means it failed and we should terminate
    control_block.cache.state(except::runtime_state::handled_state);
    std::terminate();
  }

  // NOLINTNEXTLINE(readability-identifier-naming)
  void __wrap___cxa_throw(except::exception_ptr p_thrown_exception,
                          std::type_info* p_type_info,
                          except::destructor_t p_destructor) noexcept(false)
  {
    auto& control_block = except::control_block;

    except::capture_cpu_core(control_block.cpu);
    auto& header = except::header_of(p_thrown_exception);
    header.type = p_type_info;
    header.destructor = p_destructor;
    header.handler_count = 0;
    except::start_propagating(control_block, header);

    // This must ALWAYS evaluate to false. But since the variable is volatile,
    // the compiler will not optimize it away and thus, __wrap___cxa_throw will
    // require unwind information. This prevents the compiler from optimizing
    // the data away.
    if (libhal_convince_compiler_to_emit_metadata) {
      throw std::bad_alloc();  // What is thrown is not important, just that we
                               // throw something and since bad_alloc is a MUST
                               // have in the C++ throw RTTI list, might as well
                               // reuse it here.
    }
    // Use the expanded unwind instructions to quickly unwind cxa_throw.
    except::unwind_frame(except::cxa_throw_unwind_instructions,
                         control_block.cpu);

    // Raise exception returns when an error or call to terminate has been found
    except::raise_exception(control_block);

    // If raise exception returns it means it failed and we should terminate
    control_block.cache.state(except::runtime_state::handled_state);
    std::terminate();
  }
}  // extern "C"
// NOLINTEND(bugprone-reserved-identifier)
