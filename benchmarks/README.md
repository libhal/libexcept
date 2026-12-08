# Error path benchmark

Times how long an error takes to reach a caller 1, 3, 5, 10, 25 and 50
frames up, and how long the same frames take when nothing fails.

## Cases

`exceptions.cpp` throws from the bottom frame and catches at the top:

- **`throw`:** frames with no destructors and no try blocks.
- **`throw + destructor`:** a destructor in every frame.
- **`throw + try/catch`:** a try block in every frame but the bottom one,
  whose catch takes a type that nothing throws, so the runtime checks every
  handler.
- **`throw + varied frames`:** frames with no destructors, but each saves a
  different set of registers or keeps a different amount of stack. No two of
  the 50 frames unwind the same way, so each keeps its own index entry. In the
  `throw` chain, the linker merges the frames' identical entries into one.

The exception images also hold 256 filler functions that never throw, each
with its own index entry. They grow the exception index to 443–525 entries,
closer to a real application's, so index lookups cost what they would there.

`return_values.cpp` returns the error from the bottom frame. Every frame
checks the result and passes the error up:

- **`std::expected<int, E>`:** `E` is `error_code` (a trivial struct), an
  empty `std::string`, or `two_strings` (a struct of two empty strings).
  Empty strings never allocate, so they only cost making, moving and
  destroying them.
- **`std::optional<int>`:** frames return `std::nullopt`.
- **`+ destructor`:** the same with a destructor in every frame, as in
  `throw + destructor`.

## How it measures

- **Frames:** every frame is a separate function that isn't inlined. It keeps
  locals on the stack and reads one after its call returns, so no call becomes
  a tail call.
- **Paths:** a volatile input decides whether the bottom frame fails, so the
  same functions run on both paths and the compiler can't tell which.
- **Timing:** the DWT cycle counter times each case 64 times, from the call
  to the catch or the check of the result. The tables give the minimum, in
  cycles. The mean is within a few cycles of it.
- **Images:** each runtime gets an image of the exception cases. A separate
  image holds the return value cases, built with `-fno-exceptions` like code
  that doesn't use exceptions. Each image comes at 8 MHz and at 72 MHz.

| Image | Holds |
| --- | --- |
| `benchmark_toolchain_*` | exception cases, libc++abi + libunwind |
| `benchmark_libexcept_*` | exception cases, libexcept |
| `benchmark_nearpoint_*` | exception cases, libexcept linked with `libexcept_nearpoint()`, when the CMake function exists |
| `benchmark_return_values_*` | return value cases |

## Running it

Building libexcept for a Cortex-M3 builds the images. QEMU runs the 8 MHz
images and checks that every run ends the way its path should:

```bash
conan build . -pr:h hal/tc/llvm-23 -pr:h hal/mcu/stm32f103c8
```

`run.py` flashes images to an STM32F103 through a pyOCD debug probe and prints
a table for each path and clock. The rows are grouped by runtime:
libc++abi + libunwind, libexcept, libexcept + nearpoint, then the return value
cases. `--stat mean` or `--stat max` prints
another statistic, and `--probe` picks a probe by its unique ID.

```bash
python3 benchmarks/run.py build/MinSizeRel/benchmarks/benchmark_*_72mhz
```

`code_size.py` prints the flash each chain of 50 frames takes:

```bash
python3 benchmarks/code_size.py build/MinSizeRel/benchmarks/benchmark_*_8mhz
```

## Results

STM32F103C8 (Cortex-M3), LLVM 23, `MinSizeRel` with LTO.

- **Flash wait states:** none at 8 MHz. Two at 72 MHz, so where code lands can
  move a time by up to about 150 cycles.
- **Allocation:** both runtimes allocate exceptions with picolibc's `malloc()`.
- **Success path:** the exception images take the same time there, within 16
  cycles, since no runtime code runs. Those tables show the libexcept
  image's numbers.
- **Varied frames:** they unwind in about the same time as the `throw`
  frames. Each frame needs an index lookup either way, and one more entry per
  frame barely changes a search of the whole index. The size of the whole
  index matters more: with 149 entries, before the fillers, a `throw` frame
  took 98 fewer cycles with libexcept at 72 MHz and 34 fewer at 8 MHz.
  Nearpoint's lookup doesn't search, and its times didn't change.

### Error path at 72 MHz (cycles)

