# The structure of SolidVNC core

## Libraries

| Library | Directory | Function |
| --- | --- | --- |
| `solidvnc::base` | `src/base` | The session classes, the picture, the network, the files and the recordings of the tests |
| `solidvnc::tls` | `src/tls` | The encrypted connections and the identity of a server |
| `solidvnc::p2p` | `src/p2p` | The [direct connections](direct-connections.md) between two computers that are behind routers |
| `solidvnc::rfb` | `src/rfb` | The client side and the server side of VNC. RFB is the name of its protocol. |
| `solidvnc::video` | `src/video` | The H.264 functions of the system. Refer to [Video](video.md). |
| `solidvnc::rdp` | `src/rdp` | The client side of RDP. It is optional and uses FreeRDP. |
| `solidvnc::rdp_native` | `src/rdp/native` | The client side of RDP with [our own code](rdp.md). It will replace `solidvnc::rdp`. |
| `solidvnc::sso` | `src/sso` | The tokens of [single sign-on](sign-in.md): it makes them for the client and examines them for the server |
| `solidvnc::record` | `src/record` | The [session recordings](session-recordings.md): a recorder and a player |
| `solidvnc::files` | `src/files` | The [files of a transfer](peer-channel.md#files-on-the-disk): the list of the transfers, and the disk |
| `solidvnc::print` | `src/print` | The pages of a [print job](printing.md) as pictures |
| `solidvnc::policy` | `src/policy` | The [policies](policy.md) that an administrator makes for many computers |
| `solidvnc::ica` | `src/ica` | The client side of Citrix ICA, for WinFrame and all later servers. Refer to [ICA](ica.md). |

`rfb`, `rdp`, `rdp_native` and `p2p` use `tls`, and all of them use `base`. `record` uses `rfb` for
its pictures, but it records all types of sessions. `print` uses the zstd
functions of `rfb`. A new protocol gets its own
library, which also uses `base`. No library uses MFC or a different interface
toolkit.

## Sessions

`SessionBase` is the base class of all connections, on the two sides.
`SessionBase::run()` has the steps that all protocols share: it changes the
state, operates the connection, and changes an exception to an end reason.
The derived class supplies `open()`, `step()` and `interrupt()`.

`Session` is the base class of the client side. A viewer uses only this
class and `SessionListener`, thus it does not know the protocol. The public
send functions examine the state and the view-only mode. Then they call the
`doSend...()` functions of the derived class.

`Feature` tells which optional functions a connection has.

### Threads

- Call `run()` in its own thread. It returns when the session ends.
- All `SessionListener` calls come from that thread.
- All threads can call `stop()`, the send functions and `setViewOnly()`.
- `onUpdate()` gives a reference to the picture. Copy the damaged areas if
  a different thread draws them.
- A send function waits when the network cannot accept more data. Do not
  call it from an interface thread that must always answer.

## The VNC client

`rfb::ClientSession` supports versions 3.3, 3.7 and 3.8 of the protocol
([RFC 6143](https://www.rfc-editor.org/rfc/rfc6143)). It has two types of
parts that you can add to:

- `SecurityMethod` signs in to the server. To add a method, derive a class
  and put it in `makeSecurityMethods()`.
- `Decoder` reads the pixels of one encoding. To add an encoding, derive a
  class and put it in `makeDecoders()`. `ExpandingReader`
  supplies a compressed stream, and an `Expander` is its method: zlib or zstd.

| Part | Supported now |
| --- | --- |
| Security | [VeNCrypt with TLS](encryption.md), [single sign-on](sign-in.md), none, VNC password |
| Encodings | Raw, CopyRect, RRE, Hextile, Zlib, Tight, TRLE, ZRLE, [zstd](zstd-encoding.md) |
| Other functions | Mouse pointer shape, desktop size, screens, desktop name, LastRect |

`Connection` has the network stream, the reader and the lock for the send
functions. When the encryption starts, `Connection::protect()` puts the
encrypted stream between them. The other classes do not change.

The client always asks for 32-bit color. The server changes its pixels to
this format, thus each decoder has only one pixel format.

### Safety

A server can be hostile. These rules apply to all data from the network:

- The client examines each rectangle before a decoder draws it.
- A decoder examines each position in its rectangle.
- `ExpandingReader` decompresses only the data that the decoder reads. Thus a
  small message cannot fill the memory.
- `ClientOptions` has limits for the picture and for the clipboard text.

## The RDP client

`rdp::ClientSession` is also a `Session`, thus a viewer uses it as a VNC
session. FreeRDP does the protocol and opens the network connection.
[Our own RDP client](rdp.md) will replace it.

| Class | Function |
| --- | --- |
| `Engine` | Operates FreeRDP and gives its events to the listener |
| `KeyTranslator` | Changes key symbols to RDP keys |
| `MouseTranslator` | Changes button states to RDP mouse events |
| `Clipboard` | Exchanges text with the clipboard of the server |
| `Sound` | Gives the sound of the server to the listener |

| Part | Supported now |
| --- | --- |
| Security | Network Level Authentication (NLA), and TLS without NLA |
| Encodings | Those of FreeRDP without H.264: RemoteFX, NSCodec, ClearCodec, planar and others |
| Other functions | Mouse pointer shape, desktop size, clipboard text with all Unicode characters, sound |

The sign-in has the same sequence as in VNC: `onSecurity()`, `onIdentity()`
and then `onCredentials()`. The user can type `DOMAIN\user` as the user name.

### Threads of the RDP client

Most functions of FreeRDP are safe only in one thread. Thus `Engine` starts
no threads in FreeRDP. The send functions put their work in a list, and the
thread of `run()` does it. They do not wait for the network.

FreeRDP is C code, and an exception must not go through it. `Engine::guard()`
keeps the exception, and the thread throws it when FreeRDP returned.

### Sound

Set `ClientOptions::sound` to get the sound of the server. The listener gets
samples with `SessionListener::onSound()`. They are signed 16-bit values with
one or two channels. The viewer plays them with the functions of its system.

`Sound` is a sound device for FreeRDP. FreeRDP decompresses the sound, and
`Sound` applies the volume of the server. The thread of `run()` also draws the
picture, thus `onSound()` must not wait. Keep the samples in a buffer.

### Keys

A viewer knows the character, but Windows wants the position of a key.

- Text goes as characters. The keyboard layout of the server is not
  important.
- A key together with Ctrl, Alt or the Windows key goes as a position on a US
  keyboard. The space bar and the keys without a character do the same.
- A server that does not accept characters gets only positions. Then the
  user can type only the characters of a US keyboard.

## The VNC server

The core has the protocol of the server. The program that uses it captures
the screen, does the input, and decides who can connect.

| Class | Function |
| --- | --- |
| `TcpListener` | Accepts connections on IPv4 and IPv6 |
| `rfb::ServerScreen` | Keeps one picture for all of the clients |
| `rfb::ServerSession` | Operates the connection to one client |
| `rfb::ServerListener` | Gives the events of a session to the program |

`tools/vncdemo.cpp` is a small example.

| Part | Supported now |
| --- | --- |
| Security | [VeNCrypt with TLS](encryption.md), [single sign-on](sign-in.md), none, VNC password |
| Encodings | Raw, Hextile, ZRLE, Tight, [zstd](zstd-encoding.md), [H.264](video.md) for video |
| Pixel formats | 8, 16 and 32 bits, and 8 bits with a color map |
| Other functions | Mouse pointer shape, desktop size, screens, desktop name, compression level |

To add an encoding, derive a class from `Encoder` and put it in
`makeEncoder()`.

Two SolidVNC computers can also chat, send files and play the sound of the
server. `ClientOptions::features`, `ServerOptions::features` and
`ServerSession::permit()` select these functions, and the two sides must permit
them. `PeerChannel` has the messages for the two sides, `FileTable` has the
file transfers, and `SoundSender` and `SoundReader` have the sound. Refer to
[the channel between two SolidVNC computers](peer-channel.md).

### The path of a picture

1. The capture thread calls `ServerScreen::update()` with the areas that
   possibly changed. The function compares the pixels and copies the
   different ones.
2. Each session adds the changed areas to its `DamageMap`. The map divides
   the screen into cells of 64 x 64 pixels.
3. When the client asks for an update, the send thread of the session takes
   the damage, copies the pixels, and encodes them.

A slow client asks for fewer updates. The changes collect in its map, thus
the client gets the newest picture and no old ones. A slow client does not
stop the capture or the other clients.

### Threads of the server

- Call `ServerSession::run()` in its own thread. All `ServerListener` calls
  come from that thread.
- Each session starts one more thread, which sends the picture. It is the
  only thread that sends after the sign-in.
- All threads can call `stop()`, `sendClipboard()`, `sendBell()`,
  `sendChat()`, `permit()` and the functions of `ServerScreen`. These functions
  do not wait for a client.
- The calls of `update()` and `resize()` must come one after the other.
- `onSignIn()` and `onApprove()` can use much time, for example to ask a
  person. They can also call `setScreen()`, if each user has a desktop.

### Safety of the server

- A client that does not complete the sign-in in 30 seconds is
  disconnected. `ServerOptions::handshakeTimeout` changes this limit. The
  person at the client has 3 minutes for each step, for example to compare the
  catchphrase and to type the password. `ServerOptions::answerTimeout` changes
  this.
- `ServerOptions` has a limit for the clipboard text.
- A listener without `onSignIn()` refuses all clients.
- `onPointer()` always gives a position in the picture.

## Limits of this version

- **An old VNC server has no encryption.** The VNC password method is weak:
  it uses only 8 characters and DES. `SessionListener::onSecurity()` tells
  the viewer before the sign-in, so that it can warn the user.
- The server does not send CopyRect, thus a window that moves uses more data.
- A client that cannot draw the mouse pointer does not see it.
- The server cannot tell that a client disconnected while `onApprove()` waits.
- The client does not offer JPEG in the Tight encoding.
- Clipboard text has only the Latin-1 characters. Other characters become
  question marks.
- `requestDesktopSize()` asks for one screen.
- The RDP client has no microphone, printers, local disks or gateway.
- An RDP server without TLS, for example Windows XP, does not operate with the
  RDP client. The old RDP encryption is not safe.
- xrdp 0.9 sometimes stops the connection while the screen size changes. The
  client then connects again without a question.
- xrdp 0.9 ignores typed characters that are not on a US keyboard.
- A game that reads the positions of the keys does not see typed letters in an
  RDP session.
- `stop()` cannot end `TcpStream::connect()`, because the session starts
  after it. Give a stop value to `connect()` instead. The search for the name
  of the computer cannot stop.
