# Test SolidVNC core

## Unit tests

There is one test program for each library: `test_base`, `test_tls`,
`test_rfb`, `test_rdp`, `test_rdp_native`, `test_record`, `test_print`, `test_policy`,
`test_files`, `test_p2p` and `test_ica`.
Refer to [Build](building.md).

`tests/support` has a simple encoder for each encoding. The decoder tests
encode synthetic screens, decode them, and compare the pictures. The server
tests connect the server to our client in memory. `tests/support/file_link.h`
does the same for two sides that send files.

`tests/support/ica_server.h` makes the data of a Citrix server, with the
encryption, the compression and all of the older drawing commands.
`tests/support/color_script.h` makes the full-color commands and pictures.

`tests/support/rdp_server.h` makes the data of an RDP server, with each type of
compressed bitmap. `test_rdp` also compares our decoder with the decoder of
FreeRDP. `test_rdp_native` compares the sign-in with the values in the
specifications.

`tests/support/network_simulator.h` is a network that loses and delays packets.
`tests/support/router_simulator.h` has routers, a STUN server and a TURN server.
The tests of the [direct connections](direct-connections.md) use them, and
they do not wait for real time.
`tests/support/gateway.h` is a small gateway on this computer.

## Tests on DOS

`tests/dos/run.sh` runs the test programs in the emulator DOSBox-X, without a
window. The tests of `rfb` read the recordings from `DATA`. Refer to
[Build for DOS](building.md#build-for-dos).

```sh
sudo apt-get install dosbox-x
tests/dos/run.sh build-dos/tests/test_base.exe build-dos/tests/test_tls.exe build-dos/tests/test_files.exe
tests/dos/run.sh build-dos/tests/test_rdp_native.exe
DATA=tests/data tests/dos/run.sh build-dos/tests/test_rfb.exe
```

## Tests on the classic Mac OS

`tests/classic/run.py` runs the test programs in the simulators of clang-retro,
for the 68k and the PowerPC processors. The simulators supply a small part of
the system: memory, files, threads and the network. They are not a Mac, thus
also try a program on a Mac or in an emulator with the real system. Refer to
[Build for old Macs](building.md#build-for-old-macs).

```sh
pip install unicorn
tests/classic/run.py --data tests/data build-mac/tests/test_*.bin
tests/classic/run.py --filter '*TLS*' build-mac/tests/test_rfb.bin
```

There is no simulator for Mac OS X 10.4. CI only builds these programs.

## Tests with real servers

`tests/interop/run.sh` starts TigerVNC and x11vnc on your computer. It
compares the picture of the client with the picture of the X server, pixel
by pixel. On Ubuntu:

```sh
sudo apt-get install tigervnc-standalone-server tigervnc-tools x11vnc xvfb \
  xterm x11-xserver-utils hsetroot imagemagick openssl
tests/interop/run.sh build/tools/vncprobe
```

The script also makes a certificate, and examines the encrypted connections
of TigerVNC with TLS 1.3 and TLS 1.2.

`tests/interop/server.sh` examines the server side. It starts the viewer of
TigerVNC for each encoding and each sign-in method, and compares its window
with the picture of the server:

```sh
sudo apt-get install tigervnc-viewer
tests/interop/server.sh build/tools/vncdemo build/tools/vncprobe
```

With the second program, the script also examines [video](video.md). The
computer must then have H.264 functions, for example from the package
`gstreamer1.0-plugins-bad`.

`tests/interop/ica.py` examines `icaprobe` with a synthetic server. It needs
only Python. We examined the session with real servers (WinFrame 1.6, MetaFrame
XP and the Linux agent 2212) by hand, because CI cannot have them. Refer to [ICA](ica.md).

```sh
tests/interop/ica.py build/tools/icaprobe
```

`tests/interop/rdp.sh` examines the RDP client with the shadow server of
FreeRDP, also with each encoding that this server has in the graphics pipeline.
The pictures can have small differences, because the server uses
lossy encodings:

```sh
sudo apt-get install freerdp3-shadow-x11
tests/interop/rdp.sh build/tools/rdpprobe
tests/interop/rdp.sh build/tools/nativeprobe
SERVICE=TERMSRV tests/interop/kerberos.sh tests/interop/rdp-kerberos.sh build/tools/nativeprobe
```

`tests/interop/rdp-kerberos.sh` signs in to this server with a ticket of a real
Kerberos server. It needs the packages `krb5-kdc`, `krb5-admin-server` and
`krb5-user`.

`tests/rdp/test_graphics.cpp` decodes the same data with our own decoders and
with FreeRDP, and compares the pictures. The encoders for these tests are in
`tests/support`.

`tests/interop/xrdp.sh` examines it with xrdp: the sign-in, the keyboard, the
clipboard, a new screen size and the sound. **The script makes a user and removes it.**
Use it only on a computer for tests:

```sh
sudo apt-get install xrdp xclip
sudo systemctl stop xrdp xrdp-sesman
sudo tests/interop/xrdp.sh build/tools/rdpprobe
sudo tests/interop/xrdp.sh build/tools/nativeprobe native
```

`tests/interop/windows.ps1` examines our own RDP client with the RDP server of
Windows: the sign-in with NLA, the picture with 16, 24 and 32 bits, the
keyboard, the clipboard, a photo, the sound and a new screen size. **The script makes a
user, permits remote connections and changes the desktop.** Use it only on a
Windows Server computer for tests:

```powershell
tests/interop/windows.ps1 build/tools/Release/nativeprobe.exe
```

## vncprobe, rdpprobe and nativeprobe

`vncprobe` connects to a VNC server, waits until the picture is stable, and
stops. `rdpprobe` does the same for RDP with FreeRDP, and `nativeprobe` with
our own code. Start them without options to see
their options. Examples:

```sh
PROBE_PASSWORD=secret build/tools/vncprobe -o screen.ppm example-pc:1
PROBE_USER=sam PROBE_PASSWORD=secret build/tools/rdpprobe -o screen.ppm example-pc
```

**The programs accept all certificates.** Do not use them on a network that you
do not trust. The option `-b 256` refuses a server without 256-bit encryption.

## vncdemo

`vncdemo` is a server that shows a picture from a file. It writes the keys,
the mouse data and the clipboard text of the clients to its output. Start it
without options to see its options. Example:

```sh
VNC_USER=sam VNC_PASSWORD=secret build/tools/vncdemo -p 5901 picture.ppm
```

## Recordings

A recording has all of the bytes of one session. The tests play the
recordings in `tests/data` on each system. A version of SolidVNC in a
different language must give the same pictures and the same client data.

The file starts with the 8 bytes `SVNCREC1`. Blocks follow until the end of
the file:

| Bytes | Contents |
| --- | --- |
| 1 | `S` for server data, `C` for client data |
| 4 | The length, big-endian |
| Length | The data |

To make the recordings again, for example after a change to the sequence of
the encodings:

```sh
tests/interop/run.sh build/tools/vncprobe tests/data
```

**A recording contains the screen and the typed keys.** Do not record a
session with private data.

### Direct connections

`tests/interop/p2p.sh` makes five computers with the network namespaces of
Linux: a client, a server, their two routers, and the internet with the TURN
server coturn. It examines the path for each kind of router. It needs root,
but it does not change the network of the system.

```sh
sudo apt-get install coturn iproute2 iptables
sudo tests/interop/p2p.sh build/tools/p2pprobe
```

To test the [gateway](gateway.md) also, add the path of the program
`solidvnc-gateway` at the end. The CI of the gateway does this.

## Fuzz tests

`fuzz_session` sends random server data to the VNC client, and `fuzz_ica` does
the same for the Citrix client. `fuzz_rdp` does it for our own RDP client, and
for each part of its sign-in. `fuzz_server` sends random client data to the
VNC server, and `fuzz_peer` sends random messages to the
[channel](peer-channel.md) between two SolidVNC computers. `fuzz_sign_in` does
the same for their [sign-in](sign-in.md), and `fuzz_open_id` examines random ID
tokens and keys.
`fuzz_p2p` examines the packets and the offers of
[direct connections](direct-connections.md), and the messages of the
[gateway](gateway.md).
`fuzz_record` opens random session recordings, and `fuzz_print` opens random
print jobs. They need clang.

```sh
cmake -B build-fuzz -G Ninja -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_C_COMPILER=clang \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo -DSOLIDVNC_FUZZ=ON \
  -DSOLIDVNC_SANITIZE=address,undefined -DSOLIDVNC_TESTS=OFF
cmake --build build-fuzz
build-fuzz/fuzz/make_corpus corpus
cp fuzz/seeds/* corpus/fuzz_session
build-fuzz/fuzz/fuzz_session -max_total_time=60 corpus/fuzz_session
build-fuzz/fuzz/fuzz_server -max_total_time=60 corpus/fuzz_server
build-fuzz/fuzz/fuzz_peer -max_total_time=60 corpus/fuzz_peer
build-fuzz/fuzz/fuzz_sign_in -max_total_time=60 corpus/fuzz_sign_in
build-fuzz/fuzz/fuzz_open_id -max_total_time=60 corpus/fuzz_open_id
build-fuzz/fuzz/fuzz_ica -max_total_time=60 corpus/fuzz_ica
build-fuzz/fuzz/fuzz_rdp -max_total_time=60 corpus/fuzz_rdp
build-fuzz/fuzz/fuzz_record -max_total_time=60 corpus/fuzz_record
build-fuzz/fuzz/fuzz_print -max_total_time=60 corpus/fuzz_print
build-fuzz/fuzz/fuzz_p2p -max_total_time=60 corpus/fuzz_p2p
```

`fuzz/seeds` has the first part of three encrypted sessions with TigerVNC.
The keys are random, thus the fuzz tests examine only the TLS messages
before the encryption starts.

## CI

A pull request builds and tests only the libraries that changed, and the
libraries that use them:

| Change | Jobs |
| --- | --- |
| `rfb` or `video`, or their tests | Tests of `rfb`, `video`, `record`, `print` and `files` on Linux, TigerVNC and x11vnc, fuzz tests |
| `video`, or its tests | Also all systems, and the decoder of Android in an emulator |
| `rdp`, or its tests | Tests of the two RDP libraries on Linux, macOS, Windows and DOS, FreeRDP, xrdp and Windows Server, fuzz test |
| `ica`, or its tests | Tests of `ica` on Linux, fuzz test |
| `record`, or its tests | Tests of `record` on Linux, fuzz test |
| `policy`, or its tests | Tests of `policy` on Linux, macOS, Windows and DOS |
| `print`, or its tests | Tests of `print` on Linux, fuzz test |
| `sso`, or its tests | Tests of `sso` on Linux, with a real Kerberos server, fuzz test |
| `files`, or its tests | Tests of `files` on Linux |
| `tls`, or its tests | Tests of `tls`, `rfb` and `rdp` on all systems, the real servers, fuzz tests |
| `base`, or the build files | All tests on all systems |
| `third_party/freerdp` | The jobs for `rdp`, and FreeRDP for the Linux and macOS packages |
| Documentation | None |

A merge to `main` builds and tests everything. CI keeps the object files
and the downloads for the next run.
