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
a table, with one column per image. `--stat mean` or `--stat max` prints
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
- **Nearpoint:** measured with the nearpoint linker from
  [#85](https://github.com/libhal/libexcept/pull/85), which isn't merged.
- **Success path:** the exception images all take the same time there, since
  no runtime code runs, so those tables show one row per case.

### Error path at 72 MHz

| Case | 1 frame | 3 frames | 5 frames | 10 frames | 25 frames | 50 frames |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| throw, libc++abi + libunwind | 31,959 | 40,517 | 49,022 | 70,477 | 134,677 | 241,677 |
| throw, libexcept | 3,028 | 3,970 | 4,892 | 7,251 | 14,331 | 26,154 |
| throw, libexcept + nearpoint | 2,610 | 3,398 | 4,189 | 6,163 | 12,088 | 22,003 |
| throw + destructor, libc++abi + libunwind | 44,738 | 77,535 | 110,446 | 192,555 | 439,101 | 849,920 |
| throw + destructor, libexcept | 3,542 | 5,238 | 7,005 | 11,307 | 24,369 | 46,011 |
| throw + destructor, libexcept + nearpoint | 3,163 | 4,752 | 6,338 | 10,290 | 22,422 | 42,555 |
| throw + try/catch, libc++abi + libunwind | 31,957 | 69,556 | 107,211 | 201,181 | 483,313 | 953,441 |
| throw + try/catch, libexcept | 3,026 | 5,352 | 7,655 | 13,459 | 30,823 | 59,795 |
| throw + try/catch, libexcept + nearpoint | 2,651 | 4,866 | 7,061 | 12,599 | 29,491 | 57,699 |
| `expected<int, error_code>` | 43 | 134 | 225 | 458 | 1,150 | 2,303 |
| `expected<int, error_code>` + destructor | 46 | 155 | 260 | 529 | 1,330 | 2,669 |
| `expected<int, string>` | 54 | 156 | 257 | 512 | 1,272 | 2,542 |
| `expected<int, string>` + destructor | 61 | 176 | 291 | 580 | 1,441 | 2,880 |
| `expected<int, two_strings>` | 351 | 467 | 583 | 872 | 1,743 | 3,192 |
| `expected<int, two_strings>` + destructor | 359 | 488 | 620 | 946 | 1,928 | 3,561 |
| `optional<int>` | 42 | 132 | 222 | 448 | 1,122 | 2,248 |
| `optional<int>` + destructor | 45 | 154 | 261 | 531 | 1,335 | 2,681 |

### Error path at 8 MHz

| Case | 1 frame | 3 frames | 5 frames | 10 frames | 25 frames | 50 frames |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| throw, libc++abi + libunwind | 19,953 | 25,727 | 31,467 | 45,936 | 89,241 | 161,416 |
| throw, libexcept | 1,948 | 2,608 | 3,251 | 4,901 | 9,851 | 18,118 |
| throw, libexcept + nearpoint | 1,781 | 2,283 | 2,785 | 4,032 | 7,805 | 14,096 |
| throw + destructor, libc++abi + libunwind | 27,917 | 48,776 | 69,703 | 121,919 | 278,701 | 539,949 |
| throw + destructor, libexcept | 2,269 | 3,403 | 4,588 | 7,466 | 16,217 | 30,707 |
| throw + destructor, libexcept + nearpoint | 2,110 | 3,107 | 4,104 | 6,576 | 14,106 | 26,564 |
| throw + try/catch, libc++abi + libunwind | 19,953 | 43,705 | 67,491 | 126,854 | 305,079 | 602,064 |
| throw + try/catch, libexcept | 1,948 | 3,535 | 5,105 | 9,064 | 20,907 | 40,668 |
| throw + try/catch, libexcept + nearpoint | 1,782 | 3,196 | 4,610 | 8,153 | 18,758 | 36,633 |
| `expected<int, error_code>` | 34 | 115 | 196 | 398 | 1,006 | 2,018 |
| `expected<int, error_code>` + destructor | 41 | 137 | 233 | 473 | 1,193 | 2,393 |
| `expected<int, string>` | 43 | 133 | 223 | 448 | 1,123 | 2,248 |
| `expected<int, string>` + destructor | 50 | 154 | 258 | 518 | 1,298 | 2,598 |
| `expected<int, two_strings>` | 208 | 312 | 416 | 676 | 1,456 | 2,756 |
| `expected<int, two_strings>` + destructor | 215 | 333 | 451 | 746 | 1,631 | 3,106 |
| `optional<int>` | 33 | 111 | 189 | 384 | 969 | 1,944 |
| `optional<int>` + destructor | 40 | 133 | 226 | 459 | 1,156 | 2,319 |

### Success path at 72 MHz

| Case | 1 frame | 3 frames | 5 frames | 10 frames | 25 frames | 50 frames |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| throw | 38 | 102 | 168 | 328 | 812 | 1,618 |
| throw + destructor | 46 | 127 | 211 | 415 | 1,033 | 2,060 |
| throw + try/catch | 38 | 109 | 180 | 358 | 890 | 1,778 |
| `expected<int, error_code>` | 47 | 144 | 241 | 486 | 1,217 | 2,436 |
| `expected<int, error_code>` + destructor | 48 | 162 | 272 | 554 | 1,392 | 2,794 |
| `expected<int, string>` | 55 | 156 | 246 | 494 | 1,213 | 2,424 |
| `expected<int, string>` + destructor | 62 | 182 | 289 | 578 | 1,424 | 2,848 |
| `expected<int, two_strings>` | 64 | 165 | 268 | 522 | 1,288 | 2,562 |
| `expected<int, two_strings>` + destructor | 71 | 189 | 306 | 597 | 1,469 | 2,927 |
| `optional<int>` | 47 | 148 | 245 | 492 | 1,235 | 2,472 |
| `optional<int>` + destructor | 48 | 169 | 284 | 578 | 1,458 | 2,928 |

### Success path at 8 MHz

| Case | 1 frame | 3 frames | 5 frames | 10 frames | 25 frames | 50 frames |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| throw | 35 | 95 | 155 | 305 | 755 | 1,505 |
| throw + destructor | 40 | 111 | 182 | 359 | 892 | 1,779 |
| throw + try/catch | 35 | 95 | 155 | 305 | 755 | 1,505 |
| `expected<int, error_code>` | 41 | 128 | 215 | 432 | 1,085 | 2,172 |
| `expected<int, error_code>` + destructor | 43 | 145 | 247 | 502 | 1,267 | 2,542 |
| `expected<int, string>` | 43 | 128 | 213 | 426 | 1,063 | 2,126 |
| `expected<int, string>` + destructor | 50 | 150 | 250 | 500 | 1,250 | 2,500 |
| `expected<int, two_strings>` | 52 | 138 | 224 | 439 | 1,084 | 2,159 |
| `expected<int, two_strings>` + destructor | 59 | 158 | 257 | 505 | 1,247 | 2,485 |
| `optional<int>` | 41 | 129 | 217 | 437 | 1,097 | 2,197 |
| `optional<int>` + destructor | 43 | 147 | 251 | 512 | 1,291 | 2,592 |

### Code size

Flash for each chain of 50 frames: the code, plus the exception index entries
that start inside the chain (8 bytes each) and the `.ARM.extab` data they
point to. The runtimes don't change these sizes.

| Chain | Code | Index | Extab | Total | Per frame |
| --- | ---: | ---: | ---: | ---: | ---: |
| throw | 1,920 | 8 | 0 | 1,928 | 39 |
| throw + destructor | 3,520 | 400 | 1,004 | 4,924 | 98 |
| throw + try/catch | 3,586 | 400 | 1,568 | 5,554 | 111 |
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
  without exceptions, share the entries of the code before them.
- **Fixed cost:** the exception cases also need the runtime: 3,591 B for
  libexcept and 9,161 B for libc++abi + libunwind in the libhal-arm-mcu blank
  demo. The return value cases need no runtime.
- **`two_strings`:** making the error zeroes its 24 bytes through picolibc's
  `bzero()`, which costs about 300 cycles more than one string.
