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
results done, and read back. It prints a table for each path and clock, in
cycles, with one column per depth. The rows are grouped by runtime:
libc++abi + libunwind, then libexcept, then libexcept + nearpoint, then the
return value cases.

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

# Each image name's runtime, in the order the tables list them. The return
# value cases have no runtime, so their rows show only the case.
RUNTIMES = [
    ("toolchain", "libc++abi + libunwind"),
    ("libexcept", "libexcept"),
    ("nearpoint", "libexcept + nearpoint"),
    ("return_values", None),
]


def runtime_of(path: Path) -> tuple[int, str | None]:
    """Returns the image's place in the table order and its runtime."""
    for order, (key, runtime) in enumerate(RUNTIMES):
        if f"_{key}_" in path.name:
            return order, runtime
    return len(RUNTIMES), path.name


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

    images = sorted(args.images, key=lambda image: runtime_of(image)[0])
    runs = []
    with ConnectHelper.session_with_chosen_probe(
            unique_id=args.probe, target_override=args.target) as session:
        for image in images:
            clock_mhz, results = run_image(session, image, args.timeout)
            runs.append((clock_mhz, runtime_of(image)[1], results))

    for clock_mhz in sorted({clock for clock, _, _ in runs}, reverse=True):
        for path in ("error", "success"):
            print_table(path, clock_mhz,
                        [(runtime, results) for clock, runtime, results in runs
                         if clock == clock_mhz], args.stat)


def print_table(path: str, clock_mhz: int, runs, stat: str):
    """Prints one row per runtime and case, in the order they ran."""
    depths = sorted({result["depth"] for _, results in runs
                     for result in results})
    print(f"\n### {path.capitalize()} path at {clock_mhz} MHz\n")
    print("| Case | " + " | ".join(
        f"{depth} frame{'s' if depth > 1 else ''}" for depth in depths) + " |")
    print("| --- |" + " ---: |" * len(depths))
    for runtime, results in runs:
        cases = {}
        for result in results:
            if result["path"] == path:
                cases.setdefault(result["name"], {})[result["depth"]] = result
        for name, by_depth in cases.items():
            cells = []
            for depth in depths:
                result = by_depth.get(depth)
                if result is None:
                    cells.append("")
                elif result["correct"] == 0:
                    cells.append("failed")
                else:
                    cells.append(f"{result[stat]:,.0f}")
            label = f"{name}, {runtime}" if runtime else name
            print(f"| {label} | " + " | ".join(cells) + " |")


if __name__ == "__main__":
    main()
