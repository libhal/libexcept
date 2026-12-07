#!/usr/bin/env python3
# Copyright 2026 Khalil Estell and the libhal contributors
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#      http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

"""Prints the flash that each chain of benchmark frames takes.

A chain is the 50 functions of one case, such as throw_frame<1..50, true>.
Its size is the functions' code plus their unwind data: the exception index
entries that start inside them (8 bytes each) and the .ARM.extab data those
entries point to, which holds the unwind instructions and the LSDA.

    python3 benchmarks/code_size.py build/MinSizeRel/benchmarks/*_8mhz
"""

import argparse
import re
import shutil
import struct
import subprocess
from collections import defaultdict
from pathlib import Path

from elftools.elf.elffile import ELFFile

FRAME = re.compile(r"(\w+_frame)<(\d+)(?:, (.*))?>\(int\)$")


def demangle(names: list[str]) -> list[str]:
    tool = shutil.which("llvm-cxxfilt") or shutil.which("c++filt")
    output = subprocess.run([tool], input="\n".join(names),
                            capture_output=True, text=True, check=True)
    return output.stdout.splitlines()


def prel31(word: int, address: int) -> int:
    offset = word & 0x7FFF_FFFF
    if offset & 0x4000_0000:
        offset -= 0x8000_0000
    return (address + offset) & 0xFFFF_FFFF


def index_entries(elf) -> list[tuple[int, int | None]]:
    """Returns each index entry's function address and its extab address."""
    section = elf.get_section_by_name(".ARM.exidx")
    data, base = section.data(), section["sh_addr"]
    entries = []
    for offset in range(0, len(data), 8):
        function, word = struct.unpack_from("<II", data, offset)
        address = base + offset
        # 1 is "can't unwind", and a set top bit means the instructions are
        # inline. Anything else points into .ARM.extab.
        extab = None if (word == 1 or word & 0x8000_0000) else prel31(
            word, address + 4)
        entries.append((prel31(function, address), extab))
    return entries


def extab_sizes(elf, entries) -> dict[int, int]:
    """Each extab entry's size: the distance to the next one."""
    section = elf.get_section_by_name(".ARM.extab")
    if section is None:
        return {}
    end = section["sh_addr"] + section["sh_size"]
    starts = sorted({extab for _, extab in entries if extab is not None})
    return {start: (starts[i + 1] if i + 1 < len(starts) else end) - start
            for i, start in enumerate(starts)}


def chain_sizes(path: Path) -> dict[str, list[int]]:
    """Returns [code, index, extab, function count] for each chain."""
    with path.open("rb") as file:
        elf = ELFFile(file)
        functions = [(symbol.name, symbol["st_value"] & ~1, symbol["st_size"])
                     for symbol in elf.get_section_by_name(".symtab")
                     .iter_symbols()
                     if symbol["st_info"]["type"] == "STT_FUNC"
                     and "_frame" in symbol.name]
        entries = index_entries(elf)
        extab = extab_sizes(elf, entries)

    chains = defaultdict(lambda: [0, 0, 0, 0])
    names = demangle([name for name, _, _ in functions])
    for name, (_, start, size) in zip(names, functions):
        match = FRAME.search(name.replace("(anonymous namespace)::", ""))
        if not match:
            continue
        kind, arguments = match.group(1), match.group(3)
        key = f"{kind}<{arguments}>" if arguments else kind
        key = key.replace("benchmark::", "").replace(
            "std::__2::basic_string<char, std::__2::char_traits<char>, "
            "std::__2::allocator<char>>", "std::string")
        chain = chains[key]
        chain[0] += size
        chain[3] += 1
        for function, extab_address in entries:
            if start <= function < start + size:
                chain[1] += 8
                if extab_address is not None:
                    chain[2] += extab.get(extab_address, 0)
    return chains


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("images", nargs="+", type=Path)
    args = parser.parse_args()

    print("| Image | Chain | Code | Index | Extab | Total | Per frame |")
    print("| --- | --- | ---: | ---: | ---: | ---: | ---: |")
    for image in args.images:
        for key, (code, index, extab, count) in sorted(
                chain_sizes(image).items()):
            total = code + index + extab
            print(f"| {image.name} | `{key}` | {code:,} | {index:,} | "
                  f"{extab:,} | {total:,} | {total / count:.0f} |")


if __name__ == "__main__":
    main()
