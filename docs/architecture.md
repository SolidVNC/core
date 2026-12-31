# The structure of SolidVNC core

## Libraries

| Library | Directory | Function |
| --- | --- | --- |
| `solidvnc::base` | `src/base` | The session class, the picture, the network and the recordings |
| `solidvnc::tls` | `src/tls` | The encrypted connections and the identity of a server |
| `solidvnc::rfb` | `src/rfb` | The client side of VNC. RFB is the name of its protocol. |

`rfb` uses `tls`, and the two use `base`. A new protocol gets its own library, which also uses
`base`. No library uses MFC or a different interface toolkit.

## Sessions

`Session` is the base class of all connections. A viewer uses only this
class and `SessionListener`, thus it does not know the protocol.

`Session::run()` has the steps that all protocols share: it changes the
state, operates the connection, and changes an exception to an end reason.
The derived class supplies `open()`, `step()` and `interrupt()`. The public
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
  class and put it in `makeDecoders()`. The mixin `WithInflate` supplies a
  zlib stream.

| Part | Supported now |
| --- | --- |
| Security | [VeNCrypt with TLS](encryption.md), none, VNC password |
| Encodings | Raw, CopyRect, RRE, Hextile, Zlib, Tight, TRLE, ZRLE |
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
- `InflateReader` decompresses only the data that the decoder reads. Thus a
  small message cannot fill the memory.
- `ClientOptions` has limits for the picture and for the clipboard text.

## Limits of this version

- **An old VNC server has no encryption.** The VNC password method is weak:
  it uses only 8 characters and DES. `SessionListener::onSecurity()` tells
  the viewer before the sign-in, so that it can warn the user.
- The client does not offer JPEG in the Tight encoding.
- Clipboard text has only the Latin-1 characters. Other characters become
  question marks.
- `requestDesktopSize()` asks for one screen.
- `stop()` cannot end `TcpStream::connect()`, because the session starts
  after it. Give a stop value to `connect()` instead. The search for the name
  of the computer cannot stop.
