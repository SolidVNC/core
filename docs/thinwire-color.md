# The full-color picture format of Citrix

MetaFrame XP and all later servers use this format when the client has 32768 or
16 million colors. It uses the same virtual channel as
[the older format](thinwire.md). The server selects the format with its first
command: `83` for the older one, and `90` for this one. The code is in
`src/ica/color_*.cpp`.

## The parts of the decoder

| Class | Function |
| --- | --- |
| `Thinwire` | Reads the command numbers, and selects the decoder for the format |
| `PictureDecoder` | The base class of the two decoders, `PaletteThinwire` and `ColorThinwire` |
| `ColorThinwire` | The commands, and the surfaces that the server draws on |
| `ColorCanvas` | The pixels of a surface, and the raster operations. The older format has the same template class with color numbers. |
| `ObjectRing` | The memory for the objects |
| `ColorBitmap` | Reads a picture object |
| `PixelLine` | The pixels of a line. The two formats use it. |

## Numbers

All numbers are little-endian, with the exception of the long positions below.

**Variable number.** Each byte has 7 bits, and the low bits are first. The
highest bit tells that one more byte follows.

**Distance.** A horizontal and a vertical number with signs. The highest bits of
the first byte tell the format:

| First byte | More bytes | Horizontal | Vertical |
| --- | --- | --- | --- |
| `000xxxxx` | 0 | 5 bits | 0 |
| `001yyyyy` | 0 | 0 | 5 bits |
| `010xxxxx` | 1 | 5 bits | The next byte |
| `011yyyyy` | 1 | The next byte | 5 bits |
| `10yyyyyy` | 3 | The last 2 bytes, high byte first | 14 bits: this byte and the next one |
| `11yyyyyy` | 7 | The last 4 bytes, high byte first | 30 bits: this byte and the next 3 bytes |

**Position and size.** The two numbers have no signs:

| First byte | More bytes | Horizontal | Vertical |
| --- | --- | --- | --- |
| `00yyyxxx` | 0 | 3 bits | 3 bits |
| `01yyyyyy` | 1 | The next byte | 6 bits |
| `10yyyyyy` | 3 | The last 2 bytes, high byte first | 14 bits |
| `11yyyyyy` | 7 | The last 4 bytes, high byte first | 30 bits |

**Area.** A distance from the last position on the surface, and a size. Each
surface has its own last position. In the tables below, "point" is a distance
from the last position. A "part" is a position and a size in a picture.

**Color.** With 24 bits, three bytes: red, green and blue. With 15 bits, two
bytes: red is in the bits 10 to 14, and blue is in the bits 0 to 4.

## Commands

| Number | Data | Function |
| --- | --- | --- |
| `90` | Refer to the text below | Start a screen |
| `91` | Flags, hotspot, objects | Change the pointer |
| `92`, `BC` | | Hide the pointer, or show the last one again |
| `93` | | Draw on the full surface |
| `94` | Area | Draw only in this area |
| `95` | Point, object | Draw only in these rectangles |
| `96` | Color | Use a brush with one color |
| `97` | Flags, objects, position | Use a brush with a pattern |
| `98` | | Draw the background of a text, or stop this |
| `99`, `9A` | Color | Set the color of the text, or of its background |
| `9B` | First number, object | Change the palette |
| `9C`, `9D` | (Color), area | Fill an area. `9D` has a new color. |
| `9E`, `9F` | (Color), area | The same, but ignore the clip area |
| `A0` | Part, object, point | Show a part of a picture |
| `A1` | Object, point | Show a picture |
| `A2` | Operation, area, point | Copy an area of the surface |
| `A3` | Operation, ... | Fill with the brush, or draw a picture |
| `A4` | Area, count minus 1, point, objects | Draw text |
| `A5` | Flags, ... , point, object | Draw lines |
| `A6`, `A7` | Length, data | A new object |
| `A8`, `A9` | Length, data | More data for the last object |
| `AD` | Count, bits | Remove the oldest objects |
| `AE`, `AF` | Number (2 bytes) | Start a stopwatch, or ask for its time |
| `B0` | 20 bytes | A mark for an automatic connection. SolidVNC ignores it. |
| `B1` | Number, area | Keep an area of the surface |
| `B2`, `B3` | Number | Show a kept area again and forget it, or only forget it |
| `B4` | Number (variable), size | Make a hidden surface, and use it |
| `B5`, `B6` | Number (variable) | Remove a surface, or use it. The screen has the number 0. |
| `BE` | 1 byte | The end of a picture |

An object number has 2 bytes. An operation is the high byte of a Windows ROP3
number.

**Start (`90`).** The version (1 byte), a key (4 bytes), the colors (1 byte: 4
is 15 bits, 5 is 24 bits), the size, and five variable numbers: the memory and
the number of objects (as powers of 2), the largest object, and two values that
SolidVNC does not use. From version 3, there is a number n (2 bytes), a length
(2 bytes) and n more bytes. MetaFrame XP sends an older version.

The client answers with the ICA command `3A`: `15` and the key. The answer to
the stopwatch is `14`, the number (2 bytes) and the milliseconds (4 bytes).

**Flags for pictures (`91`, `97`, `A3`).** `01`: an object with colors comes
before the picture object. `02`: a part follows, or the position of the
pattern. `04`: the source is a surface, not an object. The command `A3` has
flags only if its operation uses a source.

