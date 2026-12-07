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

"""A linker for Clang's --ld-path that runs ld.lld and adds nearpoint.

The runtime finds a function's entry in the exception index (.ARM.exidx)
with a binary search. Nearpoint replaces the search with a table: the text is
split into blocks, and each block's word gives the first index entry in the
block and how many entries start inside it. The runtime guesses an entry from
where the address falls in its block, then steps to the right entry, usually
in one or two steps.

Each link here does the following:

1. Runs ld.lld with the caller's arguments, plus a symbol ordering file and
   an object that holds a placeholder table. The ordering file places
   functions with identical unwind entries next to each other, and ld.lld
   merges neighboring identical entries, so the index gets shorter.
2. Reads the output. If the order or the table size the output needs differs
   from what the link used, it saves both and links again. The order and
   size are kept next to the output, so a rebuild usually links once.
3. Writes the table into the output in place.

The table object defines the runtime's near_point_descriptor and
normal_table. It is not LTO bitcode, so LTO can't fold the table away while
it still holds the placeholder.

Usage, from Clang:
  clang++ --ld-path=<launcher> -Wl,--nearpoint-block-size=512 ...
where the launcher runs this script with --nearpoint-lld=<path to ld.lld>.
libexcept_nearpoint() in LibexceptNearpoint.cmake sets this up.
"""

import argparse
import bisect
import json
import shlex
import struct
import subprocess
import sys
from pathlib import Path

# Symbols that the runtime reads. See runtime/armv7/exception.cpp.
DESCRIPTOR_SYMBOL = "_ZN6except12__except_abi2v121near_point_descriptorE"
TABLE_SYMBOL = "_ZN6except12__except_abi2v112normal_tableE"
DATA_SYMBOL = "__libexcept_nearpoint_data"
TABLE_SECTION = ".rodata.libexcept_nearpoint"

EXIDX_CANTUNWIND = 1
# Bit 31 of an entry's second word marks unwind instructions stored inline
INLINE_ENTRY = 0x8000_0000

SHT_SYMTAB = 2
SHT_NOBITS = 8
STT_FUNC = 2


def fail(p_message):
    sys.stderr.write(f"nearpoint: error: {p_message}\n")
    sys.exit(1)


class LinkerArguments(argparse.ArgumentParser):
    """Parses the linker's arguments. Response files (@file) hold arguments
    split as a shell would, which is how Clang writes them."""

    def convert_arg_line_to_args(self, arg_line):
        return shlex.split(arg_line)


def parse_arguments(p_arguments):
    """Returns this script's options and the arguments for ld.lld.

    Every argument that isn't a --nearpoint option goes to ld.lld unchanged.
    Neither parser has -h, since ld.lld uses -h for the shared object name.
    """
    parser = LinkerArguments(prog="nearpoint", add_help=False,
                             allow_abbrev=False, fromfile_prefix_chars="@")
    parser.add_argument("--nearpoint-lld", type=Path, required=True,
                        help="the ld.lld to run")
    parser.add_argument("--nearpoint-block-size", type=lambda p: int(p, 0),
                        default=512,
                        help="bytes of code per table word, a power of two "
                        "of 16 or more (default: 512)")
    options, lld_arguments = parser.parse_known_args(p_arguments)
    block_size = options.nearpoint_block_size
    if block_size < 16 or block_size & (block_size - 1):
        parser.error("--nearpoint-block-size must be a power of two, 16 or "
                     "more")

    output_parser = argparse.ArgumentParser(prog="nearpoint", add_help=False,
                                            allow_abbrev=False)
    output_parser.add_argument("-o", "--output", type=Path, required=True)
    output, _ = output_parser.parse_known_args(lld_arguments)
    return options, output.output, lld_arguments


