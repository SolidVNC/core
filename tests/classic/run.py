#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
"""Run test programs for the classic Mac OS in the simulators of clang-retro.

The simulators supply a small part of the Toolbox. This script gives them more
memory, a heap that uses released blocks again, and the functions that only
our programs use. Refer to docs/testing.md.

usage: run.py [--sysroot DIR] [--data DIR] [--timeout SECONDS] program.bin...
"""
import argparse
import atexit
import concurrent.futures
import importlib.util
import os
import pathlib
import subprocess
import sys
import threading
import time

MEGABYTE = 1 << 20


def is_powerpc(program):
    """Tell if a program is for PowerPC.

    program  The path of the MacBinary file.
    """
    with open(program, "rb") as file:
        return file.read(132)[128:] == b"Joy!"


def patched(path, name, changes):
    """Load a simulator as a module, with changes to its source code.

    path     The path of the simulator.
    name     The name of the module.
    changes  The pairs of old and new text. Each old text must occur.
    """
    source = path.read_text()
    for old, new in changes:
        if old not in source:
            sys.exit(f"{path.name} changed: cannot find {old!r}")
        source = source.replace(old, new)
    module = importlib.util.module_from_spec(importlib.util.spec_from_loader(name, None))
    module.__file__ = str(path)
    sys.modules[name] = module
    exec(compile(source, str(path), "exec"), module.__dict__)
    return module


class NetworkWithLimits:
    """A mixin for FakeNet: a stream keeps a limited quantity of data, and a write waits for the other computer.

    Without this, a program that talks to itself stops the simulator.
    """

    RECEIVE_LIMIT = 32 * 1024
    TCP_SEND = 34  # The code of the call.
    TERMINATED = -23012  # The error for a connection that ended.

    def control(self, pb, is_async):
        """Do a call of the network driver.

        pb        The address of the parameter block.
        is_async  True if the program does not wait for the result.
        Return the result.
        """
        stream = self.streams.get(self.fake.r32(pb + 28))
        if self.fake.r16(pb + 26) != self.TCP_SEND or not stream or stream["sock"] is None:
            return super().control(pb, is_async)
        data, part = bytearray(), self.fake.r32(pb + 38)
        while size := self.fake.r16(part) & 0xFFFF:
            data += self.fake.rd(self.fake.r32(part + 2), size)
            part += 6
        self.done(pb, 1)
        self.__dict__.setdefault("writes", []).append((pb, stream, data))
        self.pump()
        return 0

    def pull(self, stream):
        """Take the data of a connection, up to the limit.

        stream  The stream.
        """
        try:
            while not stream["eof"] and len(stream["buf"]) < self.RECEIVE_LIMIT:
                data = stream["sock"].recv(4096)
                stream["buf"] += data
                stream["eof"] = not data
        except BlockingIOError:
            pass
        except (OSError, AttributeError):  # The connection ended, or there is none.
            stream["eof"] = True

    def pump(self, wait=False):
        """Continue the calls that did not end.

        wait  True to wait a short time first.
        """
        for write in list(self.__dict__.get("writes", [])):
            pb, stream, data = write
            result = 0
            try:
                del data[:stream["sock"].send(data)]
                if data:
                    continue
            except BlockingIOError:
                continue
            except (OSError, AttributeError):  # The connection ended, or there is none.
                result = self.TERMINATED
            self.writes.remove(write)
            self.done(pb, result)
        super().pump(wait)


class ReusingHeap:
    """A mixin for FakeOS: NewPtr uses the released blocks again, and the heap has a limit."""

    APPL_LIMIT = 0x130  # The address of the system variable ApplLimit.

    def memory(self, word):
        """Do a call of the Memory Manager.

        word  The trap word.
        """
        free = self.__dict__.setdefault("free", {})
        kind = word & 0xF1FF
        if kind == 0xA11E and free.get((self.d0() + 3) & ~3):
            address = free[(self.d0() + 3) & ~3].pop()
            self.blocks[address] = self.d0()
            self.uc.mem_write(address, bytes(self.d0()))
            self.set_a0(address)
        elif kind == 0xA01F and self.a0() in self.blocks:
            free.setdefault((self.blocks.pop(self.a0()) + 3) & ~3, []).append(self.a0())
        elif kind == 0xA02D:  # SetApplLimit
            self.w32(self.APPL_LIMIT, self.a0())
        elif kind == 0xA01C:  # FreeMem
            self.set_d0(self.heap_end - self.top)
            return True
        elif kind != 0xA063:  # MaxApplZone
            return super().memory(word)
        self.set_d0(0)
        return True

    def file(self, word):
        """Do a call of the File Manager.

        word  The trap word.
        """
        return (word & 0xF9FF == 0xA008 and self.has_no_folder()) or super().file(word)

    def hfs(self, word):
        """Do a call of the File Manager for directories.

        word  The trap word.
        """
        return (word & 0xF9FF == 0xA060 and self.d0() & 0xFFFF == 6 and self.has_no_folder()) or super().hfs(word)

    def has_no_folder(self):
        """Refuse a new file or directory in a directory that does not exist. Return True if this occurs."""
        folder = self.name(self.r32(self.a0() + 18)).rstrip(":").rpartition(":")[0]
        if self.is_dir(folder):
            return False
        self.w16(self.a0() + 16, -120)
        self.set_d0(-120)
        return True


