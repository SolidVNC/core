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

| zstd | 56 KB, 2.2 ms | 55 KB, 2.0 ms | 3.1 MB, 13 ms |

An update for one typed word is less than 0.01 ms in all of the encodings.

The encoders are the simple ones from `tests/support`. A real server can
give different sizes, thus we also measured TigerVNC 1.13 with the same
screens:

| Encoding | Text | Photo with noise |
| --- | --- | --- |
| ZRLE | 54 KB | 3.9 MB |
| Tight | 64 KB | 4.8 MB |
| Hextile | 295 KB | 8.3 MB |

## Encoders

`bench_encoders` measures the server side with the same screens. The
computer was a virtual machine of the same type, with GCC 13.

| Encoding, level | Open a window | Photo with noise |
| --- | --- | --- |
| Raw | 8294 KB, 2.8 ms | 8.3 MB, 2.1 ms |
| Hextile | 328 KB, 6.5 ms | 8.3 MB, 25 ms |
| ZRLE, 1 | 64 KB, 6.2 ms | 4.0 MB, 91 ms |
| ZRLE, 2 | 62 KB, 6.6 ms | 4.0 MB, 93 ms |
| ZRLE, 4 | 58 KB, 7.9 ms | 4.0 MB, 113 ms |
| ZRLE, 6 | 53 KB, 21 ms | 4.0 MB, 127 ms |
| ZRLE, 9 | 53 KB, 37 ms | 4.0 MB, 183 ms |
| Tight, 2 | 73 KB, 7.8 ms | 4.0 MB, 144 ms |
| Tight, 6 | 60 KB, 24 ms | 4.0 MB, 206 ms |
| zstd, 1 | 57 KB, 4.6 ms | 2.8 MB, 12 ms |
| zstd, 2 | 55 KB, 5.0 ms | 2.8 MB, 12 ms |
| zstd, 6 | 52 KB, 6.7 ms | 2.8 MB, 12 ms |
| zstd, 9 | 52 KB, 7 ms | 2.8 MB, 12 ms |

A typed word uses approximately 0.01 ms. The comparison of the full screen
in `ServerScreen::update()` uses 2.3 ms without a change, and 2.7 ms if all
pixels change.

zstd remembers more of the screens before than zlib, which remembers 32 KB.
This table shows the average size of an update at level 2. "Scroll" is 5
updates, and "three windows" goes three times through three windows. The
averages include the first update, which is not in the memory.

| Encoding, memory of each stream | Scroll | Three windows |
| --- | --- | --- |
| ZRLE, 32 KB | 61 KB | 56 KB |
| zstd, 128 KB | 54 KB | 49 KB |
| zstd, 256 KB | 37 KB | 49 KB |
| zstd, 1 MB | 33 KB | 17 KB |
| zstd, 4 MB | 33 KB | 17 KB |

This table shows Tight at level 2 with different block sizes:

| Largest block | Open a window | Photo with noise |
| --- | --- | --- |
| 32 x 32 | 95 KB | 3.8 MB |
| 64 x 64 | 77 KB | 3.9 MB |
| 128 x 128 | 73 KB | 4.0 MB |

## Video

`bench_video` compares H.264 with the exact encodings. The load is a photo with
noise that moves 4 pixels in each frame. The H.264 functions were `openh264enc`
and `avdec_h264`, without special hardware. The values are for one frame:

| Size | zstd | ZRLE | H.264 | H.264 decoder |
| --- | --- | --- | --- | --- |
| 640 x 360 | 90 KB, 0.9 ms | 505 KB, 15 ms | 1.6 KB, 1.7 ms | 1.0 ms |
| 1280 x 720 | 1230 KB, 5.9 ms | 1811 KB, 46 ms | 6.4 KB, 5.1 ms | 2.7 ms |
| 1920 x 1080 | 2753 KB, 11 ms | 3849 KB, 104 ms | 15 KB, 11 ms | 6.0 ms |

The search for the video area uses 0.015 ms for each capture of a screen with
3840 x 2160 pixels, if all pixels change.

## Citrix

`bench_ica` measures the time to decode the data of a Citrix server with a
screen of 1024 x 768 pixels. The computer was a virtual machine with GCC 13.
"Protected" data has the compression and the Basic encryption.

With 256 colors, for WinFrame:

