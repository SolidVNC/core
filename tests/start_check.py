# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
"""Tell why a Windows program does not start.

Windows gives only an exit code when it cannot load a program. This script
shows that code, and each import that the system does not supply.

Usage: python start_check.py PROGRAM...
"""
import ctypes
import re
import subprocess
import sys


def imports(program):
    """Get the imports of a program from objdump.

    Parameters:
        program  The path of the program.

    Gives one (DLL name, function name) pair for each import.
    """
    listing = subprocess.run(["objdump", "-p", program], capture_output=True,
                             text=True, check=True).stdout
    dll = None
    for line in listing.splitlines():
        if match := re.search(r"DLL Name: (\S+)", line):
            dll = match[1]
        elif not line.strip():
            dll = None
        elif dll and (match := re.match(r"\s+[0-9a-f]+\s.*?([A-Za-z_?@$][\w?@$]*)\s*$", line)):
            yield dll, match[1]


def missing(program):
    """Find the imports of a program that this system does not have.

    Parameters:
        program  The path of the program.

    Gives one line of text for each missing DLL or function.
    """
    libraries = {}
    for dll, name in imports(program):
        if dll not in libraries:
            try:
                libraries[dll] = ctypes.WinDLL(dll)
            except OSError as error:
                libraries[dll] = None
                yield f"{dll}: {error}"
        if libraries[dll] and not hasattr(libraries[dll], name):
            yield f"{dll}: no function {name}"


for path in sys.argv[1:]:
    code = subprocess.run([path, "--help"], capture_output=True).returncode
    print(f"{path}: exit code {code & 0xFFFFFFFF:#010x}")
    for problem in missing(path):
        print(f"  {problem}")
