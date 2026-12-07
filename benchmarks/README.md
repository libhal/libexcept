# Error path benchmark

`error_paths.cpp` times how long an error takes to reach a caller 1, 3, 5,
10, 25 and 50 frames up:

- **`throw`:** a C++ exception through frames with no destructors and no
  try blocks.
- **`throw`, a destructor in every frame:** each frame runs a destructor on
  the way.
- **`throw`, a try/catch in every frame:** each frame has a try block whose
  catch takes a type that nothing throws, so the runtime checks every
  handler.
- **`std::expected<int, E>`:** each frame checks the result and returns the
  error to its caller. `E` is `error_code` (a trivial struct), an empty
  `std::string`, or `two_strings` (a struct of two empty strings). Empty
  strings never allocate, so the cost is moving and destroying them.
- **`std::optional<int>`:** each frame checks for and returns `std::nullopt`.

Every frame is its own function that isn't inlined. It keeps a few locals on
the stack and uses them after its call returns, so no call becomes a tail
call. The DWT cycle counter times each case 64 times, from the call to the
catch or the check of the result. The tables give the minimum, in cycles.
The runs barely vary: the mean is within a few cycles of the minimum.

## Running it

Building libexcept for a Cortex-M3 builds the images, and QEMU runs the 8 MHz
ones to check that every error arrives:

```bash
conan build . -pr:h hal/tc/llvm-23 -pr:h hal/mcu/stm32f103c8
```

Each runtime gets an 8 MHz image and a 72 MHz image:

- **`benchmark_toolchain_*`:** the toolchain's runtime, libc++abi and
  libunwind.
- **`benchmark_libexcept_*`:** libexcept.
- **`benchmark_nearpoint_*`:** libexcept linked with `libexcept_nearpoint()`,
  when the CMake function exists.

`run.py` flashes images to an STM32F103 through a pyOCD debug probe and prints
a table, with one column per image:

```bash
python3 benchmarks/run.py build/MinSizeRel/benchmarks/benchmark_*_72mhz
```

`--stat mean` or `--stat max` prints another statistic, and `--probe` picks a
probe by its unique ID.

## Results

