# The channel between two SolidVNC computers

Chat, file transfer, sound and printing are not in the VNC standard. Two SolidVNC
computers use this channel for them. It is a part of the usual VNC connection,
and it does not change the picture or the input.

The third column tells what the core has now.

| Function | Direction | State |
| --- | --- | --- |
| Chat | The two directions | Ready |
| Files | The two directions, each with its own permission | Ready |
| Sound | From the server to the client | Ready |
| Printing | From the server to the client | Ready |

## Rules

- **The channel needs encryption.** Without it, the two sides do not offer the
  channel.
- **The server decides.** It tells the client which functions are permitted,
  and it can change them at each time. The server also ignores data that is not
  permitted, thus it does not trust the client.
- **The picture goes first.** All data has small parts. The server sends one
  part and then looks for changes of the picture.
- **Each side limits its memory.** A side never must keep more data than it
  permitted before.
- **Other VNC programs see no difference.** They do not offer the channel, and
  the other side then sends nothing.

## Start

1. The client puts the number `0x535A0002` in its SetEncodings message.
2. The server answers with its Features message. A server without the channel
   ignores the number.
3. The client answers with its Features message.
4. The functions that are in the two messages are in use.

Before step 2, the client sends no message of the channel. A new Features
message replaces the one before.

## Messages

The two directions use the same message:

| Size | Value |
| --- | --- |
| 1 byte | `0x53`, the type of the VNC message |
| 1 byte | The part of the channel: 0 control, 1 chat, 2 files, 3 sound, 4 printing |
| 2 bytes | The length of the data |
| The length | The data |

All numbers are big-endian. The type `0x53` is not in the public list of VNC
messages.

A receiver ignores a message if it does not know the part or the type of the
data, and if the function is not in use. It also ignores more data after the
known values. A new version can thus add functions. A known message that is too
short is an error, and the connection stops.

## Control

| Size | Features message |
| --- | --- |
| 1 byte | 1 |
| 4 bytes | The functions that this side permits. Each one has a bit. |

| Bit | Function | Name in `Feature` |
| --- | --- | --- |
| 0 | Chat | `Chat` |
| 1 | Files from the client to the server | `FilesToServer` |
| 2 | Files from the server to the client | `FilesToClient` |
| 3 | Sound from the server to the client | `Sound` |
| 4 | Printing at the client | `Printing` |
| 5 | The client can record the session | `Recording` |

| Size | Recording message |
| --- | --- |
| 1 byte | 2 |
| 1 byte | 1 if this side records the session now, 0 if not |

