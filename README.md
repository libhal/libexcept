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

Measured on an STM32F103 (Cortex-M3) with LLVM 23, `MinSizeRel` and LTO, in
the libhal-arm-mcu blank demo. The benchmark throws `hal::io_error` and
catches it four frames up, running two destructors on the way. Both runtimes
allocate exceptions from the same two static slots, so the numbers differ
only in the runtime.

Cycles per throw (the minimum of 1,000 throws):

| Runtime                         | 72 MHz | 8 MHz  |
| ------------------------------- | -----: | -----: |
| libc++abi + libunwind (LLVM 23) | 61,281 | 42,704 |
| libexcept                       |  4,300 |  2,910 |
| libexcept + nearpoint           |  4,059 |  2,609 |

At 72 MHz a throw takes 93.0% less time with libexcept (14.3× faster), and at
8 MHz 93.2% less (14.7× faster). With [nearpoint](nearpoint/README.md), it's
93.4% less (15.1× faster) at 72 MHz and 93.9% less (16.4× faster) at 8 MHz. At 72 MHz, flash wait states make throw
time move by up to ±150 cycles with where the code lands.

Size of the runtime in the same image:

| Runtime               |     Flash |   RAM |
| --------------------- | --------: | ----: |
| libc++abi + libunwind |   9,161 B | 525 B |
| libexcept             |   3,591 B | 196 B |
| libexcept + nearpoint |   3,831 B | 196 B |

- **Flash** is the runtime's code and constant data. The toolchain runtime
  also pulls in picolibc's `free()` (164 B).
- **RAM** doesn't count the storage for exception objects. libc++abi's is
  mostly a 512 B emergency heap. libexcept's is mostly a 164 B thread-local
  control block.
- **Nearpoint:** 3,751 B of runtime code and data plus the 80 B table, which
  sits in flash.
- **Whole image:** 17,173 B with libc++abi + libunwind, 10,648 B with
  libexcept and 10,720 B with nearpoint. Nearpoint's table is partly paid for
  by a shorter exception index: 22 entries against 44.

### Compared with return values

An error travelling up 1, 10 and 50 frames, with a destructor in every frame,
in cycles at 72 MHz. The return value frames check the result and pass the
error up, built with `-fno-exceptions`. The success path runs the same frames
when nothing fails.

| Case | 1 frame | 10 frames | 50 frames |
| --- | ---: | ---: | ---: |
| libc++abi + libunwind, error | 45,048 | 194,405 | 858,210 |
| libc++abi + libunwind, success | 44 | 413 | 2,058 |
| libexcept, error | 3,688 | 12,373 | 50,982 |
| libexcept, success | 44 | 413 | 2,058 |
| libexcept + nearpoint, error | 3,147 | 10,470 | 42,835 |
| libexcept + nearpoint, success | 48 | 419 | 2,064 |
| `std::expected<int, error_code>`, error | 46 | 529 | 2,669 |
| `std::expected<int, error_code>`, success | 48 | 554 | 2,794 |

- **Error path:** at 10 and 50 frames, a libexcept throw costs 19–23× as much
  as returning `std::expected`, 16–20× with nearpoint, and 322–367× with
  libc++abi + libunwind. At 1 frame the throw's fixed cost dominates: 80×
  with libexcept.
- **Success path:** exceptions cost nothing at run time, while each
  `std::expected` frame checks its result: 41 cycles per frame against 56.