STM32F103C8 (Cortex-M3), LLVM 23, `MinSizeRel` with LTO. At 8 MHz flash has
no wait states. At 72 MHz it has two, so where code lands can move a time by
up to about 150 cycles. Both runtimes allocate exceptions with picolibc's
`malloc()`. The nearpoint column was measured with the nearpoint linker from
[#85](https://github.com/libhal/libexcept/pull/85), which isn't merged.

### Exceptions at 72 MHz

| Error path | Frames | libc++abi + libunwind | libexcept | libexcept + nearpoint |
| --- | ---: | ---: | ---: | ---: |
| throw | 1 | 32,018 | 3,159 (10.1×) | 2,695 (11.9×) |
| throw | 3 | 41,351 | 4,511 (9.2×) | 3,840 (10.8×) |
| throw | 5 | 50,687 | 5,866 (8.6×) | 4,986 (10.2×) |
| throw | 10 | 73,031 | 8,724 (8.4×) | 7,318 (10.0×) |
| throw | 25 | 138,736 | 16,593 (8.4×) | 13,599 (10.2×) |
| throw | 50 | 247,799 | 29,470 (8.4×) | 23,932 (10.4×) |
| throw, a destructor in every frame | 1 | 49,092 | 5,617 (8.7×) | 5,190 (9.5×) |
| throw, a destructor in every frame | 3 | 82,717 | 7,752 (10.7×) | 7,131 (11.6×) |
| throw, a destructor in every frame | 5 | 116,229 | 9,886 (11.8×) | 9,069 (12.8×) |
| throw, a destructor in every frame | 10 | 199,111 | 14,800 (13.5×) | 13,455 (14.8×) |
| throw, a destructor in every frame | 25 | 446,320 | 28,785 (15.5×) | 25,837 (17.3×) |
| throw, a destructor in every frame | 50 | 857,741 | 51,946 (16.5×) | 46,403 (18.5×) |
| throw, a try/catch in every frame | 1 | 40,608 | 6,994 (5.8×) | 6,677 (6.1×) |
| throw, a try/catch in every frame | 3 | 78,976 | 9,760 (8.1×) | 9,244 (8.5×) |
| throw, a try/catch in every frame | 5 | 117,345 | 12,554 (9.3×) | 11,810 (9.9×) |
| throw, a try/catch in every frame | 10 | 211,859 | 19,071 (11.1×) | 17,761 (11.9×) |
| throw, a try/catch in every frame | 25 | 494,644 | 37,792 (13.1×) | 34,984 (14.1×) |
| throw, a try/catch in every frame | 50 | 965,473 | 68,849 (14.0×) | 63,304 (15.3×) |

### Exceptions at 8 MHz

| Error path | Frames | libc++abi + libunwind | libexcept | libexcept + nearpoint |
| --- | ---: | ---: | ---: | ---: |
| throw | 1 | 19,977 | 1,976 (10.1×) | 1,810 (11.0×) |
| throw | 3 | 26,218 | 2,841 (9.2×) | 2,508 (10.5×) |
| throw | 5 | 32,459 | 3,706 (8.8×) | 3,206 (10.1×) |
| throw | 10 | 47,463 | 5,561 (8.5×) | 4,657 (10.2×) |
| throw | 25 | 91,677 | 10,716 (8.6×) | 8,618 (10.6×) |
| throw | 50 | 165,101 | 19,171 (8.6×) | 15,129 (10.9×) |
| throw, a destructor in every frame | 1 | 30,539 | 3,425 (8.9×) | 3,249 (9.4×) |
| throw, a destructor in every frame | 3 | 51,899 | 4,764 (10.9×) | 4,427 (11.7×) |
| throw, a destructor in every frame | 5 | 73,191 | 6,103 (12.0×) | 5,603 (13.1×) |
| throw, a destructor in every frame | 10 | 125,874 | 9,203 (13.7×) | 8,296 (15.2×) |
| throw, a destructor in every frame | 25 | 283,055 | 18,057 (15.7×) | 15,965 (17.7×) |
| throw, a destructor in every frame | 50 | 544,668 | 32,735 (16.6×) | 28,628 (19.0×) |
| throw, a try/catch in every frame | 1 | 25,173 | 4,215 (6.0×) | 4,066 (6.2×) |
| throw, a try/catch in every frame | 3 | 49,394 | 5,975 (8.3×) | 5,668 (8.7×) |
| throw, a try/catch in every frame | 5 | 73,615 | 7,752 (9.5×) | 7,278 (10.1×) |
| throw, a try/catch in every frame | 10 | 133,314 | 11,921 (11.2×) | 11,009 (12.1×) |
| throw, a try/catch in every frame | 25 | 311,953 | 23,933 (13.0×) | 21,898 (14.2×) |
| throw, a try/catch in every frame | 50 | 609,396 | 43,873 (13.9×) | 39,961 (15.2×) |

### Return values

These don't use the exception runtime, so every image measures the same.

| Error path | Frames | 72 MHz | 8 MHz |
| --- | ---: | ---: | ---: |
| `std::expected<int, error_code>` | 1 | 38 | 31 |
| `std::expected<int, error_code>` | 3 | 129 | 112 |
| `std::expected<int, error_code>` | 5 | 223 | 193 |
| `std::expected<int, error_code>` | 10 | 451 | 395 |
| `std::expected<int, error_code>` | 25 | 1,144 | 1,003 |
| `std::expected<int, error_code>` | 50 | 2,298 | 2,015 |
| `std::expected<int, std::string>` | 1 | 47 | 40 |
| `std::expected<int, std::string>` | 3 | 152 | 130 |
| `std::expected<int, std::string>` | 5 | 250 | 220 |
| `std::expected<int, std::string>` | 10 | 504 | 445 |
| `std::expected<int, std::string>` | 25 | 1,265 | 1,120 |
| `std::expected<int, std::string>` | 50 | 2,536 | 2,245 |
| `std::expected<int, two_strings>` | 1 | 346 | 207 |
| `std::expected<int, two_strings>` | 3 | 459 | 311 |
| `std::expected<int, two_strings>` | 5 | 581 | 415 |
| `std::expected<int, two_strings>` | 10 | 870 | 675 |
| `std::expected<int, two_strings>` | 25 | 1,748 | 1,455 |
| `std::expected<int, two_strings>` | 50 | 3,208 | 2,755 |
| `std::optional<int>` | 1 | 38 | 30 |
| `std::optional<int>` | 3 | 126 | 108 |
| `std::optional<int>` | 5 | 217 | 186 |
| `std::optional<int>` | 10 | 442 | 381 |
| `std::optional<int>` | 25 | 1,117 | 966 |
| `std::optional<int>` | 50 | 2,242 | 1,941 |

- **Each extra frame:** a throw costs 4,404 cycles at 72 MHz with libc++abi +
  libunwind, 537 with libexcept and 433 with nearpoint. Returning
  `std::expected<int, error_code>` costs 46.
- **`two_strings`:** at 1 frame, it costs about 300 cycles more than one
  string. Making the error zeroes its 24 bytes through picolibc's `bzero()`.
