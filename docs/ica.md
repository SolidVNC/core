# The ICA protocol of Citrix

ICA is the protocol between a Citrix client and a Citrix server. Citrix does
not publish a specification. This page describes the protocol as
`src/ica` uses it. [Thinwire](thinwire.md) describes the pictures.

## What SolidVNC supports

| Server | Support |
| --- | --- |
| Citrix WinFrame 1.6 | The screen, the keyboard and the mouse. 16 or 256 colors, up to 1280 x 1024. |
| MetaFrame XP Feature Release 3 | The same functions as WinFrame. The server uses 256 colors, also when the client asks for 16. |
| MetaFrame 1.8 | No test yet. It is between the two servers above, and it can use the same protocol version. |
| Presentation Server, XenApp, and Citrix Virtual Apps and Desktops | Not yet. Their sign-in and their picture formats are different. |

These functions are not available: sound, the clipboard, the disks, the
printers, strong encryption, and a new screen size in a session.

**The connection has no safe encryption.** The Basic encryption only mixes
the bytes with a key of one byte, and the key is in the data. It does not
protect a password. SolidVNC tells the user about this before the sign-in.

## How we learned the protocol

We used WinFrame 1.6 and MetaFrame XP on virtual machines. We recorded
sessions of their clients, and we examined the client programs. The purpose is
that SolidVNC and the server can operate together. Obey these rules:

1. Do not copy code from Citrix software or from a different program. Write
   the facts on these pages, then write new code from the facts.
2. Do not add Citrix files or recordings with Citrix pictures to this
   repository. The tests make synthetic data.
3. Do not bypass the license functions of a server.

## The connection

The server uses TCP port 1494. All numbers are little-endian.

1. The server sends `7F 7F 49 43 41 00`, which has the text "ICA". It can
   send this again and again. The client sends the same bytes one time.
2. The server and the client exchange the messages of the handshake.
3. All of the data after the handshake is in buffers.

### The handshake

Each message has a type (1 byte), a length (2 bytes) and its data.

| Type | From | Contents |
| --- | --- | --- |
| `00` | Server | Asks for the modules. The data is the highest version of the handshake, which is 2. |
| `01` | Client | One module. The client sends one message for each module. |
| `02` | Server | One module that the server selected. |
| `04` | Client | The client accepts the connection. There is no data. |

After the type `04`, the client waits for the first buffer of the server.
MetaFrame XP stops the connection if the client sends a buffer before it.

The index in the last module of each side is 0.

### The modules

A module is a part of the client program. The server selects the modules for
the session from the list of the client. Each module has a record:

| Position | Size | Contents |
| --- | --- | --- |
| `00` | 2 | The size of the record |
| `02` | 1 | The index. It decreases to 0. |
| `03` | 1 | The class: 0 client program, 2 commands, 3 virtual channel, 4 layer, 5 transport |
| `04` | 2 | The lowest and the highest version |
| `06` | 13 | The file name on the client |
| `13` | 9 | The name of the related module on the server |
| `1C` | 8 | The date and the size of the file |
| `24` | | The values of the module |

The client sends these modules in this sequence:

| Name on the server | Function |
| --- | --- |
| (no name) | The client program, with the name of the computer |
| (no name) | TCP |
| `PDRFRAME` | The buffers, layer `09` |
| `PDCRYPT1` | The Basic encryption, layer `0B` |
| `PDCOMP` | The compression, layer `0C` |
| `WDICA` | The commands, and the modes of the text screen |
| `vdtw30` | The picture channel, with the screen size and the cache size |

The server sends back a record for each layer that it uses, from the outer
layer to the inner layer. Position `08` has the number of the layer.

The name of the computer is not plain text. Each byte is XOR the byte before
it, and XOR a key in the record. Our key is 0.

### The buffers

Each buffer starts with a header of 2 bytes. The bits 0 to 13 are the length
of the data that follows. The bits 14 and 15 are the priority: 0 is high, 1 is
medium, 2 is low, 3 is background. (Source 1) Servers before MetaFrame 1.8
Feature Release 1 always send the priority 0. The client does not use the
priority. The maximum length from WinFrame is 528. The commands are one
continuous stream: a command can start in one buffer and end in the next one.

### The Basic encryption

Each buffer starts with a type byte:

| Type | Contents |
| --- | --- |
| 0 | Plain data |
| 1 | Encrypted data |
| 2 | The server starts the encryption. The client answers with `04 00 K`. K is its random key. |
| 6, 7 | The server changes the mode. Refer to the text below. |

An encrypted byte is `plain XOR K XOR previous`. "Previous" is the encrypted
byte before it in the same direction. It starts as `K OR 43`.

After the sign-in, the server sends the type 6 or 7 with 64 encrypted bytes.
The last 9 characters are `OffCrypt ` (type 6) or `PermCrypt` (type 7). The
other bytes are random. The client answers with the same type and 64 bytes of
its own. After that, the buffers have no type byte. With type 6, the data is
plain. With type 7, all data is encrypted. WinFrame uses type 6, thus only the
sign-in is encrypted.

### The compression

