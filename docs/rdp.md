# Our own RDP client

SolidVNC has two RDP clients:

| Library | Class | Protocol code | Systems |
| --- | --- | --- | --- |
| `solidvnc::rdp` | `rdp::ClientSession` | FreeRDP | Windows XP and later, macOS, Linux |
| `solidvnc::rdp_native` | `rdp::NativeSession` | Our own | All systems of SolidVNC, also Windows 95 and DOS |

Our own client replaces FreeRDP. Use `NativeSession` in all new code. The next
version removes `ClientSession`. The two classes are a `Session` and use
the same `rdp::ClientOptions`.

## Functions

| Function | `NativeSession` | `ClientSession` |
| --- | --- | --- |
| Sign-in with NLA (NTLMv2) | Yes | Yes |
| Sign-in with TLS and without NLA | Yes | Yes |
| Sign-in with Kerberos | Windows, and Linux with MIT Kerberos | Only with the FreeRDP of the system |
| A server that sends the user to a different computer | Yes | Yes |
| Screen with 8, 15, 16, 24 and 32 bits | Yes | 32 bits by default |
| Keyboard, mouse and mouse pointer | Yes | Yes |
| License from a server | Yes | Yes |
| Screen size that the server changes | Yes | Yes |
| Screen size that the client changes | Yes | Yes |
| Clipboard, for text | Yes | Yes |
| Sound | Without compression. This uses more data on a slow network. | Yes |
| Graphics pipeline: RemoteFX, ClearCodec, NSCodec and planar | Yes, with 32 bits | Yes |
| H.264 in the graphics pipeline | No | No |
| Printers, local disks, gateway | No | No |

With 32 bits, `NativeSession` tells the server that it has the graphics
pipeline. Windows 8 and Windows Server 2012 and later use it. All other servers
send bitmaps, and a screen with less than 32 bits always gets bitmaps.

The client tells the server that it has no drawing commands and no compression
of the data stream. It refuses a server that uses them anyway.

Only the clipboard channel asks for the flags of each part. If the channel for
the dynamic channels also asks for them, Windows ignores its answers. Then there
is no sound and no new screen size.

## Use it

```cpp
rdp::ClientOptions options;
options.desktopSize = {1024, 768};
options.colorBits = 16;  // Less data, for a slow network or an old computer.
const auto connect = [](const Endpoint& server) { return TcpStream::connect(server); };
rdp::NativeSession session({"example-pc", rdp::kDefaultPort}, connect, listener, options);
SessionResult result = session.run();
```

The sign-in has the same sequence as with the other protocols: `onSecurity()`,
`onIdentity()` and then `onCredentials()`. The user can type `DOMAIN\user` or
`user@domain` as the user name.

The session calls `connect` again if the server sends the user to a different
computer. A second constructor uses an open connection. Such a session cannot
change the computer.

## Accounts of a domain

If the user types a domain, and the server has a name, the operating system
does the sign-in:

| System | Method |
| --- | --- |
| Windows Vista and later | Windows selects Kerberos or NTLM. |
| Windows XP | Kerberos |
| Linux | Kerberos, with the library `libgssapi_krb5` if the computer has it |
| macOS, DOS, iPhone, Android and Windows before XP | None |

If the operating system cannot do this, the client uses its own NTLMv2. It does
not do this after an incorrect password, because the domain can lock the
account after some failures. An account without a domain always uses NTLMv2.

## Servers that send the user to a different computer

A group of servers usually has one address. The first server selects the
computer, and sends a message with the addresses, the account and the routing
data. `NativeSession` then closes the connection and connects to the first
address that answers. GNOME Remote Desktop uses the same message to give the
user the correct session.

- The user confirms the certificate of the new computer, unless the message
  contains that certificate. In this case it must be the same.
- If the message has an encrypted password, the client sends it with RDSTLS.
- The client stops after 5 changes.

## The layers

The files are in `src/rdp/native`.