# The change for the two simulators: the clocks show the real time.
TIME = [("state[\"us\"] += 50\n", "state[\"us\"] = time.monotonic_ns() // 1000\n"),
        ("state[\"ticks\"] += 1\n", "state[\"ticks\"] = time.monotonic_ns() * 60 // 10 ** 9\n")]


def show_output(system):
    """Show the output of the program.

    system  The fake system, with the files of the program.
    """
    for name in [name for name in system.files if name.endswith(" Output")]:
        print(bytes(system.files[name]).replace(b"\r", b"\n").decode("mac_roman"))


def stop_late(system, timeout):
    """Stop this process after the time limit.

    system   The fake system.
    timeout  The time limit in seconds.
    """
    time.sleep(timeout)
    show_output(system)
    print("the time limit ended", flush=True)
    os._exit(1)


def simulate(tools, program, files, timeout, screen=None):
    """Run one program in this process. It ends the process.

    tools    The directory of the simulators.
    program  The path of the program.
    files    The names and the contents of the files that the program can read.
    timeout  The time limit in seconds.
    screen   A mixin for FakeScreen, or None. It can supply more functions of
             the system: add_functions(functions, arg, sarg, ret) for PowerPC
             programs, and trap(name, arguments, result) for 68k programs.
    """
    sys.path.insert(0, str(tools))
    powerpc = is_powerpc(program)
    # A trap is an exception of the processor. To look for it only there, and
    # not at each instruction, makes the simulator 50 times faster.
    sim68k = patched(tools / "sim68k.py", "sim68k", [
        *TIME,
        # The real system does not accept a full old name with a new name that has no folder.
        ("                new = folder + \":\" + new\n            if n not in self.files:\n",
         "                err = -37\n            elif n not in self.files:\n"),
        # MacTCP permits packets to all computers of a network without an option.
        ("st[\"udp\"].sendto(",
         "st[\"udp\"].setsockopt(so.SOL_SOCKET, so.SO_BROADCAST, 1); st[\"udp\"].sendto("),
        ("    uc.hook_add(UC_HOOK_CODE, on_code)\n",
         "    uc.hook_add(UC_HOOK_CODE, on_code, begin=THREAD_END, end=MEM_SIZE)\n"),
        ("        pc = uc.reg_read(UC_M68K_REG_PC)\n        print(f\"sim68k: CPU",
         "        pc = uc.reg_read(UC_M68K_REG_PC)\n        if intno == 10:\n"
         "            on_code(uc, pc, 2, _)\n            return\n        print(f\"sim68k: CPU"),
        ("        if (name == \"NewWindow\" or name == \"NewCWindow\") and screen:\n",
         "        if hasattr(screen, \"trap\") and screen.trap(name, args, sp):\n            pass\n"
         "        elif (name == \"NewWindow\" or name == \"NewCWindow\") and screen:\n")])

    class Heap(ReusingHeap, sim68k.FakeOS):
        """The fake system for 68k programs."""
        TEMP_SIZE = 64 * MEGABYTE

        def __init__(self, uc):
            """Put the files in the folder of the program.

            uc  The processor.
            """
            super().__init__(uc)
            self.files.update(files)
            threading.Thread(target=stop_late, args=(self, timeout), daemon=True).start()
            atexit.register(show_output, self)

    class Network(NetworkWithLimits, sim68k.FakeNet):
        """The fake network."""

    sim68k.FakeOS, sim68k.FakeNet = Heap, Network
    if screen:
        sim68k.FakeScreen = type("Screen", (screen, sim68k.FakeScreen), {})
    options = ["--exit-status", "--steps", "0"]
    if not powerpc:
        sim68k.A5_AT, sim68k.CODE_AT = 8 * MEGABYTE, 9 * MEGABYTE
        sys.argv = ["sim68k", str(program), "--os", "--cpu", "68020", "--mem", "256", "--exit-anywhere", *options]
        sim68k.main()
        return
    simppc = patched(tools / "simppc.py", "simppc", [
        *TIME, ("state[\"us\"] += 40\n", "state[\"us\"] = time.monotonic_ns() // 1000\n"),
        ("    funcs[\"FindSymbol\"] = find_symbol\n",
         "    funcs[\"FindSymbol\"] = find_symbol\n"
         "    funcs[\"GetApplLimit\"] = lambda: ret(os_.r32(os_.APPL_LIMIT))\n"
         "    funcs[\"SetApplLimit\"] = lambda: memory(0xA02D)\n"
         "    funcs[\"MaxApplZone\"] = lambda: memory(0xA063)\n"
         "    funcs[\"FreeMem\"] = lambda: ret(memory(0xA01C)[1])\n"
         "    funcs[\"GetIndResource\"] = lambda: ret(0)\n"
         "    if hasattr(screen, \"add_functions\"):\n"
         "        screen.add_functions(funcs, arg, sarg, ret)\n")])
    # Keep the distances between the areas at the end of the memory.
    for name in ("STUBS", "TVECS", "STACK_TOP", "RETURN", "THREAD_END", "BOOT", "MEM_SIZE"):
        setattr(simppc, name, getattr(simppc, name) + 224 * MEGABYTE)
    simppc.DATA_AT = 24 * MEGABYTE

    class LargeHeap(simppc.PpcOS):
        """The fake system for PowerPC programs."""

        def __init__(self, uc):
            """Put the heap between the data and the stack.

            uc  The processor.
            """
            super().__init__(uc)
            self.top, self.heap_end = 40 * MEGABYTE, 240 * MEGABYTE

    simppc.PpcOS = LargeHeap
    sys.argv = ["simppc", str(program), *options]
    simppc.main()


