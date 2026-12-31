# Dependencies

The files in `cmake` give the exact commit or the hash of each dependency.

| Name | Version | License | Used in |
| --- | --- | --- | --- |
| [zlib](https://zlib.net) | 1.4 | zlib | `solidvnc::rfb` |
| [Mbed TLS](https://github.com/Mbed-TLS/mbedtls) | 4.1.2 | Apache-2.0 | `solidvnc::tls` |
| [EFF large word list](https://www.eff.org/dice) | 2016 | CC BY 4.0 | `solidvnc::tls`, for the catchphrase |
| [doctest](https://github.com/doctest/doctest) | 2.5.3 | MIT | The tests only |

Mbed TLS also permits GPL-2.0-or-later. SolidVNC uses it with Apache-2.0.
SolidVNC changes one part of it. Refer to
[Encryption](encryption.md#the-changes-to-mbed-tls).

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
