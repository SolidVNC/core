# SolidVNC core

SolidVNC core is the shared engine of [SolidVNC](https://solidvnc.github.io).
The desktop programs and the mobile app use it to show and control a
different computer. The server uses it to share a screen.

**It works with the VNC programs that people have.** We test each change
against TigerVNC and x11vnc.

**It is one engine for all systems.** The same code is for DOS, Windows
95 to Windows 11, Macs from System 7 to macOS, Linux, iPhone and Android.

**It protects your connection.** SolidVNC encrypts the connection when the
server can do it. It also shows a short phrase, so that two people can
confirm by telephone that they have the correct computer.

**It is ready for more than VNC.** It can also connect to a computer that uses
RDP, for example a Windows computer, and to Citrix servers, from WinFrame to
Citrix Virtual Apps and Desktops. X11 connections will use the same base.

## Status

This is early work, and there is no release. The library can connect to a
VNC server, show the screen, and send the keyboard, the mouse and text. It
can also be the server for VNC viewers. The RDP client is new. We did not
test it with a real Windows computer yet.
Some VNC servers have no encryption. Use them only on a network that you
trust.

## More information

- [How to build it](docs/building.md)
- [How it works](docs/architecture.md)
- [How it protects a connection](docs/encryption.md)
- [How we test it](docs/testing.md)
- [How fast it is](docs/benchmarks.md)
- [How to contribute](CONTRIBUTING.md)

## License

SolidVNC core is free software under the [AGPL, version 3](LICENSE). A
[commercial license](COMMERCIAL.md) is planned for companies that cannot
use the AGPL. Refer to [COPYRIGHT.md](COPYRIGHT.md).