| Case | 1 frame | 3 frames | 5 frames | 10 frames | 25 frames | 50 frames |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| throw, libc++abi + libunwind | 32,241 | 41,020 | 49,804 | 71,764 | 137,645 | 247,444 |
| throw + destructor, libc++abi + libunwind | 45,048 | 78,237 | 111,429 | 194,405 | 443,331 | 858,210 |
| throw + try/catch, libc++abi + libunwind | 32,238 | 70,173 | 108,108 | 203,225 | 487,738 | 962,093 |
| throw + varied frames, libc++abi + libunwind | 32,716 | 44,030 | 53,353 | 79,419 | 156,627 | 285,948 |
| throw, libexcept | 3,183 | 4,345 | 5,483 | 8,328 | 16,864 | 31,088 |
| throw + destructor, libexcept | 3,688 | 5,594 | 7,561 | 12,373 | 26,836 | 50,982 |
| throw + try/catch, libexcept | 3,180 | 5,743 | 8,277 | 14,684 | 33,878 | 65,857 |
| throw + varied frames, libexcept | 3,237 | 4,399 | 5,523 | 8,405 | 17,073 | 31,486 |
| throw, libexcept + nearpoint | 2,633 | 3,401 | 4,211 | 6,186 | 12,111 | 22,006 |
| throw + destructor, libexcept + nearpoint | 3,147 | 4,764 | 6,378 | 10,470 | 22,642 | 42,835 |
| throw + try/catch, libexcept + nearpoint | 2,634 | 4,917 | 7,160 | 12,818 | 29,730 | 57,518 |
| throw + varied frames, libexcept + nearpoint | 2,664 | 3,516 | 4,288 | 6,289 | 12,276 | 22,447 |
| `expected<int, error_code>` | 43 | 134 | 225 | 458 | 1,150 | 2,303 |
| `expected<int, error_code>` + destructor | 46 | 155 | 260 | 529 | 1,330 | 2,669 |
| `expected<int, string>` | 54 | 156 | 257 | 512 | 1,272 | 2,542 |
| `expected<int, string>` + destructor | 61 | 176 | 291 | 580 | 1,441 | 2,880 |
| `expected<int, two_strings>` | 351 | 467 | 583 | 872 | 1,743 | 3,192 |
| `expected<int, two_strings>` + destructor | 359 | 488 | 620 | 946 | 1,928 | 3,561 |
| `optional<int>` | 42 | 132 | 222 | 448 | 1,122 | 2,248 |
| `optional<int>` + destructor | 45 | 154 | 261 | 531 | 1,335 | 2,681 |

### Error path at 8 MHz (cycles)

| Case | 1 frame | 3 frames | 5 frames | 10 frames | 25 frames | 50 frames |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| throw, libc++abi + libunwind | 20,123 | 26,033 | 31,943 | 46,718 | 91,043 | 164,918 |
| throw + destructor, libc++abi + libunwind | 28,104 | 49,201 | 70,298 | 123,041 | 281,268 | 544,981 |
| throw + try/catch, libc++abi + libunwind | 20,123 | 44,079 | 68,035 | 128,095 | 307,765 | 607,317 |
| throw + varied frames, libc++abi + libunwind | 20,435 | 27,995 | 34,251 | 51,700 | 103,394 | 189,971 |
| throw, libexcept | 1,982 | 2,727 | 3,455 | 5,275 | 10,735 | 19,835 |
| throw + destructor, libexcept | 2,303 | 3,505 | 4,741 | 7,772 | 16,880 | 32,084 |
| throw + try/catch, libexcept | 1,982 | 3,620 | 5,241 | 9,336 | 21,604 | 42,045 |
| throw + varied frames, libexcept | 2,019 | 2,742 | 3,456 | 5,267 | 10,721 | 19,782 |
| throw, libexcept + nearpoint | 1,780 | 2,282 | 2,784 | 4,031 | 7,796 | 14,087 |
| throw + destructor, libexcept + nearpoint | 2,109 | 3,114 | 4,111 | 6,623 | 14,105 | 26,643 |
| throw + try/catch, libexcept + nearpoint | 1,781 | 3,211 | 4,641 | 8,216 | 18,949 | 36,696 |
| throw + varied frames, libexcept + nearpoint | 1,793 | 2,331 | 2,825 | 4,087 | 7,863 | 14,252 |
| `expected<int, error_code>` | 34 | 115 | 196 | 398 | 1,006 | 2,018 |
| `expected<int, error_code>` + destructor | 41 | 137 | 233 | 473 | 1,193 | 2,393 |
| `expected<int, string>` | 43 | 133 | 223 | 448 | 1,123 | 2,248 |
| `expected<int, string>` + destructor | 50 | 154 | 258 | 518 | 1,298 | 2,598 |
| `expected<int, two_strings>` | 208 | 312 | 416 | 676 | 1,456 | 2,756 |
| `expected<int, two_strings>` + destructor | 215 | 333 | 451 | 746 | 1,631 | 3,106 |
| `optional<int>` | 33 | 111 | 189 | 384 | 969 | 1,944 |
| `optional<int>` + destructor | 40 | 133 | 226 | 459 | 1,156 | 2,319 |

