# Benchmarks

## Decoders

These are the times to decode one update of a 1920 x 1080 screen, and the
size of the update. The computer was a virtual machine with a 2.1 GHz Xeon
processor (one thread, clang 18). Its times change by up to 25% from one
run to the next. Do not use small differences.

| Encoding | Open a window | Scroll | Photo with noise |
| --- | --- | --- | --- |
| Raw | 8294 KB, 1.4 ms | 8294 KB, 1.9 ms | 8.3 MB, 1.5 ms |
| RRE | 897 KB, 1.7 ms | 887 KB, 1.7 ms | 24.8 MB, 30 ms |
| Hextile | 331 KB, 1.3 ms | 327 KB, 1.3 ms | 8.3 MB, 2.2 ms |
| TRLE | 151 KB, 1.5 ms | 149 KB, 1.5 ms | 6.3 MB, 3.7 ms |
| Zlib | 95 KB, 8.8 ms | 94 KB, 8.3 ms | 4.5 MB, 57 ms |
| Tight | 65 KB, 2.9 ms | 64 KB, 2.9 ms | 4.3 MB, 42 ms |
| Tight, gradient filter | 143 KB, 13 ms | 141 KB, 16 ms | 3.7 MB, 47 ms |
| ZRLE | 54 KB, 2.9 ms | 54 KB, 2.7 ms | 4.0 MB, 51 ms |

An update for one typed word is less than 0.01 ms in all of the encodings.

The encoders are the simple ones from `tests/support`. A real server can
give different sizes, thus we also measured TigerVNC 1.13 with the same
screens:

| Encoding | Text | Photo with noise |
| --- | --- | --- |
| ZRLE | 54 KB | 3.9 MB |
| Tight | 64 KB | 4.8 MB |
| Hextile | 295 KB | 8.3 MB |

## Decisions

**The client offers ZRLE first, then Tight.** ZRLE is 15% to 19% smaller
than Tight with TigerVNC, and the time is almost the same. Measure this
again when the client can use JPEG in Tight.

**Zlib comes after them.** It is larger and slower than ZRLE and Tight.

**Hextile, TRLE and RRE come last.** They are quick to decode, but they send
more data. They can be better on a slow computer with a quick network. To
use them, set `ClientOptions::encodings`.

## Where the time goes

`callgrind` shows that most of the time for ZRLE and Tight is in zlib. The
code of the decoders uses less. For the gradient filter, the calculation of
the prediction uses the most time.

## Encryption

These are the values of `bench_tls` on the same computer with GCC 13. The
32-bit program has only 386 instructions, thus it shows the code that an old
processor uses.

| Function | 64-bit | 32-bit, 386 code |
| --- | --- | --- |
| AES-256-GCM | 317 MB/s | 117 MB/s |
| AES-128-GCM | 333 MB/s | 136 MB/s |
| ChaCha20-Poly1305 | 498 MB/s | 281 MB/s |
| Start of a connection, the two sides | 3.2 ms | 6.1 ms |
| Fingerprint and catchphrase | 1.3 ms | 2.3 ms |

The speeds are for the decryption, which is the work of a viewer.

**The encryption is not a limit on a new computer.** The largest update in the
first table is 8 MB, and most updates are less than 0.1 MB.

**Processors without AES instructions use ChaCha20 first.** It is 2.4 times
faster than AES-256 there, and it also has a 256-bit key. For AES-GCM, a
table of 4 KB for each connection makes the 32-bit code 17% faster.

**64-bit processors use AES-256 first.** ChaCha20 is also faster there, but
the difference is not important at this speed. AES-256 is the default that
the project selected.

### Old processors

We have no measurements from a real old computer. `callgrind` counts the
instructions of the 32-bit program:

| Function | Instructions |
| --- | --- |
| ChaCha20-Poly1305 | 35 for each byte |
| AES-GCM | 118 for each byte, or 99 with the large table |
| Start of a connection, client side | 51 million |

A 100 MHz Pentium can do 100 million simple instructions each second, or
fewer. Thus we expect 1 second or more for the start of a connection, and
1 to 3 MB each second with ChaCha20. A 486 is some times slower.

## Do the benchmarks again

```sh
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DSOLIDVNC_BENCH=ON
cmake --build build --target bench_decoders bench_tls
build/bench/bench_decoders
build/bench/bench_tls
```

The first argument is the number of measurements. The second argument
of `bench_decoders` selects encodings, for example `build/bench/bench_decoders 15 zrle`.
