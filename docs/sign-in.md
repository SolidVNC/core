# The sign-in between two SolidVNC computers

The VNC standard has only a user name and a password. Two SolidVNC computers
can do more:

- **Single sign-on.** The client sends a token of Kerberos or OpenID Connect,
  and the server gets no password.
- **Questions.** The server asks for more data after the password or the
  token, for example for a code from a telephone.

`solidvnc::rfb` sends the tokens and the questions. `solidvnc::sso` makes and
examines the tokens of Kerberos. The program does this for OpenID Connect.

## Rules

- **The sign-in needs encryption and a certificate.** Without them, the two
  sides do not offer it.
- **The user examines the server first.** The client sends no user name,
  password or token before `onIdentity()` accepts the certificate.
- **A token is for one connection with one server.** Refer to
  [The binding](#the-binding).
- **Other VNC programs see no difference.** They use the user name and the
  password. They cannot answer questions, and `SignInAttempt::ask()` tells this
  to the server.

## The server

`ServerOptions::tokens` has the single sign-on methods. Set `acceptUserName` to
false if a password is not permitted. Other VNC programs then cannot connect.

`ServerListener::onSignIn()` gets all types of sign-in. `SignInAttempt::method()`
tells which one the client selected:

| Method | Examine |
| --- | --- |
| `UserName` | `userName()` and `password()` |
| `Kerberos` | `token()` with `sso::checkKerberos()`. Then examine if this user can connect. |
| `OpenIdConnect` | `token()`, which is the ID token |

`ask()` sends questions and waits for the answers. The server can call it more
than one time, for example after an incorrect code. With no questions, the
client shows only the text, and the user continues when the text is done, for
example "Approve the sign-in on your telephone".

**Limit the number of attempts** for each user and for each address. The core
does not count them.

## The client

`SessionListener::onCredentials()` gets the methods in `CredentialRequest::tokens`.
To use one, return an object with the class `TokenExchange` in
`Credentials::token`. `SingleToken` is sufficient for OpenID Connect. For a
password, `token` stays empty.

`onQuestions()` shows the questions. Tell the user that the text comes from the
server, because a hostile server can ask for data that it must not have. If
the viewer does not have this function, the session stops at the first question.

### Kerberos in the viewer

Call `sso::makeKerberosTokens()` with the address that the user typed, and never
with a name from the server. The result is null if there is no ticket. The
viewer then asks for a password. The user must sign in to the computer with an
account of the domain, or get a ticket with `kinit`.

### OpenID Connect in the viewer

- Open the address of `TokenMethod::issuer` in the web browser of the user, and
  never in a window of the viewer. Show its computer name before that, because
  the server selects it. The core accepts only `https://` addresses.
- Use the authorization code flow with PKCE
  ([RFC 7636](https://www.rfc-editor.org/rfc/rfc7636)) and an address of the
  local computer for the answer
  ([RFC 8252](https://www.rfc-editor.org/rfc/rfc8252)).
- Put the text of `nonceText(binding)` in the `nonce` value.

## Set up Kerberos for a server

The name of the service is `vnc/` and the full name of the server computer.

| System | Steps |
| --- | --- |
| Windows, as a service of the system | In the domain, run `setspn -S vnc/server.example.com SERVER` one time. |
| Other systems | Make the principal `vnc/server.example.com`, and put its key in the keytab of the system. The server needs MIT Kerberos 1.19 or later. |

`checkKerberos()` proves only the name of the user. All users of the domain can
have a ticket. Thus the server must have a list of permitted users or groups.
On Windows, `KerberosUser::accessToken` is for `CheckTokenMembership()`.

| Library | Client | Server |
| --- | --- | --- |
| Windows (SSPI) | Windows 2000 and later | Windows 7 and later, because older versions do not always examine the binding |
| MIT Kerberos (Linux and others) | Yes | Version 1.19 and later |
| macOS (GSS) | Yes | No, because it does not tell if the client used the binding |
| DOS, Windows 95 and NT 4.0 | No | No |

The program loads the library when it starts to use it. Thus a computer
without Kerberos can also operate the program.

## The binding

A hostile server could send the token of its client to a different server, and
sign in there as that user. The binding prevents this. It is the SHA-256 value
of these bytes, one after the other:

1. The 18 ASCII characters `SolidVNC sign-in 1`
2. The fingerprint of the certificate as 95 ASCII characters, `AB:CD:...`
3. The 32 random bytes that the server sent for this connection

Each side calculates the value from the certificate that it knows. A hostile
server has a different certificate, thus the value is different there.

| Method | Position in the token | The server must refuse |
| --- | --- | --- |
| Kerberos | The application data of the channel bindings | Different bindings, and a token without bindings |
| OpenID Connect | The `nonce` value, as base64url text without padding | A different `nonce`, and a token without it |

For OpenID Connect, the server must also examine the signature, the issuer, the
audience (`aud`, which is the client ID) and the end time.

## Messages

The sign-in is a VeNCrypt subtype with the number `0x535A0003`. The server
offers it before the other subtypes. This number is not in the public list.
The messages start when the encryption is ready. All numbers are big-endian,
and a text is its length (2 bytes) and UTF-8 data.

The server sends its methods:

| Size | Value |
| --- | --- |
| 32 bytes | Random data |
| 1 byte | The number of methods, with the best one first |
| For each method: 1 byte | 1 password, 2 Kerberos, 3 OpenID Connect |
| 2 bytes | The length of the values |
| The length | For OpenID Connect, three texts: the issuer, the client ID and the scope. For others, none. |

The client ignores methods and values that it does not know. It answers with the
number of the method (1 byte) and the data:

| Method | Data |
| --- | --- |
| Password | Two texts: the user name and the password, up to 1024 bytes each |
| Kerberos, OpenID Connect | The length of the token (2 bytes), and the token |

Then the server sends steps, until the step "end":

| Step (1 byte) | Data | Answer of the client |
| --- | --- | --- |
| 0, end | None. The usual SecurityResult message follows. | None |
| 1, questions | A text, the number of questions (1 byte, up to 8), and for each question: 1 if the answer is secret (1 byte), and the text | For each question, a text with up to 1024 bytes |
| 2, token | The length of the answer (2 bytes), and the answer | The length of the next token (2 bytes), and the token. The length is 0 if there is none. |

## Limits of this version

- We tested Kerberos with MIT Kerberos on Linux, and the Windows code only in
  Wine, which does not use the binding. There is no test with a Windows domain.
- Single sign-on is for VNC connections. RDP and Citrix connections use a
  password.
