# Dependencies

The files in `cmake` give the exact commit or the hash of each dependency.

| Name | Version | License | Used in |
| --- | --- | --- | --- |
| [zlib](https://zlib.net) | 1.4 | zlib | `solidvnc::rfb` |
| [zstd](https://github.com/facebook/zstd) | 1.5.7 | BSD-3-Clause | `solidvnc::rfb` |
| [Opus](https://opus-codec.org) | 1.6.1 | BSD-3-Clause | `solidvnc::rfb` |
| [Mbed TLS](https://github.com/Mbed-TLS/mbedtls) | 4.1.2 | Apache-2.0 | `solidvnc::tls`, `solidvnc::p2p`, `solidvnc::sso` |
| [EFF large word list](https://www.eff.org/dice) | 2016 | CC BY 4.0 | `solidvnc::tls`, for the catchphrase |
| [FreeRDP](https://www.freerdp.com) | 3 | Apache-2.0 | `solidvnc::rdp`, which is optional |
| [OpenSSL](https://www.openssl.org) | 3 | Apache-2.0 | FreeRDP |
| [doctest](https://github.com/doctest/doctest) | 2.5.3 | MIT | The tests only |

GStreamer is not in the table, because SolidVNC does not contain it. If the
system has it, `solidvnc::video` loads it. Refer to [Video](video.md).

Mbed TLS also permits GPL-2.0-or-later. SolidVNC uses it with Apache-2.0.
SolidVNC changes two parts of it. Refer to
[Encryption](encryption.md#the-changes-to-mbed-tls).

Linux and macOS supply FreeRDP and OpenSSL. For Windows and for packages,
`third_party/freerdp/build.sh` builds FreeRDP 3.35.1, OpenSSL 3.5.10 and zlib
1.4 (Zlib license).
`old-windows.patch` in the same directory changes FreeRDP for clang-retro and
Windows XP. These changes have the license of FreeRDP. The build does not
use FFmpeg or H.264.

This OpenSSL cannot load program libraries (`no-dso`, `no-engine`) or read its
configuration automatically. Without these options, it looks for them in the
directory of the build. On Windows, a different user of the computer could make
that directory, and then run code as the user of SolidVNC. If you use a
different build of OpenSSL in a Windows program, keep these options.

The companies that made Opus give its patents to all users without a fee. Opus
has them in its file `COPYING`.

Microsoft has patents on parts of RDP. Get the advice of a lawyer before you
sell a product that contains `solidvnc::rdp`.

The word list is a work of the Electronic Frontier Foundation. SolidVNC
changed only its format. A program that contains the library must show the
license notices of Mbed TLS and of the word list.

A program for DOS also contains these parts of clang-retro. The sysroot has
the license texts of lwIP and DOS/32A in `share/licenses`. Give the license
texts to the user with the program:

| Name | License |
| --- | --- |
| lwIP, the TCP/IP stack | BSD-3-Clause |
| picolibc, the C library | BSD licenses |
| DOS/32A, the DOS extender | BSD, with this text: "This product uses DOS/32 Advanced DOS Extender technology." |

`cmake/clang-retro.cmake` is a copy from the
[clang-retro CMake template](https://github.com/clang-retro/cmake-template).
It is in the public domain (The Unlicense).

A dependency must permit use in the AGPL version and in the commercial
version. Thus GPL and AGPL libraries are not possible.
