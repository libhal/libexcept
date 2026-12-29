# Copyright 2024 - 2025 Khalil Estell and the libhal contributors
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

from conan import ConanFile
from conan.tools.cmake import CMake, CMakeToolchain, cmake_layout
from conan.tools.files import copy
from conan.tools.build import check_min_cppstd
from pathlib import Path

required_conan_version = ">=2.0.14"


class except_conan(ConanFile):
    name = "libexcept"
    license = "Apache-2.0"
    url = "https://github.com/conan-io/conan-center-index"
    homepage = "https://github.com/libhal/libexcept"
    description = (
        "Exception handling runtime support for the libhal ecosystem.")
    topics = ("exceptions", "error", "terminate", "unexpected")
    settings = "compiler", "build_type", "os", "arch"
    generators = "CMakeDeps", "VirtualBuildEnv"
    exports_sources = ("include/*", "tests/*", "LICENSE", "NOTICE",
                       "CMakeLists.txt", "runtime/*", "nearpoint/*",
                       "linker_scripts/*")

    @property
    def _min_cppstd(self):
        return "23"

    @property
    def _is_arm_cortex(self):
        return str(self.settings.arch).startswith("cortex-")

    def validate(self):
        if self.settings.get_safe("compiler.cppstd"):
            check_min_cppstd(self, self._min_cppstd)

    def layout(self):
        cmake_layout(self)

    # Link flags that every program using libexcept needs. package_info() gives
    # them to consumers, and generate() gives them to the tests, so the tests
    # link the same way.
    _link_flags = [
        # Type table entries are R_ARM_TARGET2 relocations, and the runtime
        # reads them as pc-relative. That is the default for GNU ld on
        # arm-none-eabi and for ld.lld run by clang, but ld.lld on its own
        # defaults to got-rel, and then no typed catch ever matches. See
        # get_current_type_info_from_filter() in runtime/armv7/exception.cpp.
        "-Wl,--target2=rel",
        # Route the C++ runtime's exception functions to libexcept.
        "-Wl,--wrap=__cxa_throw",
        "-Wl,--wrap=__cxa_rethrow",
        "-Wl,--wrap=__cxa_end_catch",
        "-Wl,--wrap=__cxa_begin_catch",
        "-Wl,--wrap=__cxa_end_cleanup",
        "-Wl,--wrap=_Unwind_Resume",
        "-Wl,--wrap=__cxa_uncaught_exceptions",
        # __wrap___cxa_throw() expects an exception from
        # __wrap___cxa_allocate_exception(), which readies the control
        # block. Without these, the C++ runtime's allocator runs instead,
        # and every throw terminates.
        "-Wl,--wrap=__cxa_allocate_exception",
        "-Wl,--wrap=__cxa_free_exception",
        "-Wl,--wrap=__cxa_call_unexpected",
        # The runtime reads the exception tables itself and never calls a
        # personality routine. Every table entry still references one, so
        # without these, the toolchain's personality routines and the
        # unwinder they call are linked in unused (about 6 kB on a
        # Cortex-M3). libunwind_wrappers.cpp provides the empty stubs.
        "-Wl,--wrap=__gxx_personality_v0",
        "-Wl,--wrap=__gcc_personality_v0",
        "-Wl,--wrap=__aeabi_unwind_cpp_pr0",
        "-Wl,--wrap=__aeabi_unwind_cpp_pr1",
        "-Wl,--wrap=__aeabi_unwind_cpp_pr2",
    ]

    @property
    def _qemu_machine(self):
        # A QEMU machine with the target's core, for the tests that run under
        # QEMU. netduino2 is an STM32F205 (Cortex-M3), which also runs
        # Cortex-M0 and M0+ code. netduinoplus2 is an STM32F405 (Cortex-M4F).
        machines = {
            "cortex-m0": "netduino2",
            "cortex-m0plus": "netduino2",
            "cortex-m1": "netduino2",
            "cortex-m3": "netduino2",
            "cortex-m4": "netduinoplus2",
            "cortex-m4f": "netduinoplus2",
        }
        return machines.get(str(self.settings.arch))

    def generate(self):
        toolchain = CMakeToolchain(self)
        if self._qemu_machine:
            toolchain.cache_variables["LIBEXCEPT_QEMU_MACHINE"] = (
                self._qemu_machine)
        toolchain.cache_variables["LIBEXCEPT_LINK_FLAGS"] = ";".join(
            self._link_flags)
        toolchain.generate()

    def build_requirements(self):
        self.tool_requires("cmake/[>=3.38.0 <5.0.0]")
        self.test_requires("boost-ext-ut/2.1.0")

    def build(self):
        cmake = CMake(self)
        cmake.configure()
        cmake.build()
        # Runs the Cortex-M tests through CMAKE_CROSSCOMPILING_EMULATOR, QEMU
        # by default when qemu-system-arm is installed. Skipped with
        # tools.build:skip_test.
        cmake.ctest(["--output-on-failure"])

    def package(self):
        copy(self,
             "LICENSE",
             dst=Path(self.package_folder) / "licenses",
             src=self.source_folder)
        copy(self,
             "NOTICE",
             dst=Path(self.package_folder) / "licenses",
             src=self.source_folder)
        copy(self,
             "*.h",
             dst=Path(self.package_folder) / "include",
             src=Path(self.source_folder) / "include")
        copy(self,
             "*.hpp",
             dst=Path(self.package_folder) / "include",
             src=Path(self.source_folder) / "include")
        copy(self,
             "*.ld",
             dst=Path(self.package_folder) / "linker_scripts",
             src=Path(self.source_folder) / "linker_scripts")
        # libexcept_nearpoint() and the linker it runs. See package_info().
        for pattern in ("*.cmake", "*.py"):
            copy(self,
                 pattern,
                 dst=Path(self.package_folder) / "lib" / "cmake" / "nearpoint",
                 src=Path(self.source_folder) / "nearpoint")

        cmake = CMake(self)
        cmake.install()

    def package_info(self):
        self.cpp_info.set_property("cmake_target_name", "libexcept::libexcept")
        # find_package(libexcept) includes this file, which defines
        # libexcept_nearpoint()
        self.cpp_info.set_property(
            "cmake_build_modules",
            ["lib/cmake/nearpoint/LibexceptNearpoint.cmake"])
        self.cpp_info.defines = ["LIBEXCEPT=1"]
        self.cpp_info.exelinkflags.extend([
            "-fexceptions",
            "-L" + str(Path(self.package_folder) / "linker_scripts"),
        ])
        self.cpp_info.exelinkflags.extend(self._link_flags)

        # CMakeLists.txt installs libexcept as loose object files, and Conan
        # creates the libexcept::libexcept target from this cpp_info. Object
        # files on the link line are always linked, which the __wrap_*
        # symbols need. CMake installs them under
        # lib/objects-<CONFIG>/<target>/<source path>.o, so search lib/
        # recursively.
        object_dir = Path(self.package_folder) / "lib"
        self.cpp_info.exelinkflags.extend(
            sorted(str(p) for p in object_dir.rglob("*")
                   if p.is_file() and p.suffix in (".o", ".obj")))
