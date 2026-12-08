# libexcept

Modern C++ exception handling runtime built for performance and determinism. Features custom allocation control and optimized error propagation. Starting with ARM Cortex-M embedded systems, with plans to expand across all platforms.

> [!WARNING]
> 🚧 This repo is under construction 🚧

## Performance

**Exceptions can beat `std::expected` on total time.** A call that succeeds
costs nothing extra with exceptions, while every `std::expected` frame checks
its result. In our tests on an STM32F103 (Cortex-M3), with a destructor in
every frame and 10 frames deep, libexcept took less total time than
`std::expected` as long as fewer than about 1 call in 50 to 85 failed. Where
in that range depends on the clock speed. See [Break-even](#break-even) for
the calculation and the data behind it.

### How it was measured

Every number comes from an STM32F103 (Arm Cortex-M3), built with LLVM 23,
`MinSizeRel` and LTO.

- **Cycles:** the chip's DWT cycle counter times each case in CPU cycles, and
  the tables give the minimum of many runs. To turn cycles into time, divide
  by the clock in MHz: 4,300 cycles at 72 MHz is 60 µs.
- **Two clock speeds:** 72 MHz is the chip's top speed. There, every read
  from flash waits two extra cycles (wait states). 8 MHz is the speed out of
  reset, with no waiting.
- **Sizes** are in bytes.

The numbers come from two benchmarks:

| Benchmark | What it does | Exception storage | Used in |
| --- | --- | --- | --- |
| Throw benchmark, in the libhal-arm-mcu blank demo | Throws `hal::io_error` and catches it four frames up, running two destructors | Two static slots | [Throw speed and runtime size](#throw-speed-and-runtime-size) |
| [Error path benchmark](benchmarks/README.md) | Carries an error up 1 to 50 frames, either thrown or returned in a `std::expected` | `malloc()` | [Compared with `std::expected`](#compared-with-stdexpected), [Break-even](#break-even) |

A throw in the error path benchmark costs more than one in the throw
benchmark. It goes through more frames, allocates with `malloc()`, and
searches a bigger exception index: 256 filler functions grow the index to
443–525 entries, closer to a real application's. libexcept's lookup searches
the index, so a bigger index costs more per frame. Nearpoint's lookup doesn't
search, so its time doesn't depend on the index size.

### Throw speed and runtime size

The throw benchmark, with each runtime linked into the same image:

| Runtime | One throw at 72 MHz (cycles) | One throw at 8 MHz (cycles) | Flash (bytes) | RAM (bytes) |
| --- | ---: | ---: | ---: | ---: |
| libc++abi + libunwind (LLVM 23) | 61,281 | 42,704 | 9,161 | 525 |
| libexcept | 4,300 | 2,910 | 3,591 | 196 |
| libexcept + nearpoint | 4,059 | 2,609 | 3,831 | 196 |

- **Speed:** a throw is 14.3× faster with libexcept at 72 MHz and 14.7× faster
  at 8 MHz. With [nearpoint](nearpoint/README.md), it's 15.1× and 16.4×
  faster. At 72 MHz, where the code lands in flash moves a throw by up to
  ±150 cycles.
- **Flash** is the runtime's code and constant data. libc++abi + libunwind
  also pulls in picolibc's `free()` (164 bytes). Nearpoint's figure is
  3,751 bytes of runtime plus its 80-byte table.
- **RAM** is the runtime's own state, without the storage for exception
  objects. libc++abi's 525 bytes are mostly a 512-byte emergency heap.
  libexcept's 196 bytes are mostly a 164-byte thread-local control block.
- **Whole image:** 17,173 bytes with libc++abi + libunwind, 10,648 with
  libexcept and 10,720 with nearpoint. Nearpoint's table is partly paid for by
  a shorter exception index: 22 entries against 44.

### Compared with `std::expected`

The error path benchmark at 72 MHz, with a destructor in every frame. The
`std::expected<int, error_code>` frames check the result and pass the error
up, built with `-fno-exceptions`. The
[benchmark results](benchmarks/README.md#results) have the 8 MHz numbers and
more cases.

A call that fails (cycles):

| Runtime | 1 frame | 10 frames | 50 frames |
| --- | ---: | ---: | ---: |
| libc++abi + libunwind | 45,048 | 194,405 | 858,210 |
| libexcept | 3,688 | 12,373 | 50,982 |
| libexcept + nearpoint | 3,147 | 10,470 | 42,835 |
| `std::expected<int, error_code>` | 46 | 529 | 2,669 |

A call that succeeds (cycles):

| Runtime | 1 frame | 10 frames | 50 frames |
| --- | ---: | ---: | ---: |
| libc++abi + libunwind | 44 | 413 | 2,058 |
| libexcept | 44 | 413 | 2,058 |
| libexcept + nearpoint | 48 | 419 | 2,064 |
| `std::expected<int, error_code>` | 48 | 554 | 2,794 |

- **Failing:** at 10 and 50 frames, a libexcept throw costs 19–23× as much as
  returning `std::expected`, 16–20× with nearpoint, and 322–367× with
  libc++abi + libunwind. At 1 frame the throw's fixed cost dominates: 80×
  with libexcept.
- **Succeeding:** exceptions add nothing, while each `std::expected` frame
  checks its result: 41 cycles per frame against 56. The succeeding calls run
  the same code with every exception runtime.
- **Flash per frame:** 98 bytes for a frame with a destructor that exceptions
  unwind, 72 bytes for the same frame returning `std::expected`. Without
  destructors it's 39 bytes against 58, because ld.lld merges the frames'
  identical index entries, or 46 bytes when no two frames unwind the same
  way.

### Break-even

Exceptions take less time when a call succeeds and more when it fails, so
which is faster in total depends on how often calls fail. Say one call in
every _k_ fails and the other _k_ − 1 succeed. Exceptions take less total
time when the successes save more than the failure costs:

(_k_ − 1) × saved per success > extra per failure

So _k_ must be more than (extra per failure ÷ saved per success) + 1. Both
are measured against `std::expected`, the last row of each table:

- **Extra per failure** = the runtime's failing call − `std::expected`'s
  failing call
- **Saved per success** = `std::expected`'s succeeding call − the runtime's
  succeeding call

The tables use the 10-frame calls from
[Compared with `std::expected`](#compared-with-stdexpected), with a destructor
in every frame. The break-even is rounded to the nearest whole call.

At 72 MHz:

| Runtime | Failing call (cycles) | Succeeding call (cycles) | Extra per failure (cycles) | Saved per success (cycles) | Break-even |
| --- | ---: | ---: | ---: | ---: | ---: |
| libc++abi + libunwind | 194,405 | 413 | 193,876 | 141 | 1 call in 1,376 |
| libexcept | 12,373 | 413 | 11,844 | 141 | 1 call in 85 |
| libexcept + nearpoint | 10,470 | 419 | 9,941 | 135 | 1 call in 75 |
| `std::expected<int, error_code>` | 529 | 554 | — | — | — |

At 8 MHz:

| Runtime | Failing call (cycles) | Succeeding call (cycles) | Extra per failure (cycles) | Saved per success (cycles) | Break-even |
| --- | ---: | ---: | ---: | ---: | ---: |
| libc++abi + libunwind | 123,041 | 359 | 122,568 | 143 | 1 call in 858 |
| libexcept | 7,772 | 359 | 7,299 | 143 | 1 call in 52 |
| libexcept + nearpoint | 6,623 | 360 | 6,150 | 142 | 1 call in 44 |
| `std::expected<int, error_code>` | 473 | 502 | — | — | — |

For example, libexcept at 72 MHz: a failure costs 12,373 − 529 = 11,844
extra cycles, and a success saves 554 − 413 = 141. Since 11,844 ÷ 141 = 84,
it takes 84 successes to pay for one failure, so the break-even is 1 call in
85. If 1 call in 100 fails, the 99 successes save 99 × 141 = 13,959 cycles,
more than the failure costs. If 1 call in 50 fails, the 49 successes save
only 6,909.

**Clock speed:** at 72 MHz the throw slows down more than the
`std::expected` checks do, because it reads unwind tables from flash, and
each flash read waits two cycles. So the break-even moves from 1 call in 52
at 8 MHz to 1 in 85 at 72 MHz.

**Depth:** deeper chains tolerate more failures, because the saving grows with
every frame while much of a throw's cost is fixed. libexcept's break-even,
from the same calculation:

| Frames | 72 MHz | 8 MHz |
| ---: | ---: | ---: |
| 1 | 1 call in 912 | 1 call in 755 |
| 10 | 1 call in 85 | 1 call in 52 |
| 50 | 1 call in 67 | 1 call in 40 |

At 1 frame the succeeding calls differ by only 3 to 4 cycles, so that row
moves a lot with small changes in timing.