def read_files(data, test_filter):
    """Collect the files for a program.

    data         The directory with the test data, or None.
    test_filter  The names of the tests, for example "TLS*,*server*", or None for all tests.
    """
    # The system has no random numbers, thus supply them. Refer to docs/encryption.md.
    files = {"SolidVNC:random.dat": bytearray(os.urandom(32))}
    if test_filter:
        files["filter.txt"] = bytearray(test_filter.encode("mac_roman"))
    for path in pathlib.Path(data).rglob("*") if data else []:
        if path.is_file():
            files["data:" + str(path.relative_to(data)).replace("/", ":")] = bytearray(path.read_bytes())
    return files


def run(program, arguments):
    """Run one program in its own process.

    program    The path of the program.
    arguments  The arguments of this script.
    Return the program, True if it found no error, and its output.
    """
    command = [sys.executable, __file__, "--sysroot", str(arguments.sysroot), "--timeout", str(arguments.timeout),
               "--simulate", program]
    if arguments.data:
        command += ["--data", arguments.data]
    if arguments.filter:
        command += ["--filter", arguments.filter]
    result = subprocess.run(command, capture_output=True)
    return program, result.returncode == 0, (result.stdout + result.stderr).decode("utf-8", "replace")


def main():
    """Run the programs at the same time, and show the output of each program."""
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    retro = os.environ.get("CLANG_RETRO", "/opt/clang-retro")
    parser.add_argument("--sysroot", type=pathlib.Path, default=pathlib.Path(retro, "sysroots", "macos-classic"))
    parser.add_argument("--data", help="the directory with the test data")
    parser.add_argument("--filter", help="the names of the tests to run, for example '*TLS*,*server*'")
    parser.add_argument("--timeout", type=int, default=300, help="the time limit of each program in seconds")
    parser.add_argument("--simulate", action="store_true", help=argparse.SUPPRESS)
    parser.add_argument("programs", nargs="+")
    arguments = parser.parse_args()
    if arguments.simulate:
        simulate(arguments.sysroot / "tools", arguments.programs[0], read_files(arguments.data, arguments.filter), arguments.timeout)
        return
    failed = 0
    with concurrent.futures.ThreadPoolExecutor(os.cpu_count()) as pool:
        for program, good, output in pool.map(lambda program: run(program, arguments), arguments.programs):
            print(f"== {os.path.basename(program)}: {'good' if good else 'FAILED'}\n{output}", flush=True)
            failed += not good
    sys.exit(failed != 0)


if __name__ == "__main__":
    main()