Each buffer starts with a byte of flags:

| Flag | Function |
| --- | --- |
| `04` | Start. The client answers with `04`. |
| `02` | Remove all of the strings from the dictionary |
| `01` | The data is compressed |

The method is LZW, and the dictionary continues from one buffer to the next:

- A code that starts with the bit 0 is one byte, in the next 8 bits.
- A code that starts with the bit 1 is a string. The other bits are the
  number of the string after all of the bits change their value.
- The first string has the number 0. The codes for strings start with a
  length of 2 bits, and get longer when the dictionary grows.
- At 2047 entries, the two sides empty the dictionary.
- Each buffer starts with a new code, and its first code adds no string.

Our client sends its data without compression.

## The commands

A command has a number, an optional length and its data. `src/ica/commands.cpp`
has the length of each command. The client uses only these:

| Number | From | Function |
| --- | --- | --- |
| `05` | Server | The end of the session |
| `0A` | Client | One scan code |
| `0B` | Client | The number of scan codes (1 byte), then the scan codes |
| `0D` | Client | One mouse event |
| `1B` | Server | Sound a tone |
| `2F` | Server | One byte for a virtual channel: the channel and the byte |
| `30`, `31` | Server | Data for a virtual channel. The length has 1 or 2 bytes, and the first byte of the data is the channel. |

The server also sends commands for a text screen. The client ignores them,
because Windows programs do not use them.

The picture channel has the number 9.

### The keyboard

The client sends the scan codes of an IBM PC (set 1). `80` is added when a key
goes up. The cursor keys and some other keys have the prefix `E0`. The server
changes the codes to characters with its keyboard layout. SolidVNC sends the
codes of a US keyboard. It also moves the Shift key when a character needs it.

### The mouse

A mouse event has a horizontal and a vertical position (2 bytes each) and a
byte of flags. The positions go from 0 to 65535 on the full screen.

| Flag | Function |
| --- | --- |
| `01` | The mouse moved |
| `02`, `04` | The left button goes down, up |
| `08`, `10` | The right button goes down, up |
| `20`, `40` | The middle button goes down, up |

## The ICA Browser service

Old servers have this service on UDP port 1604. It gives the names of the
servers and of the published applications. (Source 3)

The requests start with these bytes. All other bytes are 0, with the
exceptions below.

| Position | Contents |
| --- | --- |
| 0 | The length of the packet, 16 bits |
| 2 | 1 |
| 3 | The type: `30` starts, `36` comes before the application list, `32` asks for a list |
| 4 | `02 FD A8 E3`. The function is not known. |

The type `30` has 30 bytes, `36` has 32 bytes, and `32` has 42 bytes. In the
type `32`, byte 28 is `01` for the servers or `21` for the applications, and
byte 30 is `02`.

The answer to the type `32` has the length at position 0. Byte 30 is 1 in
the last packet. The names start at position 40, with a zero byte after each
name. WinFrame 1.6 sends 36 bytes if there are no names.

## icaprobe

`icaprobe` is a test client. Start it without options to see its commands.

```sh
build/tools/icaprobe servers old-server          # List the servers
build/tools/icaprobe open -o screen.ppm old-server
build/tools/icaprobe record session.rec old-server
build/tools/icaprobe replay session.rec screen.ppm
```

`open` starts a session with the SolidVNC client. `record` stays between a
different client and a server, and writes the data of the two directions to a
[recording](testing.md#recordings). Connect the client to `127.0.0.1`, port
1494. `replay` shows the picture at the end of a recording.

**A recording contains the password and the screen.** Use a test account.

## WinFrame 1.6 in QEMU

The setup program of WinFrame 1.6 starts with a 486 processor
(`-M pc,acpi=off -cpu 486 -m 32`). It stops with an error if the processor is
a Pentium.

## MetaFrame XP in QEMU

MetaFrame XP operates on Windows 2000 Server in the application server mode of
Terminal Services. Without a license, only an administrator can sign in.

The server selects version 1 or 2 of the picture channel for SolidVNC, because
our record for the module `vdtw30` shows that version. MetaFrame XP then uses
the same drawing commands as WinFrame. Its newer client uses different
commands, with more than 256 colors. SolidVNC does not know them yet.

## Sources

1. Citrix Consulting Services, [ICA Priority Packet Tagging](https://theether.net/download/Citrix/ICA_Priority_Packet_Tagging.pdf), 2001
2. D. Song, [Citrix ICA Basic Encryption](https://seclists.org/bugtraq/2000/Mar/330), 2000
3. P. Karlsson, the Nmap scripts [citrix-enum-servers](https://svn.nmap.org/nmap/scripts/citrix-enum-servers.nse) and [citrix-enum-apps](https://svn.nmap.org/nmap/scripts/citrix-enum-apps.nse), 2009
4. [US 6118899](https://patents.google.com/patent/US6118899A/en), the compression of text
5. [US 6016535](https://patents.google.com/patent/US6016535), the cache for pictures
6. WinFrame 1.6 and MetaFrame XP: the recordings of their clients, the client programs, and `MODULE.INI`