A side sends the Recording message when its recording starts or ends, and after
its Features message if it records then. Refer to
[session recordings](session-recordings.md#tell-the-people). A client always
offers the channel on an encrypted connection, also if it has none of the
functions. Thus a server can always tell it about a recording.

| Size | Network cards message |
| --- | --- |
| 1 byte | 3 |
| 1 byte | The number of cards |
| For each card: | |
| 6 bytes | The hardware address |
| 4 bytes | The IPv4 broadcast address of its network |

Only the server sends this message, after its Features message and when the
cards change. The client keeps the cards. When the computer sleeps or is off,
the client can start it with a magic packet (Wake-on-LAN). `wakeComputer()` sends
the packet with UDP to port 9 of the broadcast address, and of all networks of
the client.

The permissions for the screen, the keyboard, the mouse and the clipboard are
not here, because they also apply to other VNC programs. The server program
applies them.

## Chat

| Size | Chat message |
| --- | --- |
| 1 byte | 1 |
| 1 byte | The length of the name |
| That length | The UTF-8 name of the person who wrote the text |
| The remaining bytes | The UTF-8 text, 1 to 16384 bytes |

The receiver replaces incorrect UTF-8 sequences. The name is usually empty,
because each side knows the user of the other side from the sign-in. A server
with more than one client can send the text of one client to the others, and it
then gives the name. The server ignores a name from a client, because a client
could give an incorrect name.

## Files

One side offers a file, and the other side accepts or refuses it. No side can
read a file or a directory that the other side did not offer. The server
program decides where a file goes, and the client user does the same.

Each message starts with its type (1 byte) and the number of the transfer (4
bytes). The sender of the file selects the number. The client uses odd numbers and
the server uses even numbers, and no side uses a number again.

| Type | Sent by | Other data |
| --- | --- | --- |
| 1, offer | The sender | Size (8 bytes), time of the last change in seconds since 1970 (8 bytes), name (UTF-8, up to 1024 bytes) |
| 2, accept | The receiver | The first position to send (8 bytes), the limit (4 bytes) |
| 3, data | The sender | Up to 32768 bytes of the file |
| 4, received | The receiver | The position after the bytes that are on the disk (8 bytes) |
| 5, end | The sender | None. All of the data was sent. |
| 6, stop | The two sides | The reason (1 byte): 0 cancelled, 1 refused, 2 no access to the file, 3 no space on the disk, 4 interrupted, 5 other |
| 7, saved | The receiver | None. The complete file is on the disk. |
| 8, print job | The server | Offers a [print job](#printing) |

- The sender stops when the data after the last position is equal to the
  limit. The usual limit is 1 MB. A slow disk thus does not fill the memory.
- The first position is not 0 if the receiver has a part of the file from an
  earlier connection. The size and the time must be the same as before.
- An offer can stay without an answer, and a last position can stay the same,
  for example while the screen of the server is locked. This is a pause. No
  side stops a transfer because of the time.
- The receiver sends no "received" message after the end message. The sender
  keeps the transfer until the "saved" message, thus it knows that the file is
  safe.
- After the reason "interrupted", the sender can offer the same file again, and
  the receiver can continue from its last position.
- The name can have directories with `/` between them, for a folder. The
  receiver does not trust it. It refuses a name that is empty, has `..`, `\`,
  `:` or a control character, starts with `/`, or is a device of Windows. It
  also refuses a part that ends with a dot or a space.
- The receiver writes to a temporary name, and gives the file its name at the
  end message. It also compares the size.
- A side stops all transfers in a direction when that permission ends. It also
  sends the stop messages, because the other side can have offered a file
  before it knew about the change.
- Each side can stop a transfer at each time. Messages for a transfer that does
  not exist now are thus not an error. Other incorrect messages are an error,
  for example more data than the limit.
- There can be 4 transfers at one time in each direction, and 4 print jobs. The
  sender keeps the
  other files for later.

### Files in the program

The `rfb` library does not use the disk. `PeerFiles` has the functions, and
`PeerListener` has the events. Most programs do not use them directly, but use
[`FileExchange`](#files-on-the-disk). The client gets `PeerFiles` from
`Session::files()`, and the server gets it from `ServerSession::files()`. The
two sides have the same functions.

| Step | Sender | Receiver |
| --- | --- | --- |
| 1 | `offer()` | `onFileOffered()` |
| 2 | `onFileAccepted()` | `accept()`, now or later |
| 3 | `send()` while `room()` is not 0 | `onFileData()`, and `confirm()` after the disk has the data |
| 4 | `end()` | `onFileEnded()` |
| 5 | `onFileSaved()` | `saved()` after the file has its name |

- The events come in the thread of the session. This thread must not wait for
  the disk, thus the program writes the data in a different thread.
- All threads can call the functions.
- To make a pause, the receiver does not call `confirm()`.
- `isSafeFileName()` has the rules for the names. The core uses it before
  `onFileOffered()`. The program must also make sure that a directory in the
  path is not a link to a different location.
- The session keeps up to 1 MB for each transfer that it sends, also if the
  other side gives a larger limit.

### Files on the disk

The library `solidvnc::files` does all of the steps in the table above.

| Class | Function |
| --- | --- |
| `FileExchange` | Has the list of the transfers of all connections, and operates them in its own thread |
| `FileExchangeEvents` | A base class for the listener of a session. It gives the file events to a `FileExchange` |
| `FileDesk` | The interface to the disk. Its functions do not wait, and its results come later |
| `LocalFiles` | A `FileDesk` with the access of the program, in its own thread |
| `filesToSend()` | Makes the list of files for a file or a folder |

A program that operates as a service derives a class from `FileDesk`, and
gives the work to a process with the access of the user.

- `onTransfersChanged()` comes up to 10 times each second. `transfers()` then
  gives a copy of the list.
- A received file never replaces a file. If there is one with the same name,
  the new name gets a number, for example `report (1).txt`.
- While a transfer is active, the file has a name such as
  `report.txt.1f2e3d4c.part`. The number comes from the source, the name, the
  size and the time of the file. Thus only the same file from the same source
  can continue.
- The part stays on the disk if the connection ends, or if a different person
  uses the computer. All other causes delete it.
- A link in the directory for the received files stops a transfer that would
  go through it. `filesToSend()` does not follow the links in a folder.
- `onDeskChanged()` tells that a different person uses the computer. The
  transfers of the last person stop. If the same person comes back, for
  example after a pause, they continue.

### Files and the picture

The server sends one part of a file after each update of the picture. Chat and
the answers for files go before the parts of files. On the client, the threads
get the connection in the sequence of their requests (`FairMutex`). A key or a
mouse message thus waits for one part and not for the full file.

## Sound

| Type | Other data |
| --- | --- |
| 1, format | The method (1 byte), the channels (1 byte), the samples of each channel in one second (4 bytes) |
| 2, data | The sound, usually for 20 ms |

| Method | Data |
| --- | --- |
| 0 | Signed 16-bit samples, little-endian, left and then right |
| 1 | One Opus packet, with up to 120 ms |

The format has 1 or 2 channels, and 8000 to 192000 samples in each second.
Opus has 8000, 12000, 16000, 24000 and 48000. For other values, the server
uses method 0. It does not change the sample rate, thus a server program must
record with 48000 if the system can do it.

| Sound with 48000 samples and 2 channels | Method 0 | Method 1 |
| --- | --- | --- |
| Network | 1536 kbit/s | 128 kbit/s |
| Processor time of the server | Almost none | 0.9 % |
| Processor time of the client | Almost none | 0.3 % |

`ServerOptions::soundBitRate` changes the 128 kbit/s. The times are for one
core of a 64-bit processor.

A new format message can come at each time, for example when a person selects a
different sound device.

The server keeps not more than 200 ms of sound that waits. If the network is
too slow, it removes the oldest sound, because late sound does not help. Sound
goes before the parts of files. The server program gives the sound to
`ServerSession::sendSound()`, and the client gets it with `onSound()`, which is
also the event for the sound of RDP.

The server sends the format again when the sound starts again after a change of
the permission. The client ignores the sound of a method that it does not know.

## Printing

[Printing](printing.md) tells how the programs use this part. The client sends
this message with the number 4 of the channel, when printing starts to be in
use and after each change:

| Size | Printer message |
| --- | --- |
| 1 byte | 1 |
| 1 byte | The properties, with one bit for each: 0 prints PDF, 1 prints XPS, 2 has colors, 3 prints on two sides |
| 2 bytes | The dots in 25.4 mm, or 0 |
| 2 bytes | The width of the paper in 0.1 mm, or 0 |
| 2 bytes | The height of the paper in 0.1 mm, or 0 |
| The remaining bytes | The UTF-8 name, up to 255 bytes. Without a name, there is no printer. |

A print job is a file transfer from the server to the client. It uses the
messages and the rules of [the files](#files), but its offer is different:

| Size | Print job message |
| --- | --- |
| 1 byte | 8 |
| 4 bytes | The number of the transfer |
| 8 bytes | The size |
| 8 bytes | The time, in seconds since 1970 |
| 1 byte | The format: 0 page images, 1 PDF, 2 XPS |
| 1 byte | The sides: 0 one, 1 two with the long edge, 2 two with the short edge |
| 1 byte | 1 to print with colors, 0 for gray |
| 2 bytes | The copies, 1 to 999 |
| The remaining bytes | The UTF-8 title, up to 1024 bytes |

The title is only for the screen, and it is never a file name. The client
refuses a job with a format that its printer message does not have.
