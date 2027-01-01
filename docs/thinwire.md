# The picture channel of Citrix (Thinwire)

Thinwire is the virtual channel 9 of [ICA](ica.md). The server sends the
drawing commands of Windows, not pictures of the screen. This page describes
version 3, which WinFrame 1.6 uses for 16 and 256 colors. MetaFrame XP and later
servers use [the full-color format](thinwire-color.md) with SolidVNC. The code
is in `src/ica/palette_thinwire.cpp` and `src/ica/thinwire_*.cpp`.

## The parts of the decoder

| Class | Function |
| --- | --- |
| `Thinwire` | Reads the command numbers, and selects the decoder for the format |
| `PaletteThinwire` | Has the command groups, and changes the color numbers to the picture |
| `CommandGroup` | A group of related commands. To add commands, derive a class and put it in the constructor of `PaletteThinwire`. |
| `Workspace` | The data that all commands use: the screen, the palette, the cache and the brushes |
| `Canvas` | The screen as color numbers, and the raster operations |
| `ObjectCache` | The pictures, patterns and letters that the server uses again |

The decoder must keep the color numbers, because the server can change a color,
and because the raster operations use the bits of the numbers.

## The commands

| Number | Function |
| --- | --- |
| `01` | The server starts to draw |
| `02`, `09`, `0A` | Draw a picture: all of it, one rectangle of it, or the parts in a clip area |
| `03`, `06` | Fill a rectangle, or a clip area |
| `04` | Copy a part of the screen |
| `05` | Change the mouse pointer |
| `07`, `08` | Keep a part of the screen in the cache, and draw it again |
| `80`, `81` | Draw lines and curves, or one short line |
| `82`, `84`, `85` | Draw text. `85` has a list of clip rectangles. |
| `86` | Draw the lines below or through a text |
| `83` | Set the screen size and the number of colors |
| `87` | Change the palette |

## Shared formats

All numbers are little-endian.

**Pair.** Two numbers of 12 bits in three bytes: the low 8 bits of each number,
then the high 4 bits of the first number (bits 4 to 7) and of the second number
(bits 0 to 3). The highest bits frequently are flags.

**Short position.** Three bytes, with the sequence middle, high, low. Bits 0 to
9 are the vertical position, bits 10 to 20 are the horizontal position, and bits
21 to 23 are the format of the size that follows:

| Format | Bytes | Contents. Each number is the size minus 1. |
| --- | --- | --- |
| 0 | 0 | The same size again |
| 1, 2 | 1 | The height (width 1), or the width (height 1) |
| 3, 4 | 1 | The width in the high 2 bits, or the height in the high 2 bits |
| 5 | 2 | 8 bits for the width, 8 bits for the height |
| 6 | 2 | 9 bits for the width, 7 bits for the height |
| 7 | 3 | A pair |

**Clip area.** A list of rectangles. The first 3 bits of each one tell the
format of the next one. 7 is the end.

| Format | Contents |
| --- | --- |
| 0 | A position and a pair with the size |
| 1 to 4 | A rectangle below the first one of the last row. It has the height and the changes of the left and the right edge. |
| 5, 6 | A rectangle to the right of the last one. It has the distance and the width. |

**Operation.** The high byte of a Windows ROP3 number. A brush follows if the
operation uses a pattern.

**Brush.** One byte:

| Value | Contents |
| --- | --- |
| `00` to `0F` | A color number |
| `10` to `7F` | Use the brush with this number again |
| `80` to `89` | The colors 246 to 255 (only with 256 colors) |
| `8D` | A color number follows (only with 256 colors) |
| `8E` | The last brush |
| `8F` | A new pattern, for one command |
| `90` to `FF` | A new pattern, which gets the number without the bit 7 |

A pattern has 8 x 8 pixels with 1, 4 or 8 bits each.

**Cache.** The client tells the server the size of its cache. The server then
selects the block for each object. A handle is a block number, and the blocks
have 128, 512 or 2048 bytes (256 for some pointers). An object in more than one block has one
handle for each block. Small letters and patterns have a different cache, with
4096 blocks of 32 bytes.

## Pictures

A picture starts with its position (a pair), optional colors for a picture with
1 bit for each pixel, an optional operation, and a word of flags. The flags tell
if the picture has 1, 4 or 8 bits for each pixel, if the client must keep it,
or if it is in the cache.

A picture with 4 bits for each pixel has a number for its colors: 0 is the
standard colors, 1 is 16 color numbers that follow, and 2 is the last color
numbers that came with a picture. WinFrame did not use 2 in our tests, but
MetaFrame XP does. For a new picture, the number is in the bits 0 and 1 of the
flags. For a picture in the cache, it is in the bits 6 and 7 of the next byte.

The pixels come in sections of complete rows. Each section has a word:

| Bits | Contents |
| --- | --- |
| 0 to 11 | The number of bytes that follow |
| 12 to 14 | The packing, from 0 (none) to 4 |
| 15 | The bytes have runs |

**Runs.** `82` starts a run. The next byte has the value in bits 6 and 7 (0: a
byte follows, 1: `00`, 2 and 3: `FF`). If bit 5 is 0, the count is the lower
5 bits plus 2. If it is 1, one more byte makes a count of 13 bits. `82 FF` is
the byte `82`.

**Packing.** The data starts with a small color table. The pixels then are
indexes with 1, 2 or 4 bits (packing 1, 2 and 3, with 2, 4 and 16 colors).
Packing 4 has 14 colors, and the indexes have 4 bits. `E` comes before one
byte. `F` comes before more bytes: a number from 0 to 7 tells the count minus 1,
and a number from 8 to 15 comes before 8 bits with the count minus 9.

**Header.** The server adds 8 bytes to each picture that it keeps in the cache,
with the exception of icons of 32 x 32 and 64 x 64 pixels. It does not send
these bytes. The client must add them when it calculates the block size and the
number of rows in the first section.

## Text

A command has the colors, the area, an optional clip area, and the letters. The
server sends the picture of each letter one time, with its size, its offset and
the distance to the next letter. Then it uses the handle in the cache. Frequent
letters get a name of 7 bits, thus one byte draws one letter.

The position of a text can be the position of the last text, or the last
position plus the distance between the last two lines.

## Lines

A command has the pen and one or more figures. A figure has points and a
type: lines, one horizontal or vertical line, curves, or an ellipse. A point has
a resolution of 1/16 pixel. The last pixel of a line is not drawn.

Each pixel of a line is at the nearest position. If two positions have the
same distance, the lower number is correct. The dashes continue around the
corners. If the clip area is not one rectangle, the server sends the numbers of
the visible pixels for each line.

## Colors

On a screen with 256 colors, the standard 16 colors have the numbers 0 to 6, `F8`,
7, and `F9` to `FF`. The server can change all numbers from 0 to 254.

The mouse pointer has a mask, and a second mask or a color picture. If the two
masks are 1, Windows inverts the screen. SolidVNC shows black there.

## Tests

`tests/support/ica_server.h` makes synthetic commands. `tests/ica/test_thinwire.cpp`
compares their results with small pictures in text form. We also compared
the decoder with real WinFrame 1.6 and MetaFrame XP servers: after a command
that draws all of a window again, the picture must stay the same.
