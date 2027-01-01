# Encryption

`solidvnc::tls` makes encrypted connections with
[Mbed TLS](https://github.com/Mbed-TLS/mbedtls). A `tls::TlsStream` is a
`Stream` that sends its data through a different `Stream`. Thus each
protocol can use it. The library has the client side and the server side.

## The methods

The VNC client uses the best method that the server offers:

| Sequence | Method | Encryption | Shows the server |
| --- | --- | --- | --- |
| 1 | VeNCrypt with a certificate | TLS 1.3 or TLS 1.2 | Yes |
| 2 | VeNCrypt without a certificate | TLS 1.2, AES-256 in CBC mode | No |
| 3 | No security, or the VNC password | None | No |

VeNCrypt is security type 19. The client supports its subtypes for no
password, for a VNC password, and for a user name with a password.

Two SolidVNC computers use TLS 1.3 with a 256-bit key.

### The methods of the server

`ServerOptions` selects the methods that the VNC server offers:

| Setting | Default | Function |
| --- | --- | --- |
| `minimumKeyBits` | 128 | 256 refuses 128-bit encryption. 0 also permits clients without encryption. |
| `acceptUserName` | On | A user name with a password. It always uses encryption. |
| `tokens` | Empty | The [single sign-on](sign-in.md) methods. They always use encryption. |
| `acceptVncPassword` | Off | The VNC password, which uses only 8 characters |
| `acceptNoPassword` | Off | No password |

The server always shows its certificate. `ServerListener::onSignIn()` gets the
data of the client and makes the decision. Use `SignInAttempt::matches()` to
compare a password. Its time does not depend on the number of correct
characters.

### The ciphers

| Processor | First | Second | Last |
| --- | --- | --- | --- |
| 64-bit, or 32-bit code with SSE2 | AES-256-GCM | ChaCha20-Poly1305 | AES-128-GCM |
| Other | ChaCha20-Poly1305 | AES-256-GCM | AES-128-GCM |

ChaCha20 also has a 256-bit key. It is quicker on a processor without AES
instructions. Refer to [Benchmarks](benchmarks.md#encryption).

With TLS 1.3, the server uses the sequence of the client. With TLS 1.2, the
server uses its own sequence.

### Require 256-bit encryption

`ClientOptions::minimumKeyBits` is the smallest key that the client accepts.
Set it to 256 for the setting "Require 256-bit encryption". Then the client
refuses these servers before it sends a password:

- A server without encryption
- A server that has only 128-bit encryption
- A server without a certificate

The last rule is important. Without a certificate, an attacker between the
two computers can decrypt all of the data. The size of the key does not
change this. TigerVNC servers have no certificate in their default settings.

### Encryption of RDP

[Our own RDP client](rdp.md#security) uses `solidvnc::tls`. It follows all of
the rules above. It also permits the CBC ciphers of TLS 1.2 as the last
choice, because Windows 7 and 8 need them (`ClientSettings::oldCiphers`).

The other RDP client uses FreeRDP. FreeRDP encrypts RDP connections with OpenSSL, and not with `solidvnc::tls`.
The identity and the catchphrase of the server are the same as with VNC,
because `tls::identityFromPem()` makes them from the certificate.

- The client refuses the old RDP encryption, which has no certificate.
- FreeRDP does not tell which cipher it uses. `SecurityInfo` thus gives 128
  bits, which is the minimum.
- `rdp::ClientOptions::minimumKeyBits` with the value 256 permits only TLS 1.2
  with AES-256 or ChaCha20. The client cannot limit the ciphers of TLS 1.3.

## The identity of a server

The client calls `SessionListener::onSecurity()` and then
`SessionListener::onIdentity()`. The two calls come before it sends a
password. A viewer without `onIdentity()` cannot connect to a server that has
a certificate.

The client does not examine who signed the certificate or its dates, because
most VNC servers sign their own certificate. The user examines the identity.

A viewer must do these steps:

1. Compare the identity with the list in `KnownServers`.
2. If the result is `Same`, continue.
3. If the result is `New`, show the fingerprint and the catchphrase, and ask
   the user.
4. If the result is `Changed`, show a warning. This can be an attack.
5. If `KnownServers::knows()` is true, but `SecurityInfo::identified` is
   false, show the same warning.

### The fingerprint and the catchphrase

The fingerprint is the SHA-256 value of the certificate in DER format. It is
the same value that `openssl x509 -fingerprint -sha256` shows.

The catchphrase is 5 words that are made from the fingerprint. One person
reads the words by telephone, and the other person compares them. All
versions of SolidVNC must use this method:

1. Put the 22 ASCII characters `SolidVNC catchphrase 1` before the 32 bytes
   of the fingerprint.
2. Calculate the SHA-256 value of these 54 bytes.
3. Calculate the SHA-256 value of the result. Do this 4095 times.
4. Divide the first 20 bytes of the result into 5 big-endian numbers of 4
   bytes.
5. For each number, calculate the remainder after a division by 7776. This is
   the position of the word in the list, and the first position is 0.

The list is `src/tls/words.inc`, the large list of the EFF.
`tests/tls/catchphrase.py` is a second version of the method, for a check.

To find a certificate with the same 5 words, an attacker must calculate
approximately 2^76 SHA-256 values. All 5 words must be correct.

## Random numbers

The keys need random numbers from the operating system:

| System | Source |
| --- | --- |
| Windows XP and later | `RtlGenRandom` |
| Windows 95 OSR2, NT 4.0, 98, ME, 2000 | CryptoAPI |
| DOS, Mac OS 9 and earlier | The user. Refer to [Random numbers from the user](#random-numbers-from-the-user). |
| Other systems | `/dev/urandom` |

The first version of Windows 95 has no CryptoAPI. Internet Explorer 3.02 or
later installs it. Without a source, the connection stops with an error.
SolidVNC never uses the clock or a different weak source as the only source.

### Random numbers from the user

DOS and the classic Mac OS have no random numbers. The user makes them one
time:

1. Before the first encrypted connection, the program asks the user to move
   the mouse or to push keys. It uses the time and the value of each event.
2. The program counts 2 bits for each event, and needs 256 bits. It does not
   count events that come at a constant rate, for example from a key that
   stays down.
3. The program then writes the file `random.dat` to the directory of the
   settings. From then on, it uses this file and does not ask again.

Each start reads `random.dat` and replaces it immediately with a new value.
If the program cannot write the file, it does not accept the old value. The
program adds the time to the value, but counts no bits for it. If the
processor has the `RDRAND` instruction, the program uses it and asks the user
nothing.

- **Keep `random.dat` secret, and do not copy it to a second computer.** A
  person who has the file before a start can possibly calculate the keys.
  These systems do not protect files.
- For automatic tests, put 32 random bytes from a different computer in
  `random.dat`.

A program that uses the core asks `randomReady()` before a connection, and
calls `addRandomEvent()` for each event. Refer to
`include/solidvnc/tls/random.h`.

The noise of the clocks is not sufficient. The timer and the processor can
make a regular pattern that looks random, for example in an emulator.

## The changes to Mbed TLS

`cmake/mbedtls.cmake` gets the release and compiles only the necessary files.
The configuration is in `src/tls/mbedtls`.

`cmake/mbedtls-changes.cmake` adds the cipher suite
`TLS_ECDH_anon_WITH_AES_256_CBC_SHA` for the client. Mbed TLS has no suite
without a certificate, and TigerVNC servers use one as their default. The
client offers this suite only for method 2, and never with a certificate
suite. The server side never accepts it.

The configuration permits the PSK mode of TLS 1.3, and SolidVNC does not use it.
Without this mode, a Windows server stops the connection, because it cannot
send a session ticket.

The script also lets Mbed TLS read a certificate with an empty name for the
issuer. The RDP servers of FreeRDP make such a certificate.

When you install a new version of Mbed TLS, do these steps:

1. Change the version and the hash in `cmake/mbedtls.cmake`.
2. If CMake stops in `mbedtls-changes.cmake`, compare the text in the
   script with the new source.
3. Do the tests with [real servers](testing.md#tests-with-real-servers).

## Limits of this version

- There is no support for the RSA-AES security types of RealVNC.
- We did not measure the encryption on a real old computer.
