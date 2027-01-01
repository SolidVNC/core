#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
"""Link a program for the classic Mac OS with the linkers of mac-sdk.

CMake calls this script in place of a linker. Refer to cmake/old-mac.cmake.

    link-classic.py --sysroot DIR --target TRIPLE -o OUTPUT [--name NAME]
        [--creator CODE] [--size KB] FILE...

The environment variable CLANG gives the compiler for the start code. The
result is a MacBinary file.
"""
import argparse
import os
import subprocess
import sys
import tempfile

# The libraries of the system, in the sequence that the linkers need.
LIBRARIES = ("c++", "c++abi", "unwind", "macos", "c", "macrt")


def main():
    """Read the command line and start the linker."""
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--sysroot", required=True)
    parser.add_argument("--target", required=True)
    parser.add_argument("-o", dest="output", required=True)
    parser.add_argument("--name", help="the name in the Finder")
    parser.add_argument("--creator", default="????", help="the creator code of the program")
    parser.add_argument("--size", default="8192", help="the memory for the program, in KB")
    # CMake also gives compiler options, which the linkers do not know.
    options, others = parser.parse_known_args()
    objects = [item for item in others if not item.startswith("-")]

    is_68k = options.target.startswith("m68k")
    tools = os.path.join(options.sysroot, "tools", "link")
    libraries = os.path.join(options.sysroot, "lib", "m68k" if is_68k else "ppc")
    files = objects + [os.path.join(libraries, f"lib{name}.a") for name in LIBRARIES]
    name = options.name or os.path.splitext(os.path.basename(options.output))[0]
    arguments = ["-o", options.output, "--name", name, "--creator", options.creator, "--size", options.size]
    with tempfile.TemporaryDirectory() as directory:
        if is_68k:
            start = os.path.join(directory, "start.o")
            subprocess.run([os.environ["CLANG"], f"--target={options.target}", "-DMAC_LIBC", "-c",
                            os.path.join(tools, "start.S"), "-o", start], check=True)
            linker, files = "codelink.py", [start] + files
        else:
            linker, arguments = "peflink.py", arguments + ["--entry", "__crt_main"]
        return subprocess.run([sys.executable, os.path.join(tools, linker)] + arguments + files).returncode


if __name__ == "__main__":
    sys.exit(main())
