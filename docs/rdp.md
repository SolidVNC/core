# Our own RDP client

SolidVNC has two RDP clients:

| Library | Class | Protocol code | Systems |
| --- | --- | --- | --- |
| `solidvnc::rdp` | `rdp::ClientSession` | FreeRDP | Windows XP and later, macOS, Linux |
| `solidvnc::rdp_native` | `rdp::NativeSession` | Our own | All systems of SolidVNC, also Windows 95 and DOS |

Our own client will replace FreeRDP. It does not have all of the functions
yet. Until then, use `ClientSession` where FreeRDP operates, and
`NativeSession` on the other systems. The two classes are a `Session` and use
the same `rdp::ClientOptions`.

## Functions

| Function | `NativeSession` | `ClientSession` |
| --- | --- | --- |
| Sign-in with NLA (NTLMv2) | Yes | Yes |
| Sign-in with TLS and without NLA | Yes | Yes |
| Sign-in with Kerberos | No | Only with the FreeRDP of the system |
| Screen with 8, 15, 16, 24 and 32 bits | Yes | 32 bits by default |
| Keyboard, mouse and mouse pointer | Yes | Yes |
| License from a server | Yes | Yes |
| Screen size that the server changes | Yes | Yes |
| Screen size that the client changes | xrdp, and not Windows | Yes |
| Clipboard, for text | Yes | Yes |
| Sound | Without compression | Yes |
| RemoteFX, NSCodec, ClearCodec and the graphics pipeline | No | Yes |
| Printers, local disks, gateway | No | No |

A server without the new encodings sends bitmaps. `NativeSession` tells the
server that it has only these. All versions of Windows send them, but they use
more data than the new encodings.

The client tells the server that it has no drawing commands and no compression
of the data stream. It refuses a server that uses them anyway.

Windows Server does not open the channel for the screen size to this client. The
probable cause is the graphics pipeline, which the client does not have. Thus the
size stays the same during a session with Windows.

## Use it

```cpp
rdp::ClientOptions options;
options.desktopSize = {1024, 768};
options.colorBits = 16;  // Less data, for a slow network or an old computer.
rdp::NativeSession session(TcpStream::connect({"example-pc", rdp::kDefaultPort}),
                           "example-pc", listener, options);
SessionResult result = session.run();
```

The sign-in has the same sequence as with the other protocols: `onSecurity()`,
`onIdentity()` and then `onCredentials()`. The user can type `DOMAIN\user` or
`user@domain` as the user name.

## The layers

The files are in `src/rdp/native`.

| File | Function | Specification |
| --- | --- | --- |
| `transport` | Selects the security method, starts TLS, and divides the data into packets | MS-RDPBCGR 1.3.1.1, X.224 |
| `credssp` | NLA. It proves the password, and then sends it. | MS-CSSP |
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

## Security

- **The client always uses TLS with a certificate.** It refuses a server that
  has only the old RDP encryption, for example Windows XP.
- With NLA, the server proves that it knows the password before the client
  sends it. This proof also contains the key of the certificate. An attacker
  between the two computers cannot make it.
- The user must confirm the certificate in `onIdentity()` before the client
  sends a password or its proof.
- MD4, MD5 and RC4 are weak. The protocol uses them only in the TLS connection,
  and it has no better method without Kerberos.
- Windows 7 and 8 do not have all of the new ciphers. The client permits the
  CBC ciphers of TLS 1.2 for them, as the last choice. Without an update,
  Windows 7 has only TLS 1.0. The client refuses it.
- `ClientOptions::minimumKeyBits` with the value 256 refuses all 128-bit
  ciphers.

A server can be hostile. `PduReader` examines each length, and an update that
is not correct stops the session. `ClientOptions::maxPixels` limits the
screen. The client ignores a clipboard text that is longer than
`ClientOptions::maxClipboard`. `fuzz_rdp` examines these rules.

## Licenses

A server that counts its clients sends a license. SolidVNC asks for a new one
at each connection, with the name in `ClientOptions::clientName`. Set this to
the name of the computer. Then a server finds the license that it gave before.
The client does not keep the license.
