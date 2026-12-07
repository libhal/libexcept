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

"""Runs error path benchmark images on an STM32F103 and prints a table.

Each image is flashed through a pyOCD debug probe, run until it marks its
results done, and read back. The table has one row per case and one column
per image, in cycles.

    python3 benchmarks/run.py build/MinSizeRel/benchmarks/benchmark_*_72mhz
"""

import argparse
import struct
import sys
import time
from pathlib import Path

from elftools.elf.elffile import ELFFile
from pyocd.core.helpers import ConnectHelper
from pyocd.flash.file_programmer import FileProgrammer

DONE_VALUE = 0xB0BA_CAFE
RESULT_SIZE = 28


def symbol_addresses(path: Path) -> dict[str, int]:
    with path.open("rb") as file:
        symbols = ELFFile(file).get_section_by_name(".symtab")
        return {symbol.name: symbol["st_value"]
                for symbol in symbols.iter_symbols()
                if symbol.name.startswith("libexcept_benchmark_")}


def read_string(target, address: int) -> str:
    data = bytes(target.read_memory_block8(address, 64))
    return data.split(b"\0", 1)[0].decode()


def run_image(session, path: Path, timeout: float) -> tuple[int, list[dict]]:
    """Flashes and runs one image, and returns its clock and results."""
    addresses = symbol_addresses(path)
    target = session.target
    FileProgrammer(session).program(str(path), file_format="elf")
    target.reset_and_halt()
    target.write32(addresses["libexcept_benchmark_done"], 0)
    target.resume()

    deadline = time.monotonic() + timeout
    while target.read32(addresses["libexcept_benchmark_done"]) != DONE_VALUE:
        if time.monotonic() > deadline:
            sys.exit(f"{path.name}: no results after {timeout} s")
        time.sleep(0.2)

    clock_mhz = target.read32(addresses["libexcept_benchmark_clock_mhz"])
    count = target.read32(addresses["libexcept_benchmark_result_count"])
    raw = bytes(target.read_memory_block8(
        addresses["libexcept_benchmark_results"], count * RESULT_SIZE))
    results = []
    for index in range(count):
        name, depth, success, correct, low, high, total = struct.unpack_from(
            "<7I", raw, index * RESULT_SIZE)
        results.append({
            "name": read_string(target, name),
            "depth": depth,
            "path": "success" if success else "error",
            "correct": correct,
            "min": low,
            "max": high,
            "mean": total / correct if correct else 0,
        })
    return clock_mhz, results


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("images", nargs="+", type=Path)
    parser.add_argument("--probe", help="the debug probe's unique ID")
    parser.add_argument("--target", default="stm32f103c8",
                        help="the pyOCD target (default: stm32f103c8)")
    parser.add_argument("--stat", choices=["min", "mean", "max"],
                        default="min", help="the column values (default: min)")
    parser.add_argument("--timeout", type=float, default=60,
                        help="seconds to wait for each image (default: 60)")
    args = parser.parse_args()

    columns = []
    with ConnectHelper.session_with_chosen_probe(
            unique_id=args.probe, target_override=args.target) as session:
        for image in args.images:
            clock_mhz, results = run_image(session, image, args.timeout)
            columns.append((f"{image.name} ({clock_mhz} MHz)", results))

    # One row per case, in the order the images ran them. An image without
    # the case leaves its cell empty.
    rows = {}
    for _, results in columns:
        for result in results:
            rows.setdefault(
                (result["path"], result["name"], result["depth"]), None)
    header = ["Path", "Case", "Frames"] + [title for title, _ in columns]
    print("| " + " | ".join(header) + " |")
    print("| --- | --- | ---: |" + " ---: |" * len(columns))
    for path in ("error", "success"):
        for row_path, name, depth in rows:
            if row_path != path:
                continue
            cells = [path, name, str(depth)]
            for _, results in columns:
                match = [r for r in results if (r["path"], r["name"],
                                                r["depth"]) == (path, name,
                                                                depth)]
                if not match:
                    cells.append("")
                elif match[0]["correct"] == 0:
                    cells.append("failed")
                else:
                    cells.append(f"{match[0][args.stat]:,.0f}")
            print("| " + " | ".join(cells) + " |")

if __name__ == "__main__":
    main()
