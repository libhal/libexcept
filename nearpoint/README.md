# Nearpoint

> [!WARNING]
> Experimental. The table format and the CMake function may change.

To find the frame of each function a throw passes through, the runtime looks
up the function's entry in the exception index (`.ARM.exidx`) with a binary
search. Nearpoint replaces that search with a table that the linker builds.
The table splits the code into blocks, and each block's word gives the first
index entry in the block and how many entries start inside it. The runtime
guesses an entry from where the address falls in its block, then steps to
the right entry, usually in one or two steps.

Nearpoint also groups functions that have identical unwind entries. ld.lld
merges neighboring identical entries, so the index gets shorter.

## Using it

```cmake
find_package(libexcept REQUIRED)

add_executable(app main.cpp)
target_link_libraries(app PRIVATE libexcept::libexcept)
libexcept_nearpoint(app)                   # 512-byte blocks
# libexcept_nearpoint(app BLOCK_SIZE 256)  # a bigger table, faster lookups
```

It needs Clang with ld.lld, and Python 3 on the build machine. Windows hosts
aren't supported yet.

## How it works

ld.lld has no plugin interface. It ignores `-plugin`, and
`--load-pass-plugin` runs LLVM passes on IR before the index exists. So
`libexcept_nearpoint()` gives Clang a different linker with `--ld-path`:
`nearpoint_ld.py`, which runs ld.lld and does the rest as part of the same
link step:

1. It links with a symbol ordering file that groups functions by unwind
   entry, plus an object that holds a placeholder table.
2. It reads the output. If the output needs a different order or a larger
   table than the link used, it links again. It saves the order and table
   size next to the output (`<output>.nearpoint.json`), so a rebuild usually
   links once.
3. It fills in the table in the output and checks that every index entry's
   first and last address finds that entry.

The placeholder object isn't LTO bitcode. With LTO, an empty table in the
runtime would let LTO delete the nearpoint lookup code.

Steps that convert the output after the link, such as making a hex file,
see the finished table.
