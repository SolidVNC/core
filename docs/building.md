# Build SolidVNC core

## What you must have

- CMake 3.24 or later, and Ninja or a different build tool
- A compiler for C++20: clang 16, GCC 12, Visual Studio 2022, or later
- Git. CMake uses it to get the [dependencies](dependencies.md).

## Build and test

```sh
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

## Options

| Option | Default | Function |
| --- | --- | --- |
| `SOLIDVNC_TESTS` | on | Build the tests |
| `SOLIDVNC_TOOLS` | on | Build `vncprobe`, the test client, and `vncdemo`, the test server |
| `SOLIDVNC_COMPARE_RDP` | off | Build `test_rdp_compare`, which needs FreeRDP 3. Refer to [Test](testing.md#unit-tests). |
| `SOLIDVNC_BENCH` | off | Build the benchmarks |
| `SOLIDVNC_FUZZ` | off | Build the fuzz test. This option needs clang. |
| `SOLIDVNC_SANITIZE` | empty | Compile with sanitizers, for example `address,undefined` |
| `SOLIDVNC_WERROR` | off | Stop when the compiler gives a warning |
| `SOLIDVNC_SYSTEM_ZLIB` | off | Use the zlib of the system |

The tests and the tools are off when a different project includes this one.

## Build for old Windows and macOS with clang-retro

1. Install [clang-retro](https://clang-retro.github.io/) with the sysroot
   of the system. This example is for Windows 95, 98 and ME:

   ```sh
   curl -fsSL https://clang-retro.github.io/install.sh | sh -s -- win9x-msvcrt
   ```

2. Build with the toolchain file:

   ```sh
   cmake -B build-win95 -G Ninja -DCMAKE_BUILD_TYPE=Release \
     -DCMAKE_TOOLCHAIN_FILE=cmake/clang-retro.cmake -DCLANG_RETRO_TARGET=win95
   cmake --build build-win95
   ```

CI uses the targets `win95`, `winxp`, `win7-x64`, `macos11-arm64` and
`macos11-x86_64`. The program for Windows 95 needs `msvcrt.dll`. The first
versions of Windows 95 do not have this file.

For 64-bit Windows 10 and 11, use the target `win7-x64`. Windows does not
start the programs of the target `win10-x64` (error 0xC000007B).

Do not use the target `macos11`. It makes object files for two processors,
and `llvm-ar` cannot make a symbol index for these files. Build for each
processor, then join the two programs with `llvm-lipo -create`.

## Build for DOS

The program for DOS is a 32-bit program. It contains the DOS/32A extender and
a TCP/IP stack, both from clang-retro.

1. Install clang-retro with the sysroot of DOS:

   ```sh
   curl -fsSL https://clang-retro.github.io/install.sh | sh -s -- dos
   ```

2. Build with the toolchain file:

   ```sh
   cmake -B build-dos -G Ninja -DCMAKE_BUILD_TYPE=Release \
     -DCMAKE_TOOLCHAIN_FILE=cmake/clang-retro.cmake -DCLANG_RETRO_TARGET=dos32
   cmake --build build-dos
   ```

The network needs a packet driver for the network adapter. The program gets
its address with DHCP, or from the file `WATTCP.CFG`. To get an address can
need some seconds. A program can call `TcpStream::prepare()` when it starts,
so that the user does not wait for the first connection.

## Build for old Macs

`cmake/old-mac.cmake` is the toolchain file for the Macs before macOS 11:

| Target | System | Sysroot |
| --- | --- | --- |
| `m68k-apple-macos` | System 7 to Mac OS 8.1, 68020 processor or later | `macos-classic` |
| `powerpc-apple-macos9` | System 7.1.2 to Mac OS 9 | `macos-classic` |
| `powerpc-apple-macosx10.4` | Mac OS X 10.4 and 10.5 | `macosx10.4` |
| `i386-apple-macosx10.4` | Mac OS X 10.4 to 10.14 | `macosx10.4` |

1. Install clang-retro with the sysroot:

   ```sh
   curl -fsSL https://clang-retro.github.io/install.sh | sh -s -- macos-classic
   ```

2. Only for Mac OS X 10.4, build the linker. This needs some minutes:

   ```sh
   sudo apt-get install clang automake autoconf libtool uuid-dev libssl-dev
   cmake/build-cctools.sh "$HOME/cctools-ppc"
   ```

3. Build:

   ```sh
   cmake -B build-mac -G Ninja -DCMAKE_BUILD_TYPE=Release \
     -DCMAKE_TOOLCHAIN_FILE=cmake/old-mac.cmake \
     -DCLANG_RETRO_TARGET=powerpc-apple-macos9 \
     -DSOLIDVNC_CCTOOLS="$HOME/cctools-ppc"
   cmake --build build-mac
   ```

The programs for the classic Mac OS are MacBinary files. They need the Thread
Manager and MacTCP or Open Transport. The code is different in these areas:

- The threads are cooperative. A thread operates until it waits, thus a long
  calculation must call `std::this_thread::yield()`.
- `src/base/classic_mac.cpp` makes the stacks larger, because the usual stacks
  are too small for the encryption.
- `src/base/malloc.cpp` replaces `malloc()`. When the memory of the program is
  full, it takes more from the free memory of the computer.
- There is no Kerberos, no OpenID Connect and no IPv6.

## Build for iPhone and Android

Build only the libraries:

```sh
cmake -B build-ios -G Ninja -DCMAKE_SYSTEM_NAME=iOS \
  -DSOLIDVNC_TESTS=OFF -DSOLIDVNC_TOOLS=OFF
cmake -B build-android -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
  -DSOLIDVNC_TESTS=OFF -DSOLIDVNC_TOOLS=OFF
```

## Use the library

Add this repository to your CMake project, then link with `solidvnc::rfb`:

```cmake
add_subdirectory(core)
target_link_libraries(my_viewer PRIVATE solidvnc::rfb)
```

For RDP, also link with `solidvnc::rdp`.