| Load | Plain | Protected |
| --- | --- | --- |
| A page of text (6144 letters) | 7.4 KB, 1.1 ms | 1.6 KB, 1.3 ms |
| 2000 areas | 18 KB, 3.0 ms | 14 KB, 3.2 ms |
| Scroll by one line | 0.1 ms | 0.1 ms |
| Photo with noise | 791 KB, 2.0 ms | 756 KB, 11 ms |
| 1000 long lines | 11 KB, 10 ms | 8.5 KB, 10 ms |

With full colors, for MetaFrame XP and later servers:

| Load | Plain | Protected |
| --- | --- | --- |
| A page of text (6144 letters) | 13 KB, 1.3 ms | 2.1 KB, 1.4 ms |
| Scroll by one line | 0.3 KB, 0.7 ms | less than 0.1 KB, 0.7 ms |
| Photo with noise | 1408 KB, 4.9 ms | 1369 KB, 21 ms |
| Color gradient | 29 KB, 0.8 ms | 3.7 KB, 1.1 ms |

Almost all of the loads are quicker than one update of a 60 Hz screen. The
slowest part is the compression: it expands approximately 80 MB each second,
which is much more than the networks of these servers can send. A full screen of
noise is the exception. The Linux agent does not use this compression.

## RDP

`bench_rdp` measures the time of [our own RDP client](rdp.md) to decode one full
screen of 1920 x 1080 pixels. The server sends bitmaps of 64 x 64 pixels, or one
picture of the graphics pipeline. The computer was a virtual machine with GCC 13.

| Bits | Text | Photo with noise | Color gradient |
| --- | --- | --- | --- |
| 8 | 162 KB, 3.7 ms | 48 KB, 3.3 ms | 48 KB, 3.2 ms |
| 16 | 274 KB, 3.5 ms | 633 KB, 14 ms | 230 KB, 3.8 ms |
| 24 | 385 KB, 2.6 ms | 6237 KB, 3.8 ms | 1080 KB, 4.0 ms |
| 32 | 768 KB, 4.2 ms | 6710 KB, 11 ms | 909 KB, 4.6 ms |

These are the encodings of the graphics pipeline. The encoders are simple ones
for tests, thus the data of a real server is smaller.

| Encoding | Text | Photo with noise | Color gradient |
| --- | --- | --- | --- |
| ClearCodec | 126 KB, 17 ms | 6110 KB, 63 ms | 1372 KB, 30 ms |
| RemoteFX | 510 KB, 40 ms | 830 KB, 58 ms | 33 KB, 27 ms |
| Progressive RemoteFX | 503 KB, 65 ms | 906 KB, 75 ms | 38 KB, 38 ms |
| Planar | 337 KB, 18 ms | 5703 KB, 56 ms | 15 KB, 12 ms |

ClearCodec uses 6 times less data for text than bitmaps with 32 bits. RemoteFX
uses 8 times less for a photo. On a slow network this saves much more time than

On one processor, our RemoteFX decoders need almost the same time as those of
FreeRDP. FreeRDP uses all processors. Our ClearCodec decoder is faster.

The decompression of the messages first used 32 ms for the text and 123 ms for the
photo as plain pixels. A ring with one function call for each byte was the
cause. Now the data before a message is in one piece of memory, and the two
times are 8 ms and 50 ms.

The small number of colors removes the noise from a photo with 8 bits.

With 32 bits, the values of a photo first used 45 ms. One function call for each
value was the cause. Now the decoder writes single values directly. The masks
of a 16-bit photo are the slowest data for the run-length decoder.

## Decisions

**The server uses zlib level 2.** Level 6 makes a text screen 14% smaller,
but it uses 3 times more time. A client can ask for a different level.

**Tight uses blocks of 128 x 128 pixels.** They are the best for text, and
the difference for a photo is small.

**Two SolidVNC computers use zstd.** It is smaller and faster than ZRLE: a
text screen uses 11% less data, scrolling uses 46% less, and a photo uses 29%
less. The server needs 25% less time for text, and 8 times less for a photo.

**zstd compresses tiles and not plain pixels.** In a first test, a text screen
as plain pixels used 96 KB or more, and zstd needed 3 times longer.

**Tiles with more than 127 colors have differences.** Without them, zstd makes
a photo larger than zlib: 4.9 MB. The differences always use zstd level 1. In
the first test, level 3 was slower and did not give smaller data.

**The zstd window is 4 MB, or 1 MB in 32-bit programs.** 1 MB is sufficient for
three windows on a screen of 1920 x 1080 pixels, because the tiles are small. A
4K screen has 4 times more pixels. More memory did not help in the tests.

**The highest zstd level is 7.** Level 10 makes the data 1% smaller, but each
stream needs 15 MB more memory.