class Elf:
    """The parts of a 32-bit little-endian ELF image that nearpoint reads"""

    def __init__(self, p_path):
        self.data = bytearray(p_path.read_bytes())
        is_elf32_lsb = (self.data[:4] == b"\x7fELF" and self.data[4] == 1
                        and self.data[5] == 1)
        if not is_elf32_lsb:
            fail(f"{p_path} is not a 32-bit little-endian ELF file")
        shoff, = struct.unpack_from("<I", self.data, 0x20)
        shentsize, shnum = struct.unpack_from("<HH", self.data, 0x2E)
        self.sections = []
        for i in range(shnum):
            fields = struct.unpack_from("<10I", self.data,
                                        shoff + (i * shentsize))
            self.sections.append({
                "type": fields[1], "addr": fields[3], "offset": fields[4],
                "size": fields[5], "link": fields[6], "entsize": fields[9],
            })
        self.symbols = self._read_symbols()

    def _read_symbols(self):
        symtab = next((s for s in self.sections if s["type"] == SHT_SYMTAB),
                      None)
        if symtab is None:
            fail("the output has no symbol table; don't strip it at link time")
        strtab = self.sections[symtab["link"]]
        symbols = []
        for i in range(symtab["size"] // symtab["entsize"]):
            name, value, size, info, _, _ = struct.unpack_from(
                "<IIIBBH", self.data, symtab["offset"] + i * 16)
            start = strtab["offset"] + name
            end = self.data.index(0, start)
            symbols.append((self.data[start:end].decode(), value, size,
                            info & 0xF))
        return symbols

    def symbol(self, p_name):
        for name, value, _, _ in self.symbols:
            if name == p_name:
                return value
        fail(f"the output has no symbol {p_name}")
        return 0

    def file_offset(self, p_address):
        for section in self.sections:
            if (section["type"] != SHT_NOBITS and section["addr"] != 0
                    and section["addr"] <= p_address
                    < section["addr"] + section["size"]):
                return section["offset"] + (p_address - section["addr"])
        fail(f"address {p_address:#x} is not in the output's file contents")
        return 0

    def word(self, p_address):
        offset = self.file_offset(p_address)
        return struct.unpack_from("<I", self.data, offset)[0]


def prel31(p_word, p_place):
    offset = p_word & 0x7FFF_FFFF
    if offset & 0x4000_0000:
        offset -= 0x8000_0000
    return (p_place + offset) & 0xFFFF_FFFF


def read_index(p_elf):
    """Each index entry's function address and second word"""
    start = p_elf.symbol("__exidx_start")
    end = p_elf.symbol("__exidx_end")
    entries = []
    for place in range(start, end, 8):
        entries.append((prel31(p_elf.word(place), place),
                        p_elf.word(place + 4)))
    if len(entries) < 2:
        fail("the exception index has fewer than two entries")
    return entries


def function_order(p_elf, p_entries):
    """Function names, grouped by the index entry that covers each function

    Functions with EXIDX_CANTUNWIND come first, then each group of identical
    inline entries, largest group first, then the functions with their own
    unwind table, in address order. Within a group, functions keep their
    address order, so the order a link used comes back unchanged once every
    group is together.
    """
    starts = [address for address, _ in p_entries]
    groups = {}
    functions = sorted((value & ~1, name) for name, value, size, kind
                       in p_elf.symbols if kind == STT_FUNC and size > 0)
    for address, name in functions:
        if not starts[0] <= address < starts[-1]:
            continue
        index = bisect.bisect_right(starts, address) - 1
        second_word = p_entries[index][1]
        if second_word == EXIDX_CANTUNWIND:
            key = (0, 0, 0)
        elif second_word & INLINE_ENTRY:
            key = (1, 0, second_word)
        else:
            key = (2, address, 0)
        groups.setdefault(key, []).append(name)

    def rank(p_key):
        kind, address, word = p_key
        return (kind, -len(groups[p_key]) if kind == 1 else 0, address, word)

    return [name for key in sorted(groups, key=rank) for name in groups[key]]


def blocks_needed(p_entries, p_power):
    return ((p_entries[-1][0] - p_entries[0][0]) >> p_power) + 1


def build_table(p_entries, p_power, p_blocks):
    """The descriptor words and each block's (first entry << power) | count"""
    starts = [address for address, _ in p_entries]
    size = 1 << p_power
    table = []
    for block in range(p_blocks):
        low = starts[0] + (block * size)
        first = max(bisect.bisect_right(starts, low) - 1, 0)
        count = bisect.bisect_left(starts, low + size) - bisect.bisect_right(
            starts, low)
        if count >= size or first >= (1 << (32 - p_power)):
            fail(f"a block of {size} bytes can't hold its entries; "
                 "use a larger block size")
        table.append((first << p_power) | count)
    return [p_power, starts[0]], table


def check_table(p_entries, p_descriptor, p_table):
    """Looks up the first and last halfword of every entry, as the runtime
    does in get_index_entry_near_point(), and fails if a lookup finds the
    wrong entry. Returns the most steps a lookup took."""
    starts = [address for address, _ in p_entries]
    power, offset = p_descriptor
    mask = (1 << power) - 1
    worst = 0

    def lookup(p_pc):
        relative = p_pc - offset
        info = p_table[relative >> power]
        guess = (info >> power) + (((relative & mask) * (info & mask)) >> power)
        steps = 0
        if guess >= len(starts):
            return None, steps
        if p_pc < starts[guess]:
            while guess > 0 and starts[guess] > p_pc:
                guess -= 1
                steps += 1
        else:
            while guess + 1 < len(starts) and starts[guess + 1] <= p_pc:
                guess += 1
                steps += 1
        return guess, steps

    for index in range(len(starts) - 1):
        for pc in (starts[index], starts[index + 1] - 2):
            found, steps = lookup(pc)
            if found != index:
                fail(f"the table finds entry {found} for {pc:#x}, "
                     f"not entry {index}")
            worst = max(worst, steps)
    return worst


def write_table_object(p_path, p_blocks):
    """A relocatable object with the table in TABLE_SECTION:

      near_point_descriptor: { &data[0], 2 }        (a std::span)
      normal_table:          { &data[2], p_blocks }  (a std::span)
      data:                  2 + p_blocks words, all zero

    With zero blocks, normal_table is empty and the runtime keeps its binary
    search. The object has no .ARM.attributes, so it doesn't change how
    ld.lld treats the target's architecture.
    """
    data_offset = 16
    contents = struct.pack("<4I", data_offset, 2, data_offset + 8, p_blocks)
    contents += bytes(4 * (2 + p_blocks))

    # Each R_ARM_ABS32 (2) points at the section symbol (1). REL relocations
    # keep their addends in the contents, above.
    relocations = struct.pack("<4I", 0, (1 << 8) | 2, 8, (1 << 8) | 2)

    strtab = b"\0"
    names = {}
    for name in (DESCRIPTOR_SYMBOL, TABLE_SYMBOL, DATA_SYMBOL):
        names[name] = len(strtab)
        strtab += name.encode() + b"\0"
    global_object = (1 << 4) | 1  # STB_GLOBAL, STT_OBJECT
    symbols = bytes(16)
    symbols += struct.pack("<IIIBBH", 0, 0, 0, 3, 0, 1)  # STT_SECTION, local
    symbols += struct.pack("<IIIBBH", names[DESCRIPTOR_SYMBOL], 0, 8,
                           global_object, 0, 1)
    symbols += struct.pack("<IIIBBH", names[TABLE_SYMBOL], 8, 8,
                           global_object, 0, 1)
    symbols += struct.pack("<IIIBBH", names[DATA_SYMBOL], data_offset,
                           4 * (2 + p_blocks), global_object, 0, 1)

    shstrtab = b"\0"
    section_names = {}
    for name in (TABLE_SECTION, ".rel" + TABLE_SECTION, ".symtab", ".strtab",
                 ".shstrtab"):
        section_names[name] = len(shstrtab)
        shstrtab += name.encode() + b"\0"

    body = b""
    offsets = []
    for blob in (contents, relocations, symbols, strtab, shstrtab):
        body += bytes(-len(body) % 4)
        offsets.append(52 + len(body))
        body += blob
    body += bytes(-len(body) % 4)
    section_headers_offset = 52 + len(body)

    def header(p_name, p_type, p_flags, p_index, p_size, p_link, p_info,
               p_align, p_entsize):
        return struct.pack("<10I", section_names[p_name], p_type, p_flags, 0,
                           offsets[p_index], p_size, p_link, p_info, p_align,
                           p_entsize)

    section_headers = bytes(40)
    section_headers += header(TABLE_SECTION, 1, 2, 0, len(contents), 0, 0, 4, 0)
    section_headers += header(".rel" + TABLE_SECTION, 9, 0x40, 1,
                              len(relocations), 3, 1, 4, 8)
    section_headers += header(".symtab", 2, 0, 2, len(symbols), 4, 2, 4, 16)
    section_headers += header(".strtab", 3, 0, 3, len(strtab), 0, 0, 1, 0)
    section_headers += header(".shstrtab", 3, 0, 4, len(shstrtab), 0, 0, 1, 0)

    elf_header = b"\x7fELF" + bytes([1, 1, 1]) + bytes(9)
    elf_header += struct.pack("<HHIIIIIHHHHHH", 1, 40, 1, 0, 0,
                              section_headers_offset, 0x0500_0000, 52, 0, 0,
                              40, 6, 5)
    p_path.write_bytes(elf_header + body + section_headers)


def main():
    options, output, lld_arguments = parse_arguments(sys.argv[1:])
    block_size = options.nearpoint_block_size
    power = block_size.bit_length() - 1

    state_path = output.with_name(output.name + ".nearpoint.json")
    order_path = output.with_name(output.name + ".nearpoint-order.txt")
    object_path = output.with_name(output.name + ".nearpoint.o")
    try:
        state = json.loads(state_path.read_text(encoding="utf-8"))
        if state.get("block_size") != block_size:
            raise ValueError
    except (OSError, ValueError):
        state = {"block_size": block_size, "blocks": 0, "order": []}

    # The first link without saved state can't know the order, and the
    # second can be off by the functions it adds or the table it grows, so
    # three links are always enough.
    for _ in range(3):
        order_path.write_text("".join(name + "\n" for name in state["order"]),
                              encoding="utf-8")
        write_table_object(object_path, state["blocks"])
        result = subprocess.run([options.nearpoint_lld, *lld_arguments,
                                 object_path,
                                 f"--symbol-ordering-file={order_path}",
                                 "--no-warn-symbol-ordering"], check=False)
        if result.returncode != 0:
            return result.returncode

        elf = Elf(output)
        entries = read_index(elf)
        order = function_order(elf, entries)
        blocks = blocks_needed(entries, power)
        if order == state["order"] and blocks <= state["blocks"]:
            break
        state = {"block_size": block_size, "blocks": blocks, "order": order}
        state_path.write_text(json.dumps(state, indent=0), encoding="utf-8")
    else:
        fail("the function order did not settle after three links")

    descriptor, table = build_table(entries, power, state["blocks"])
    check_table(entries, descriptor, table)
    data = elf.file_offset(elf.symbol(DATA_SYMBOL))
    struct.pack_into(f"<{len(descriptor) + len(table)}I", elf.data, data,
                     *descriptor, *table)
    output.write_bytes(elf.data)
    return 0

if __name__ == "__main__":
    sys.exit(main())