| File | Function | Specification |
| --- | --- | --- |
| `transport` | Selects the security method, starts TLS, and divides the data into packets | MS-RDPBCGR 1.3.1.1, X.224 |
| `redirection` | The change to a different computer, and RDSTLS | MS-RDPBCGR 2.2.13, 5.4.5.3 |
| `credssp` | NLA. It proves the password, and then sends it. | MS-CSSP |
| `src/sso/kerberos*` | The sign-in with the operating system | MS-KILE, RFC 4121 |
| `ntlm`, `old_crypto` | The password proof, with MD4, MD5 and RC4 | MS-NLMP |
| `der` | The numbers and the sequences in the sign-in messages | X.690 |
| `mcs` | The conference and its channels | T.125, T.124 |
| `license` | The license of the server | MS-RDPELE |
| `share` | The messages of the client: the account, its functions, and the input | MS-RDPBCGR |
| `desktop` | The sequence of a session, and the updates of the screen | MS-RDPBCGR |
| `bitmap` | The compression of the bitmaps | MS-RDPBCGR, MS-RDPEGDI |
| `virtual_channel` | The base class of the virtual channels. It divides and joins their messages. | MS-RDPBCGR 2.2.6 |
| `clipboard_channel` | The clipboard, for text | MS-RDPECLIP |
| `dynamic_channels` | The channels that the server opens during the session | MS-RDPEDYC |
| `display_channel` | The request for a new size of the screen | MS-RDPEDISP |
| `sound_channel`, `sound_player` | The sound, without compression | MS-RDPEA |
| `pointers` | The shapes of the mouse pointer | MS-RDPBCGR |

`input`, `pointer`, `windows_text` and `samples` in `src/rdp` change the keys,
the mouse events, the shapes, the clipboard text and the sound. The two clients share them.

## The graphics pipeline

The files are in `src/rdp/native/graphics`. MS-RDPEGFX is the specification.

| File | Function |
| --- | --- |
| `graphics_channel` | The messages: surfaces, copies, the cache and the frames |
| `bulk` | The compression of the messages. They can repeat the last 2.5 MB of data. |
| `surface_decoder` | The base class of the encodings |
| `clear_codec` | ClearCodec, for text and windows. It is exact. |
| `nscodec` | NSCodec, which ClearCodec uses for photos (MS-RDPNSC) |
| `progressive` | Progressive RemoteFX, for photos. The quality increases in steps. |
| `remote_fx` | RemoteFX with one quality (MS-RDPRFX) |
| `wavelet`, `tiles` | The parts that the two types of RemoteFX share |
| `planar`, `simple_decoders` | The planar method, and pixels without compression |

The server draws on surfaces that are not visible. The client copies the
changes to the screen at the end of each frame. Then it tells the server the
number of the frame. A server that gets no answer sends fewer frames.

A progressive picture can be the difference from the picture before it. Windows
does this also after it deleted the number of that picture. Thus the client
keeps the tiles until the server deletes the surface.

The client offers only version 8 of the pipeline. The later versions add
H.264, which the client does not have here.

Microsoft servers exchange red and blue in planar pictures with color
differences. The client must do the same. Refer to MS-RDPEGDI 3.1.9.1.2.

## Security

- **The client always uses TLS with a certificate.** It refuses a server that
  has only the old RDP encryption, for example Windows XP.
- With NLA, the server proves that it knows the password before the client
  sends it. This proof also contains the key of the certificate. An attacker
  between the two computers cannot make it.
- The user must confirm the certificate in `onIdentity()` before the client
  sends a password or its proof.
- MD4, MD5 and RC4 are weak. The protocol uses them only in the TLS connection,
  and it has no better method without Kerberos. The client refuses NTLM version 1.
- Windows 7 and 8 do not have all of the new ciphers. The client permits the
  CBC ciphers of TLS 1.2 for them, as the last choice. Without an update,
  Windows 7 has only TLS 1.0. The client refuses it.
- `ClientOptions::minimumKeyBits` with the value 256 refuses all 128-bit
  ciphers.

A server can be hostile. `PduReader` examines each length, and an update that
is not correct stops the session. `ClientOptions::maxPixels` limits the
screen. The client ignores a clipboard text that is longer than
`ClientOptions::maxClipboard`. The surfaces together can have 4 times the pixels
of `maxPixels`, and the cache has a maximum of 100 MB. `fuzz_rdp` examines these rules.

## Licenses

A server that counts its clients sends a license. SolidVNC asks for a new one
at each connection, with the name in `ClientOptions::clientName`. Set this to
the name of the computer. Then a server finds the license that it gave before.
The client does not keep the license.
