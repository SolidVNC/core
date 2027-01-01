# The sign-in between two SolidVNC computers

The VNC standard has only a user name and a password. Two SolidVNC computers
can do more:

- **Single sign-on.** The client sends a token of Kerberos or OpenID Connect,
  and the server gets no password.
- **Questions.** The server asks for more data after the password or the
  token, for example for a code from a telephone.

`solidvnc::rfb` sends the tokens and the questions. `solidvnc::sso` makes and
examines the tokens.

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
| `OpenIdConnect` | `token()` with `sso::OpenIdVerifier`. Then examine if this user can connect. Keep one verifier for all connections, because it keeps the keys of the service. |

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

1. Make a `sso::OpenIdSignIn` in the thread of the session. It gets the
   addresses of the account service.
2. Open `address()` in the web browser of the user, and never in a window of the
   viewer. Show the computer name of `TokenMethod::issuer` before that, because
   the server selects it. The core accepts only `https://` addresses.
3. Call `wait()`, and show a button that calls `cancel()`.
4. Return the result in `Credentials::token`.

`makeHttpClient()` gives a client for the web requests: WinHTTP on Windows, and
the libcurl of the system on other systems. They use the proxy and the
certificates of the system. If the result is null, or on a phone, the program
must supply its own `HttpClient`.

The sign-in uses the authorization code flow with PKCE
([RFC 7636](https://www.rfc-editor.org/rfc/rfc7636)). The browser sends the
answer to a port of the local computer
([RFC 8252](https://www.rfc-editor.org/rfc/rfc8252)).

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

## Set up OpenID Connect for a server

1. At the account service, add an application for a computer ("desktop" or
   "native", and not "web"). Set its redirect address to `http://localhost/`.
   The service must accept all ports for it.
2. Put the client ID in `TokenMethod::clientId`. Some services, for example
   Google, also give a client secret. Put it in `clientSecret`.
3. Put the address of the service in `issuer`. It must be the same text as the
   `issuer` value in `/.well-known/openid-configuration`.

| Service | Issuer |
| --- | --- |
| Google | `https://accounts.google.com` |
| Microsoft Entra | `https://login.microsoftonline.com/TENANT-ID/v2.0`. The addresses with `common` do not operate, because they are for all organizations. |
| GitLab | `https://gitlab.com`, or the address of your server |

`OpenIdVerifier` accepts tokens with the signature methods RS256, PS256 and
ES256. It proves only who the user is, and with Google this can be any person.
Thus the server must have a list of permitted users.

- Put `OpenIdUser::subject` in the list. It never changes.
- Use `email` only if `emailVerified` is true.
- Some services let the user change `name`. Do not use it for a decision.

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

`solidvnc::sso` does these checks. For OpenID Connect, it also examines the
signature, the issuer, the client ID (`aud` and `azp`) and the times.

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
| The length | For OpenID Connect, four texts: the issuer, the client ID, the scope and the client secret. For others, none. |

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
- We tested the web requests with Google, Microsoft and GitLab, but there is no
  test of a full sign-in with a real account.
- Single sign-on is for VNC connections. RDP and Citrix connections use a
  password.
