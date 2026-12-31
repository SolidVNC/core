# Dependencies

`cmake/dependencies.cmake` gives the exact commit of each dependency.

| Name | Version | License | Used in |
| --- | --- | --- | --- |
| [zlib](https://zlib.net) | 1.4 | zlib | `solidvnc::rfb` |
| [doctest](https://github.com/doctest/doctest) | 2.5.3 | MIT | The tests only |

`cmake/clang-retro.cmake` is a copy from the
[clang-retro CMake template](https://github.com/clang-retro/cmake-template).
It is in the public domain (The Unlicense).

A dependency must permit use in the AGPL version and in the commercial
version. Thus GPL and AGPL libraries are not possible.
