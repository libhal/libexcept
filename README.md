# libexcept

Modern C++ exception handling runtime built for performance and determinism. Features custom allocation control and optimized error propagation. Starting with ARM Cortex-M embedded systems, with plans to expand across all platforms.

> [!WARNING]
> 🚧 This repo is under construction 🚧

## Performance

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

At 72 MHz a throw takes 93.0% less time with libexcept (14.3× faster), and at
8 MHz 93.2% less (14.7× faster). At 72 MHz, flash wait states make throw
time move by up to ±150 cycles with where the code lands.

Size of the runtime in the same image:

| Runtime               |     Flash |   RAM |
| --------------------- | --------: | ----: |
| libc++abi + libunwind |   9,161 B | 525 B |
| libexcept             |   3,591 B | 196 B |

- **Flash** is the runtime's code and constant data. The toolchain runtime
  also pulls in picolibc's `free()` (164 B).
- **RAM** doesn't count the storage for exception objects. libc++abi's is
  mostly a 512 B emergency heap. libexcept's is mostly a 164 B thread-local
  control block.
- **Whole image:** 17,173 B with libc++abi + libunwind and 10,648 B with
  libexcept.
