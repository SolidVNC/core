# Direct connections through routers

`solidvnc::p2p` connects two SolidVNC computers that are behind routers. No
person must change a router, and Tailscale is not necessary. The library uses
UDP. It makes a `Stream`, thus a VNC session uses it in the same way as a TCP
connection.

## What is necessary

| Service | Function | Who supplies it |
| --- | --- | --- |
| [Gateway](gateway.md) | Carries one short text in each direction before the connection | A [SolidVNC program](https://github.com/SolidVNC/gateway) that you host |
| STUN server | Tells a computer its public address | You, or a public server |
| TURN server | Forwards the data when there is no direct path | You, for example with [coturn](https://github.com/coturn/coturn) |

The STUN server and the TURN server are optional. Without them, only
computers in one network can find each other. Most TURN servers are also STUN
servers.

## Use the library

`GatewayHost` and `GatewayClient` do all of these steps with the
[gateway](gateway.md), apart from the last one. Without them:

1. Make a `DirectConnection` on each computer. One has the role `Client`, and
   the other one has the role `Server`.
2. Call `offer()`. The result is a text with up to approximately 900 letters.
3. Send the text to the other computer through the gateway.
4. Call `connect()` with the text of the other computer.
5. Start TLS in the stream, and examine the identity of the server.

An offer contains the addresses of the computer and the secrets of the
connection. Use an encrypted connection to the gateway. Do not write
an offer in a log.

**The stream is not encrypted.** The secrets only keep strangers out. Always
use TLS, and do not accept a server with an unknown identity. Then the gateway
and the TURN server cannot read the screen.

`relayOnly` hides the addresses of this computer from the other one. All data
then goes through the TURN server.

## How it finds a path

1. Each side collects its local addresses, its public address from the STUN
   server, and an address on the TURN server. This needs 3 seconds or less.
2. Each side sends requests to all addresses of the other side. The first
   request opens the router of the sender for the answer. When a request
   arrives, the receiver sends its own request again immediately.
3. The client uses the first path that operates, and tells the server. The
   paths through a TURN server start 0.5 seconds later than the others.
4. The client continues to examine the other paths. It changes to a better one
   when it finds it. A local path is better than a public one, and a public
   path is better than the TURN server. At the same quality, IPv6 is better.
5. Each side examines the path again after 15 seconds. This keeps the routers
   open. If the path fails, all paths are examined again. The stream continues
   on the new path without a loss of data.

The connection fails after 40 seconds without a message of the other side.

The requests are STUN messages with the rules of ICE
([RFC 8445](https://www.rfc-editor.org/rfc/rfc8445)), but the library does not
have all functions of ICE. Only two SolidVNC computers can use it.

### Which routers permit a direct path

"Same port" is a router that uses one public port for all destinations. Most
home routers are of this kind. "New port" is a router that uses a different
public port for each destination. Mobile networks and companies often have
this kind.

| Client | Server | Path |
| --- | --- | --- |
| Same port | Same port | Direct |
| Same port | New port | TURN server, if the first router also examines the port of the sender |
| New port | New port | TURN server |
| Blocks UDP to unknown computers | All | TURN server |
| Blocks all UDP | All | TURN server, with TCP or TLS |

### Networks that block UDP

`TurnServer::transport` selects how the computer reaches a TURN server: with
UDP, TCP or TLS. Add the same server one time for each method. The library
uses UDP if it can, because TCP stops all data when one packet is lost.

The library does not examine the certificate of a TURN server. The password
protects the requests, and the data has its own encryption. TLS is only for
networks that permit no other data.

`TurnTunnel` carries the packets in the TCP connection. It keeps a maximum of
128 KB that it cannot send immediately, and drops more packets. Thus
`RateControl` sees the speed of the network, as with UDP.

## The packets

All numbers have the largest byte first. A packet has up to 1200 bytes. A
STUN message starts with a byte below 64, and a data packet starts with a byte
from 128 to 135.

| Size | Data packet |
| --- | --- |
| 1 byte | 128, plus 1 for data, 2 for the end of the stream, and 4 for an answer |
| 8 bytes | The secret of the receiver from its offer |
| 4 bytes | The number of the packet. Each packet has a new number, also if it repeats data. |
| If there is an answer | The answer |
| If there is data: 6 bytes | The position in the stream |
| The remaining bytes | The data |

| Size | Answer |
| --- | --- |
| 6 bytes | The end of the free space for the stream at this side |
| 2 bytes | The time between the last packet and this answer, in units of 16 microseconds |
| 1 byte | The number of ranges, up to 16 |
| 8 bytes for each range | The first number and the last number of received packets. The newest range is first. |

A packet is lost if the answers show three later packets, or if its answer is
9/8 of the usual time late. If a "lost" packet arrives later, the sender waits
for more packets before it makes this decision again. Without an answer, the
sender repeats the oldest data. It doubles the time before each new try.

An offer is Base64 text with the alphabet of RFC 4648, section 5:

| Size | Offer |
| --- | --- |
| 1 byte | The version, 1 |
| 8 bytes | The name for the STUN messages |
| 24 bytes | The password for the STUN messages |
| 8 bytes | The secret for the data packets |
| For each address: 1 byte | 1 for an address on a TURN server, 2 for a public address, 3 for a local address. Add 128 for IPv6. |
| 2 bytes | The port |
| 4 or 16 bytes | The address |

## The speed

`RateControl` selects how fast the library sends. It measures the speed and
the smallest delay of the network, and sends at this speed. Refer to
[Benchmarks](benchmarks.md#direct-connections) for the comparison with the
usual method of TCP.

If a different transfer fills the buffers of the router, `RateControl` uses
the method of TCP until the buffers are empty. Without this, the connection
would get almost nothing.

## The parts

| Class | Function |
| --- | --- |
| `Transport` | The stream, the answers and the lost packets |
| `CongestionControl` | The base class of the methods for the speed |
| `PathFinder` | The search for the best path |
| `Relay` | An address on a TURN server |
| `TurnTunnel` | A TCP connection or a TLS connection to a TURN server |
| `StunMessage` | Reads and writes the messages of STUN and TURN |
| `GatewayHost`, `GatewayClient` | The two sides at the gateway |
| `DirectConnection` | Joins the parts, and operates the sockets in a thread |

Only `DirectConnection` and the classes for the gateway have threads,
sockets and a clock. The tests use the
other classes in a simulated network, where one hour needs less than one
second.

We considered two libraries, but we did not test them. libjuice does STUN and
TURN, but it has no reliable stream. ngtcp2 supplies the stream, but it
needs a different encryption library than Mbed TLS.

## Examine a connection

`p2pprobe` connects two computers by hand. Start it on the two computers, and
copy the line of each one to the other one:

```sh
p2pprobe server -s stun.example.com -t user:password@turn.example.com
p2pprobe client -s stun.example.com -t user:password@turn.example.com
```

With a [gateway](gateway.md), only the client needs the line of the server:

```sh
p2pprobe server -g gateway.example.com
p2pprobe client -g gateway.example.com -c 123-456-789
```

The client shows the path, the time of the first answer and the speed.

## Limits

- A network that permits only the connections of a web proxy has no
  connection.
- If the TCP connection to a TURN server ends, the library does not make it
  again. It uses a different path if there is one.
- The library finds the address of the usual network connection and the
  addresses of the computer name. It does not ask the system for all of them.
- The sockets do not change after the start. If the computer goes to a
  different network, the connection continues only if the system keeps the
  sockets open.
- Another transfer with the method of TCP can get much more of the speed than
  this connection, if the router has a large buffer.
- Windows 95 to 2000 and DOS have no IPv6. DOS uses only one network.