- **Break-even:** exceptions win on the success path and lose on the error
  path, so which takes less total time depends on how often calls fail. See
  [Break-even](#break-even) for the calculation.
- **Index size:** the benchmark's exception index has 443–525 entries, closer
  to a real application's. libexcept's lookup searches it, so a bigger index costs
  more per frame. Nearpoint's lookup doesn't search, so its time doesn't
  depend on the index size.
- **Flash per frame:** 98 B for a frame with a destructor that exceptions
  unwind, 72 B for the same frame returning `std::expected`. Without
  destructors it's 39 B against 58 B, because ld.lld merges the frames'
  identical index entries, or 46 B when no two frames unwind the same way.

### Break-even

A call here is the whole 10-frame chain with a destructor in every frame. If
one call in every _k_ fails, the other _k_ − 1 succeed, so the total time for
those _k_ calls is:

- exceptions: (_k_ − 1) × _S_<sub>exc</sub> + _E_<sub>exc</sub>
- `std::expected`: (_k_ − 1) × _S_<sub>exp</sub> + _E_<sub>exp</sub>

_S_ is the cycles for a call that succeeds and _E_ for one that fails.
Exceptions take less total time when:

(_k_ − 1) × (_S_<sub>exp</sub> − _S_<sub>exc</sub>) > _E_<sub>exc</sub> − _E_<sub>exp</sub>

That is, when _k_ − 1 is more than the extra cost of one failure divided by
the saving on one success.

The inputs, in cycles, come from the 10-frame column of the "+ destructor"
rows in the [benchmark results](benchmarks/README.md#results):

| Runtime | Error, 72 MHz | Success, 72 MHz | Error, 8 MHz | Success, 8 MHz |
| --- | ---: | ---: | ---: | ---: |
| libc++abi + libunwind | 194,405 | 413 | 123,041 | 359 |
| libexcept | 12,373 | 413 | 7,772 | 359 |
| libexcept + nearpoint | 10,470 | 419 | 6,623 | 360 |
| `std::expected<int, error_code>` | 529 | 554 | 473 | 502 |

The benchmark's success tables show the libexcept image. The other exception
images run the same code on the success path; nearpoint's times are from its
own image.

Each break-even comes from two subtractions and one division:

- **Extra per failure** = exception error − `std::expected` error
- **Saved per success** = `std::expected` success − exception success
- **Ratio** = extra per failure ÷ saved per success: how many successes it
  takes to pay for one failure. The break-even is one call in ratio + 1.

| Runtime | Clock | Extra per failure | Saved per success | Ratio | Break-even |
| --- | --- | ---: | ---: | ---: | ---: |
| libc++abi + libunwind | 72 MHz | 194,405 − 529 = 193,876 | 554 − 413 = 141 | 1,375 | 1 call in 1,376 |
| libc++abi + libunwind | 8 MHz | 123,041 − 473 = 122,568 | 502 − 359 = 143 | 857 | 1 call in 858 |
| libexcept | 72 MHz | 12,373 − 529 = 11,844 | 554 − 413 = 141 | 84 | 1 call in 85 |
| libexcept | 8 MHz | 7,772 − 473 = 7,299 | 502 − 359 = 143 | 51 | 1 call in 52 |
| libexcept + nearpoint | 72 MHz | 10,470 − 529 = 9,941 | 554 − 419 = 135 | 73.6 | about 1 call in 75 |
| libexcept + nearpoint | 8 MHz | 6,623 − 473 = 6,150 | 502 − 360 = 142 | 43.3 | about 1 call in 44 |

For example, with libexcept at 72 MHz: if 1 call in 100 fails, the 99 calls
that succeed save 99 × 141 = 13,959 cycles, more than the 11,844 the one
failure costs. If 1 call in 50 fails, the 49 successes save only 6,909.

**Clock speed:** at 72 MHz each STM32F103 flash read takes two extra cycles
(wait states). The throw reads the unwind tables from flash, so it slows down
more than the `std::expected` checks do, and the break-even moves from about
1 call in 50 at 8 MHz to 1 in 85 at 72 MHz.

Deeper chains tolerate more failures, because the saving on success grows
with every frame. With libexcept at 72 MHz, the same calculation gives about
1 call in 912 at 1 frame ((3,688 − 46) ÷ (48 − 44) = 910.5) and 1 call in 67
at 50 frames ((50,982 − 2,669) ÷ (2,794 − 2,058) = 65.6).
