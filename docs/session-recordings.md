# Session recordings

`solidvnc::record` writes a session to a file and plays it. The file has the
picture, the mouse pointer, the sound and the chat. It is different from the
[recordings of the tests](testing.md#recordings), which have all bytes of a
connection.

## Rules

- **A recording never has keys, passwords or the clipboard.** The recorder has
  no function for them. But a password that the screen shows is in the picture.
- **The connected people must know it.** Refer to
  [Tell the people](#tell-the-people).
- **The client needs a permission** to record a SolidVNC server. This is
  `Feature::Recording`, and it is off at the start.
- **The recorder does not stop the session.** It has its own thread. If the disk
  is slow, the recording has fewer pictures, but the session has the same speed.
- **A power failure does not damage the file.** It is then only without its
  end, and the player can use it.

A recording starts only when the program makes a `Recorder`. The file has no
encryption. Put it in a directory that only the owner can open.

## Record

`Recorder` gets the picture from a `ServerScreen`:

- A server gives the screen that it shares with its clients.
- A viewer makes a `ServerScreen`, and calls `update()`, `resize()`,
  `setCursor()` and `setName()` in the events of its listener. This operates
  with VNC, RDP and Citrix sessions.

The program gives the sound and the chat with `addSound()` and `addChat()`.
`pause()` makes a pause, and the recording then has no data from that time.

`createRecording()` makes the file for the recorder. Only its owner can read it.
The function does not replace a file. Windows uses the permissions of the
directory. The name must end with `kFileExtension`, which is `.svr`. The recorder
accepts all types of `OutputStream`, thus a program can also use a different
destination. If `write()` fails, for example because the disk is full, the
recording ends and the program gets a message.

## Play

`openRecording()` opens a file for the player. `Player` is a `Session`, thus a
viewer shows a recording in the same window as a connection. It has more functions: `pause()`, `setSpeed()`, `seek()`,
`position()` and `duration()`. At the end of the file, it waits for `seek()` or
`stop()`. There is sound only at the usual speed.

The player does not trust the file. `fuzz_record` tests it with random data.

## Tell the people

Before a recording starts, call `announceRecording(true)` of the session. The
other side gets `onRecordingChanged()` and shows it to its user. A server calls
the function for each client, and also for each client that connects later.

| Result | Meaning |
| --- | --- |
| `Told` | The other side has the message. |
| `NotPermitted` | The server does not permit the client to record. Do not record. |
| `CannotTell` | The other side is a different VNC program, RDP or Citrix, or there is no encryption. Ask the user to tell the people, or do not record. |

The other computer shows the message only if its program is correct. Also, no
program can prevent a recording with a camera or a different program. The
permission is a rule for correct programs, and not a protection from an attack.

[The channel between two SolidVNC computers](peer-channel.md#control) has the
message.

## Size and speed

`bench_record` records 30 changes of a 1920 x 1080 screen, and then goes to the
end of the recording. The time is for a 64-bit processor.

| Load | Size of each picture | Time to go to the end |
| --- | --- | --- |
| Type text | 0.2 KB | 3 ms |
| Open a window | 3 KB | 63 ms |
| Scroll | 12 KB | 74 ms |
| Go to a different window | 11 KB | 35 ms |
| A photo with noise that changes fully | 2.7 MB | 250 ms |

The sound needs 16 KB in each second. A screen without changes needs no data.
The default is not more than 10 pictures in each second.

## File format

All numbers are big-endian. The file starts with this header:

| Size | Value |
| --- | --- |
| 16 bytes | `SolidVNC session` |
| 4 bytes | The version, 1 |
| 8 bytes | The start, in seconds since 1970 (UTC) |

Then there are blocks until the end of the file:

| Size | Value |
| --- | --- |
| 1 byte | The type |
| 4 bytes | The time in milliseconds from the start, without the pauses |
| 4 bytes | The size of the data, up to 8 MB |
| The size | The data |

| Type | Data |
| --- | --- |
| 1, start | The width and the height (2 bytes each), the number of screens (1 byte), and the screens in the format of the ExtendedDesktopSize encoding |
| 2, picture | The number of rectangles (2 bytes), and the rectangles in the format of a VNC update, with the [zstd encoding](zstd-encoding.md). More rectangles come for the same picture. |
| 3, last picture | The same as type 2. The picture is then complete. |
| 4, pointer | The width, the height and the position of the hot spot (2 bytes each), and the pixels as 4 bytes: alpha, red, green, blue |
| 5, name | The UTF-8 name of the computer |
| 6, sound | The type and the data of a [sound message](peer-channel.md#sound) |
| 7, chat | The data of a [chat message](peer-channel.md#chat), without its type |
| 8, end | The list of the segments |

A block of type 1 starts a segment. The name, the pointer and the full picture
come immediately after it, and the compression does not use data from before.
Thus the player can start at each segment. There is a new segment when the size
changes. There is also one after 30 seconds, if the segment is then 4 times
larger than its first picture. This rule keeps `seek()` quick, and the full
pictures need not more than approximately a quarter of the file.

The end block has the number of segments (4 bytes), and then the time (4 bytes)
and the position in the file (8 bytes) of each. Its last 16 bytes are the
position of the end block (8 bytes) and the text `SVNCEND` with a line feed. If
they are missing, the player reads the starts of all blocks and finds the
segments itself.

A player ignores blocks with an unknown type.