**Show a picture (`A0`, `A1`).** These commands ignore the clip area.

## Objects

The client keeps the objects in a ring of memory. A new object replaces the
oldest ones, and the server knows which objects are available. Each object
starts at a position that is a multiple of 4, after 4 bytes that the client can
use. An object that starts before the end of the ring continues after it.

The command `AD` has one bit for each of the oldest objects. An object with the
bit 1 stays: it becomes a new object, with a new number. The objects with the
bit 0 are not available after this command.

The first byte of an object is its type:

| Type | Contents |
| --- | --- |
| 1 | A picture |
| 2 | A letter: the size minus 1, an offset, a distance, and one bit for each pixel |
| 3 | Colors: the count minus 1, then red, green and blue for each color |
| 4 | Colors: the count minus 1, then a number in the palette of the screen for each color |
| 5 | A clip area: the size of the first rectangle, the count minus 2, then the distance to each rectangle and its size |

The object with lines has the type of the lines as its first byte.

## Pictures

After the type, a picture has a byte with the compression (the high 4 bits) and
the format (the low 4 bits), and the size minus 1. The formats 1, 2 and 3 have
color numbers with 1, 4 and 8 bits. The formats 4 and 5 have colors with 15
bits (2 bytes) and 24 bits (3 bytes: blue, green, red).

Less than 32 bytes of pixels have no compression. The Linux agent also sends
pictures that have no data after the size. These pictures draw nothing.

**Pictures with 8 bits or more.** Each command gives some pixels, and then a
run. Bit 7 is the type of the run: 0 is the last color again, 1 is a copy of the
pixels above it. Bit 6 tells if the pixels are new colors. If not, the pixels
alternate between the last two colors. The bits 0 to 5 are the lengths:

| Code | Pixels | Run minus 1 |
| --- | --- | --- |
| 0 to 22, 23 | 0 | 0 to 22, or a length follows |
| 24 to 34, 35 | 1 | 0 to 10, or a length follows |
| 36 to 40, 41 | 2 | 0 to 4, or a length follows |
| 42 to 52, 53 | 3 to 13, or a length follows | 0 |
| 54 to 58, 59 | 3 to 7, or a length follows | 1 |
| 60 to 61, 62 | 3 to 4, or a length follows | 2 |
| 63 | A length follows | A second length follows |

A length has 1 byte. `FF` comes before 2 bytes, and `FFFF` comes before 4 bytes.

If bit 6 is 0, one more pixel with the other color follows the run. This is
because the run stopped there, thus the color must be different.

**Pictures with 1 or 4 bits.** The commands work with full bytes. Bit 7 is the
type of the run, the bits 4 to 6 are the number of new bytes (7: a length
follows), and the bits 0 to 3 are the run minus 1 (15: a length follows).

**Compression 1** has the new pixels as they are.

**Compression 2** is for the formats 4 and 5. The decoder keeps a balance, which
starts at -10. If the balance is more than 0 at the start of a command, all
new pixels of the command are differences. If not, they use a color table.

- The color table has 64 pairs, which start with frequent colors. The first
  colors are a part of the format, because the server uses their positions. A byte from 0
  to 127 is a position in the table, and decreases the balance. The second
  color of a pair changes its position with the first one. A byte from 128 comes
  before a new color, and increases the balance. The new color goes into the
  pair that a calculation with its bits gives (`hash()` in `color_bitmap.cpp`).
- A difference has a number for each of red, green and blue. Small differences
  have short formats, which increase the balance. Long formats decrease it. The
  low bit of each number is the sign. The server adds the full color as one
  number, thus blue can change green.

## Text

The first letter is at the point of the command. For each subsequent letter, the
client first adds the distance in the object, then draws the letter at the
offset, and then adds the width of the letter.

## Lines

The flags of `A5` have the type of the lines (bits 0 to 2). `08` comes before a
new operation (1 byte, a Windows ROP2 number), and `10` comes before a new color.

- **Type 1** has the count minus 1 (2 bytes), and the distance to each point.
- **Type 0** has lines in the eight main directions. It has groups, and each
  group has the change of the direction, the count minus 1, and one byte for each
  line: bit 7 tells that the line is visible, bit 6 comes before a step around a
  corner, and the bits 0 to 5 are the length. If the length is 0, a variable
  number follows.

There are 16 directions, because each of the 8 directions has a corner on the
left and a corner on the right. The last pixel of a line is not drawn.

## Pointers

The picture of the pointer has the same size as its mask. A pixel of the mask
with the bit 1 is transparent. If the flag `01` is set, there is no picture, and
the mask has two parts as in [the older format](thinwire.md#colors).

## Tests

`tests/support/color_script.h` makes synthetic commands and compresses
pictures. `tests/ica/test_color_thinwire.cpp` compares the results with small
pictures in text form, and `tests/ica/test_color_bitmap.cpp` examines each
format. We also compared the decoder with the real Linux agent: after a
program drew lines, text, pictures and copies, the picture of the client and
the screen of the server were the same.

## Source

The facts are from MetaFrame XP, the Linux agent 2212, and their clients. Refer
to [the sources of ICA](ica.md#sources).