**Then the client offers ZRLE, then Tight.** ZRLE is 15% to 19% smaller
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

In the zstd encoder, the tiles use more time than zstd for a text screen.

In the ZRLE encoder, zlib uses more than 70% of the instructions. The search
for the colors and the runs uses 14%. In the Hextile encoder, the search for
rectangles uses the most time.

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

## File transfers

These are the values of `bench_files` on a virtual machine with a 2.3 GHz Xeon
processor and GCC 13. A client sends files to a server on the same computer,
with the encryption and with the disk.

| Load | Time | Speed |
| --- | --- | --- |
| 1 file of 500 MB | 3.1 s | 160 MB/s |
| 4 files of 100 MB | 2.2 s | 180 MB/s |
| 900 files of 4 KB | 0.2 s | 18 MB/s |

One computer did the work of the two sides here. A network with 1 Gbit/s is
slower than this.

`FileExchange` reads the files in parts of 64 KB. We measured the file of 500
MB with other sizes: 121 MB/s with 16 KB, 146 MB/s with 32 KB, 171 MB/s with
128 KB and 176 MB/s with 256 KB. A larger part uses more memory and makes the
other side wait longer for its confirmation, thus the gain is not sufficient.

## Direct connections

`bench_p2p` compares two methods for the speed of a
[direct connection](direct-connections.md) in a simulated network. Each test
sends data for 60 simulated seconds. The delay is the time that a packet waits
in the router. 95 % of the packets wait for this time or less.

| Network | `RateControl` | Method of TCP (CUBIC) |
| --- | --- | --- |
| Fiber, 100 Mbit/s, 20 ms | 94 Mbit/s, 5 ms | 98 Mbit/s, 20 ms |
| Far away, 100 Mbit/s, 150 ms | 97 Mbit/s, 20 ms | 97 Mbit/s, 20 ms |
| Cable upload, 20 Mbit/s, large buffer | 19.5 Mbit/s, 7 ms | 19.7 Mbit/s, 400 ms |
| DSL upload, 5 Mbit/s, large buffer | 4.9 Mbit/s, 11 ms | 4.9 Mbit/s, 799 ms |
| Radio, 30 Mbit/s, 1 % loss | 28 Mbit/s, 43 ms | 1.0 Mbit/s, 0 ms |
| Bad radio, 10 Mbit/s, 5 % loss | 9.0 Mbit/s, 52 ms | 0.3 Mbit/s, 1 ms |
| Small buffer, 50 Mbit/s | 48 Mbit/s, 5 ms | 45 Mbit/s, 5 ms |

We selected `RateControl`, because a remote screen needs a short delay, and
because a few lost packets do not stop it. If the two methods share a network,
CUBIC gets most of the speed when the router has a large buffer: 17 of 20
Mbit/s on the cable upload, and 4.1 of 5 Mbit/s on the DSL upload.

The processor is not the limit. One core of the virtual machine can do the
work of the two sides at 15 Gbit/s without the sockets. With real sockets and
the routers of Linux, we measured 0.5 to 1.8 Gbit/s.

## Memory on old systems

`bench_heap` releases and gets blocks of memory when there are many blocks
in use. The table gives the time of one release and one allocation.

Computer: the emulator DOSBox-X at 20,000 instructions in one millisecond,
approximately a 486 at 33 MHz.

| Blocks in use | C library | `BlockHeap` |
| --- | --- | --- |
| 500 | 80 us | 14 us |
| 2,000 | 214 us | 14 us |
| 8,000 | 582 us | 14 us |

### Decision

The programs for DOS and the classic Mac OS use `BlockHeap`. A program with
windows has thousands of blocks, and the C library of DOS looks at each free
one. On the classic Mac OS, the C library calls the system for each block. The
other systems keep the memory functions of their C library, which are as fast.

## Do the benchmarks again

```sh
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DSOLIDVNC_BENCH=ON
cmake --build build --target bench_decoders bench_encoders bench_files bench_heap bench_ica \
  bench_p2p bench_rdp bench_tls bench_video
build/bench/bench_decoders
build/bench/bench_encoders
build/bench/bench_files
build/bench/bench_heap
build/bench/bench_ica
build/bench/bench_p2p
build/bench/bench_rdp
build/bench/bench_tls
build/bench/bench_video
```

The first argument is the number of measurements. The second argument
of `bench_decoders` and `bench_encoders` selects encodings, for example
`build/bench/bench_decoders 15 zrle`. The third argument of `bench_encoders`
is the largest side of a block.
