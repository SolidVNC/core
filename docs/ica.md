# The ICA protocol of Citrix

ICA is the protocol between a Citrix client and a Citrix server. Citrix does
not publish a specification. This page has the facts that we know, their
sources, and the parts that are not known.

**SolidVNC cannot open a Citrix session yet.** It can find an ICA server,
list the servers and the applications of an old Citrix farm, and record a
session of a different client.

**No part of this had a test with a real Citrix server.** The tests use
synthetic data.

## Rules for this work

1. Do not decompile or disassemble Citrix software.
2. Do not copy code from a different program, for example the scripts of
   Nmap. You can use the facts that it shows.
3. Write the source of each fact on this page.
4. Get the advice of a lawyer before you record a session with the Citrix
   client. The [Citrix agreement](https://www.cloud.com/legal) has limits for
   the analysis of its products, and the law on this is different in each
   country.

## Known facts

### The connection

| Fact | Source |
| --- | --- |
| The server uses TCP port 1494. | 1 |
| With Session Reliability, ICA goes through the Common Gateway Protocol (CGP) on port 2598. | 2 |
| The server speaks first. It sends the bytes `7F 7F 49 43 41 00` again and again. | 3 |

### The buffers

Each side collects its packets in a buffer, and sends a header before it.
The header is a little-endian value of 16 bits. (Source 1)

| Bits | Contents |
| --- | --- |
| 0 to 13 | The length. The maximum is 1460. |
| 14 and 15 | The priority: 0 is high, 1 is medium, 2 is low, 3 is background. |

Servers before MetaFrame 1.8 Feature Release 1 have no priority. All of the
16 bits are the length. This is also true if only one side knows the
priorities.

An ICA packet has one command byte, then optional data. The maximum is 2048
bytes. If the compression or the encryption is on, more headers come before
the packets.

### The layers

The configuration file of the WinFrame 1.6 client (source 8) gives the
protocol layers of each connection type. For TCP/IP they are:

| Layer | Name in the file | Function |
| --- | --- | --- |
| 1 | `RFrame` | The header that divides the stream into buffers |
| 2 | `Encrypt` | The encryption |
| 3 | `Compress` | The compression |
| 4 | `ICA 3.0` | The commands, the text screen and the virtual channels |

The file has an `On` value for each of the layers 1 to 3. Thus it is possible
that the client can operate without encryption and without compression. A
recording is then much easier to read. The buffers have a maximum of 530
bytes in this version.

A serial connection uses `Frame` and `Reliable` in place of `RFrame`. They
add a 16-bit CRC and send lost data again.

The virtual channels of this version are for the graphics (`Thinwire3.0`),
the disks, the printers, the clipboard and the serial ports.

### The ICA Browser service

Old servers have this service on UDP port 1604. It gives the names of the
servers and of the published applications. (Source 4)

The requests start with these bytes. All other bytes are 0, with the
exceptions below.

| Position | Contents |
| --- | --- |
| 0 | The length of the packet, 16 bits, little-endian |
| 2 | 1 |
| 3 | The type: `30` starts, `36` comes before the application list, `32` asks for a list |
| 4 | `02 FD A8 E3`. The function is not known. |

The type `30` has 30 bytes, `36` has 32 bytes, and `32` has 42 bytes. In the
type `32`, byte 28 is `01` for the servers or `21` for the applications, and
byte 30 is `02`.

The answer to the type `32` has the length at position 0. Byte 30 is 1 in
the last packet. The names start at position 40, with a zero byte after each
name.

### The password

The "basic" encryption of ICA only mixes the bytes with a key of one byte. It
does not protect a password. (Source 5) SolidVNC must tell the user about
this, as it does for the VNC password.

## Parts that are not known

- The answer of the client to the first bytes, and the start of a session.
- If the length in a buffer header includes the header.
- The values of the command bytes.
- The headers for the compression and the encryption, and their algorithms.
- The sign-in, and the tickets of modern servers.
- The start of a virtual channel, and the channels for the picture, the
  keyboard and the mouse. Two expired patents (sources 6 and 7) describe the
  text and the cache of the old picture channel, but not fully.
- All of the picture formats of modern servers.
- The CGP protocol.

## How to learn more

`icaprobe record` stays between a client and a server, and writes the data of
the two directions to a [recording](testing.md#recordings).

1. Use a server that you own, and a test account with a password that you use
   for nothing else. **The recording contains the password and the screen.**
2. On the server, set the encryption to "Basic". Switch off Session
   Reliability, TLS and, if possible, the compression.
3. Start the recorder on the computer of the client:

   ```sh
   build/tools/icaprobe record session.rec citrix-server
   ```

4. Connect the client to `127.0.0.1`, port 1494.
5. Do only one thing in each recording, for example sign in, or press one
   key. Then close the session. The program writes the file at the end.

An old server, for example WinFrame 1.6, is the best start. Its picture
format is from the time of the patents. The modern formats come later.

The setup program of WinFrame 1.6 starts in QEMU with a 486 processor
(`-M pc,acpi=off -cpu 486 -m 32`). It stops with an error if the processor is
a Pentium.

## Sources

1. Citrix Consulting Services, [ICA Priority Packet Tagging](https://theether.net/download/Citrix/ICA_Priority_Packet_Tagging.pdf), 2001
2. B. van Kaam, [Inside Citrix, chapter nineteen](https://www.basvankaam.com/inside-citrix-chapter-nineteen-the-one-with-the-ica-hdx-protocol/)
3. Praetorian, [documentation of the citrixica package](https://pkg.go.dev/github.com/praetorian-inc/nerva/pkg/plugins/services/citrixica)
4. P. Karlsson, the Nmap scripts [citrix-enum-servers](https://svn.nmap.org/nmap/scripts/citrix-enum-servers.nse) and [citrix-enum-apps](https://svn.nmap.org/nmap/scripts/citrix-enum-apps.nse), 2009
5. D. Song, [Citrix ICA Basic Encryption](https://seclists.org/bugtraq/2000/Mar/330), 2000
6. [US 6118899](https://patents.google.com/patent/US6118899A/en), the compression of text
7. [US 6016535](https://patents.google.com/patent/US6016535), the cache for pictures
8. Citrix, `MODULE.INI` on the DOS client disk of WinFrame 1.6, 1996. It is a text file with comments.