### Success path at 72 MHz (cycles)

| Case | 1 frame | 3 frames | 5 frames | 10 frames | 25 frames | 50 frames |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| throw | 39 | 101 | 166 | 327 | 812 | 1,617 |
| throw + destructor | 44 | 125 | 208 | 413 | 1,031 | 2,058 |
| throw + try/catch | 39 | 110 | 181 | 358 | 891 | 1,778 |
| throw + varied frames | 36 | 114 | 181 | 375 | 939 | 1,873 |
| `expected<int, error_code>` | 47 | 144 | 241 | 486 | 1,217 | 2,436 |
| `expected<int, error_code>` + destructor | 48 | 162 | 272 | 554 | 1,392 | 2,794 |
| `expected<int, string>` | 55 | 156 | 246 | 494 | 1,213 | 2,424 |
| `expected<int, string>` + destructor | 62 | 182 | 289 | 578 | 1,424 | 2,848 |
| `expected<int, two_strings>` | 64 | 165 | 268 | 522 | 1,288 | 2,562 |
| `expected<int, two_strings>` + destructor | 71 | 189 | 306 | 597 | 1,469 | 2,927 |
| `optional<int>` | 47 | 148 | 245 | 492 | 1,235 | 2,472 |
| `optional<int>` + destructor | 48 | 169 | 284 | 578 | 1,458 | 2,928 |

### Success path at 8 MHz (cycles)

| Case | 1 frame | 3 frames | 5 frames | 10 frames | 25 frames | 50 frames |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| throw | 35 | 95 | 155 | 305 | 755 | 1,505 |
| throw + destructor | 40 | 111 | 182 | 359 | 892 | 1,779 |
| throw + try/catch | 35 | 95 | 155 | 305 | 755 | 1,505 |
| throw + varied frames | 34 | 104 | 164 | 338 | 843 | 1,682 |
| `expected<int, error_code>` | 41 | 128 | 215 | 432 | 1,085 | 2,172 |
| `expected<int, error_code>` + destructor | 43 | 145 | 247 | 502 | 1,267 | 2,542 |
| `expected<int, string>` | 43 | 128 | 213 | 426 | 1,063 | 2,126 |
| `expected<int, string>` + destructor | 50 | 150 | 250 | 500 | 1,250 | 2,500 |
| `expected<int, two_strings>` | 52 | 138 | 224 | 439 | 1,084 | 2,159 |
| `expected<int, two_strings>` + destructor | 59 | 158 | 257 | 505 | 1,247 | 2,485 |
| `optional<int>` | 41 | 129 | 217 | 437 | 1,097 | 2,197 |
| `optional<int>` + destructor | 43 | 147 | 251 | 512 | 1,291 | 2,592 |

### Code size (bytes)

Flash for each chain of 50 frames: the code, plus the exception index entries
that start inside the chain (8 bytes each) and the `.ARM.extab` data they
point to. The runtimes don't change these sizes.

| Chain | Code | Index | Extab | Total | Per frame |
| --- | ---: | ---: | ---: | ---: | ---: |
| throw | 1,920 | 8 | 0 | 1,928 | 39 |
| throw + destructor | 3,520 | 400 | 1,004 | 4,924 | 98 |
| throw + try/catch | 3,586 | 400 | 1,568 | 5,554 | 111 |
| throw + varied frames | 1,920 | 400 | 0 | 2,320 | 46 |
| `expected<int, error_code>` | 2,886 | 0 | 0 | 2,886 | 58 |
| `expected<int, error_code>` + destructor | 3,586 | 0 | 0 | 3,586 | 72 |
| `expected<int, string>` | 3,476 | 0 | 0 | 3,476 | 70 |
| `expected<int, string>` + destructor | 4,176 | 0 | 0 | 4,176 | 84 |
| `expected<int, two_strings>` | 4,172 | 0 | 0 | 4,172 | 83 |
| `expected<int, two_strings>` + destructor | 4,872 | 0 | 0 | 4,872 | 97 |
| `optional<int>` | 2,982 | 0 | 0 | 2,982 | 60 |
| `optional<int>` + destructor | 3,682 | 0 | 0 | 3,682 | 74 |

- **Index merging:** ld.lld merges neighboring identical index entries. The
  plain `throw` frames share one entry, and the return value frames, built
  without exceptions, share the entries of the code before them. The varied
  frames keep 50 entries, with nearpoint too.
- **Fixed cost:** the exception cases also need the runtime: 3,591 B for
  libexcept and 9,161 B for libc++abi + libunwind in the libhal-arm-mcu blank
  demo. The return value cases need no runtime.
- **`two_strings`:** making the error zeroes its 24 bytes through picolibc's
  `bzero()`, which costs about 300 cycles more than one string.
