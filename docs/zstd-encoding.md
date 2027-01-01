# The zstd encoding

This encoding is for two SolidVNC computers. Other VNC programs do not know it,
and they continue to use the standard encodings.

## Selection

The client sends these numbers in the SetEncodings message:

| Number | Function |
| --- | --- |
| `0x535A0001` | The zstd encoding |
| `0x535A0100` + N | The client accepts zstd windows of up to 2^N bytes |

The server uses zstd only if it gets the two numbers, and N is 17 or more. The
server can use a smaller window than N.

The public list of RFB encodings has no number for zstd. These numbers are not
in the list. Ask for an official number before the first release, and then
change `encodings.h`.

## Data of a rectangle

| Field | Contents |
| --- | --- |
| Length | 32 bits, big-endian |
| Tiles | zstd data with that length |
| Length | 32 bits, big-endian. Only if there is a tile of type 129. |
| Differences | zstd data with that length |

"Tiles" and "Differences" are two zstd streams. Each stream continues from one
rectangle to the next. The sender flushes the stream at the end of each
rectangle, thus the receiver can decompress all of the data. The sender can end
a zstd frame at the start of a rectangle and start a new frame, for example to
change the level.

The decompressed tiles have the format of ZRLE: 64 x 64 pixels, from left to
right and from top to bottom. There is one more type:

| Type | Contents |
| --- | --- |
| 129 | No data here. The pixels are in the differences. |

A sender can use type 129 only if a compressed pixel (CPIXEL) has 3 bytes.

## Tiles of differences

The differences of a tile have three parts. Each part has one byte for each
pixel. The first part has the first byte of all of the compressed pixels, and
the other parts have the second and the third byte. For the pixel format of the
SolidVNC client, the sequence is blue, green, red.

Each byte is the value of the pixel minus a prediction, modulo 256:

| Position | Prediction |
| --- | --- |
| The first pixel | 0 |
| The first row | The pixel to the left |
| The first column | The pixel above |
| All others | (left + above) / 2, rounded down |

The prediction uses only the pixels of the same tile.

## Memory

`ClientOptions::compressionMemory` and `ServerOptions::compressionMemory` set
the memory for the windows. Each of the two streams gets one half. The decoder
refuses a larger window than its limit, thus a bad server cannot use more
memory.

| Program | Default | Window of each stream |
| --- | --- | --- |
| 64-bit | 8 MB | 4 MB |
| 32-bit | 2 MB | 1 MB |

A server also needs tables for the search. At the usual level, the total for
each client is 11 MB in a 64-bit program.

`benchmarks.md` has the measurements.
