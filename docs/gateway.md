# The gateway

Two computers behind routers must exchange a short text before they can make a
[direct connection](direct-connections.md). The gateway carries this
text. You host it on a computer that the two can reach.

This library has the sides of the client and of the server computer. The
gateway itself is a [different program](https://github.com/SolidVNC/gateway).
It is not related to the gateways of RDP and of Citrix.

## Use the library

The server computer uses `GatewayHost`:

1. Call `createGatewaySecret()` one time, and keep the result. It is a secret.
2. Make a `GatewayHost` with the settings and this secret. It connects to the
   gateway, and tells the permanent code of this computer.
3. Call `useOneTimeCode()` if a person must read a short code aloud.
4. Call `accept()` in a loop. Each result is the connection of a client.
5. Start the usual session in the connection, with TLS and the full sign-in.

The client uses `GatewayClient`. Call `connect()` with the code, and start the
usual session in the result.

`GatewayOptions::trust` examines the certificate of the gateway. Use
`KnownServers` for it, as for a VNC server. Do not wait for a person in
`trust`, because the gateway closes a connection that has no first message
after 10 seconds. If the gateway is new, give `false`, ask the person, and
connect again.

| Code | Form | Life |
| --- | --- | --- |
| Permanent | 16 letters and digits: `abcd-efgh-2345-67ab` | As long as the secret |
| One-time | 9 digits: `123-456-789` | One client, 15 minutes, or until the connection to the gateway ends |

If the connection to the gateway fails, `GatewayHost` tries again after 1
second. It doubles this time for each new failure, up to 60 seconds.
It makes up to 8 connections at the same time.

## Security

- The connection to the gateway uses TLS. The library does not send a code or a
  key before `trust` accepts the certificate.
- The gateway sees the offers, thus it knows the addresses of the two
  computers. It does not see the screen or a password of the server.
- An incorrect gateway can connect a client to a different computer. TLS in the
  direct connection finds this, if the client examines the identity of the
  server.
- A code is not a password. A person who knows a code can try to connect, and
  learns the addresses of the server computer. The server must always ask for
  the full sign-in.
- A person with the secret of a computer can take its permanent code.

## The messages

The computer opens a TCP connection to the gateway. The usual port is 5990.
TLS starts immediately. After that, each message is one line of ASCII text that
ends with the byte 10. One space is between two words. A line has up to 8192
bytes. The word `-` is an empty value.

"Base64" is base64url text without padding (RFC 4648).

### From a computer to the gateway

| Message | Meaning |
| --- | --- |
| `HELLO 1 KEY` | The first message. 1 is the version. KEY is the access key of the gateway in Base64, or `-`. |
| `WAIT SECRET` | Register this computer with its secret of 43 letters. |
| `CODE NEW` | Make a one-time code. It replaces the code before it. |
| `CODE -` | Remove the one-time code. |
| `CALL CODE OFFER` | Connect to the computer with this code. |
| `ANSWER NUMBER OFFER` | Accept the call with this number. |
| `REFUSE NUMBER` | Refuse the call with this number. |
| `PING` | A sign of life, each 60 seconds. |

### From the gateway to a computer

| Message | Meaning |
| --- | --- |
| `WELCOME` | The answer to `HELLO`. |
| `SERVERS SERVER...` | The STUN and TURN servers. This list replaces the list before it. |
| `WAITING CODE` | The answer to `WAIT`, with the permanent code. |
| `CODE CODE` | The new one-time code, or `-` if there is none now. |
| `CALL NUMBER KIND OFFER` | A client calls. KIND is `ONCE` for a one-time code, or `ALWAYS` for the permanent code. |
| `ANSWER OFFER` | The answer to `CALL`, from the other computer. |
| `PONG` | The answer to `PING`. |
| `ERROR CAUSE` | The request failed. The gateway then closes the connection. |

A server in `SERVERS` is one of these words. A computer ignores other words, so
that a new version can add more of them:

- `STUN,HOST,PORT`
- `TURN,HOST,PORT,USER,PASSWORD`, with the user and the password in Base64
- `TURNTCP,HOST,PORT,USER,PASSWORD`, to reach the server with TCP
- `TURNTLS,HOST,PORT,USER,PASSWORD`, to reach the server with TLS

The host `-` is the address of the gateway itself.

The causes of an error are:

| Cause | Meaning |
| --- | --- |
| `VERSION` | The gateway does not know this version. |
| `ACCESS` | The access key is not correct. |
| `UNKNOWN` | No computer waits with this code. |
| `REFUSED` | The other computer refused, or did not answer. |
| `BUSY` | There are too many connections or calls. |

### An example

A computer waits, and a client calls it. `<` is a message from the gateway.

```
Server computer                         Client
HELLO 1 -
< SERVERS STUN,-,5990
< WELCOME
WAIT 3q2-7w...
< WAITING abcdefgh234567ab
                                        HELLO 1 -
                                        < SERVERS STUN,-,5990
                                        < WELCOME
                                        CALL abcdefgh234567ab AWJ...
< CALL 1 ALWAYS AWJ...
ANSWER 1 AXk...
                                        < ANSWER AXk...
```

## Rules for the gateway

- Calculate the permanent code from the secret: SHA-256 of the text
  `SolidVNC gateway ` and the 43 letters of the secret. The code is the first
  80 bits of the result in Base32 (RFC 4648) with small letters. Thus the
  gateway needs no database. Do not write a secret in a log.
- Make the one-time codes with secure random numbers. Remove a code when a
  client uses it, before the server computer answers, and after 15 minutes.
  Then send `CODE -`.
- If a computer registers a secret that is already in use, close the older
  connection. The older one is often dead.
- Limit the calls of each address, and the incorrect codes most of all. There
  are only 1,000,000,000 one-time codes.
- Send `SERVERS` before `WELCOME`. Send it again before a `CALL` if the
  passwords of the TURN servers changed. coturn can use passwords with a time
  limit (`use-auth-secret`).
- Answer a call with `ERROR REFUSED` if the server computer does not answer in
  10 seconds.
- Close a connection that sends nothing for 150 seconds.
