#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
"""Test icaprobe with a synthetic server. This is not a test with a real Citrix server."""
import os
import socket
import subprocess
import sys
import tempfile
import threading

GREETING = b"\x7f\x7fICA\0"


def request(kind, length, **changes):
    """Make the request that the probe must send.

    kind: the request type. length: the packet length.
    changes: other bytes, as position and value (for example b28=1).
    """
    packet = bytearray(length)
    packet[:8] = bytes([length, 0, 1, kind, 0x02, 0xFD, 0xA8, 0xE3])
    for name, value in changes.items():
        packet[int(name[1:])] = value
    return bytes(packet)


def answer(names, last):
    """Make an answer packet. names: the names. last: 1 for the last packet."""
    body = b"".join(name + b"\0" for name in names)
    packet = bytearray(40) + body
    packet[:2] = len(packet).to_bytes(2, "little")
    packet[30] = last
    return bytes(packet)


def browser(sock, steps):
    """Answer the requests. sock: the socket. steps: pairs of request and answers."""
    for expected, answers in steps:
        data, peer = sock.recvfrom(2048)
        assert data == expected, f"wrong request: {data.hex()}"
        for item in answers:
            sock.sendto(item, peer)


def probe(*arguments):
    """Operate the probe and get its exit code and its lines. arguments: the command line."""
    result = subprocess.run([sys.argv[1], *arguments], capture_output=True, text=True, timeout=30)
    return result.returncode, result.stdout.splitlines()


def check_list(command, steps, expected):
    """Examine one list. command: the command. steps: see browser(). expected: the names."""
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
        sock.bind(("127.0.0.1", 0))
        sock.settimeout(20)
        thread = threading.Thread(target=browser, args=(sock, steps))
        thread.start()
        result = probe(command, f"127.0.0.1::{sock.getsockname()[1]}")
        thread.join()
    assert result == (0, expected), result


def serve(listener, data, received):
    """Send data to one client and keep its answer. listener: the socket. received: a list."""
    connection, _ = listener.accept()
    with connection:
        connection.sendall(data)
        try:
            received.append(connection.recv(100))
        except ConnectionResetError:
            pass  # The probe closes the connection before it reads all of the data.


def check_detect(data, code):
    """Examine the detection. data: the server data. code: the expected exit code."""
    with socket.create_server(("127.0.0.1", 0)) as listener:
        thread = threading.Thread(target=serve, args=(listener, data, []))
        thread.start()
        assert probe("detect", f"127.0.0.1::{listener.getsockname()[1]}")[0] == code
        thread.join()


def check_record():
    """Record one short session and examine the file."""
    received = []
    with socket.create_server(("127.0.0.1", 0)) as listener, tempfile.TemporaryDirectory() as folder:
        file = os.path.join(folder, "session.rec")
        thread = threading.Thread(target=serve, args=(listener, GREETING, received))
        thread.start()
        address = f"127.0.0.1::{listener.getsockname()[1]}"
        with subprocess.Popen([sys.argv[1], "record", file, address, "0"],
                              stdout=subprocess.PIPE, text=True) as process:
            port = int(process.stdout.readline().rstrip(".\n").split()[-1])
            with socket.create_connection(("127.0.0.1", port)) as client:
                assert client.recv(100) == GREETING
                client.sendall(b"hello")
                assert client.recv(100) == b""
            assert process.wait(20) == 0
        thread.join()
        assert received == [b"hello"]
        with open(file, "rb") as data:
            assert data.read() == (b"SVNCREC1S" + len(GREETING).to_bytes(4, "big") + GREETING
                                   + b"C\0\0\0\5hello")
        assert os.stat(file).st_mode & 0o077 == 0


def check_sign_in():
    """Replay a server that asks for the credentials and then ends the session."""
    def message(kind, *data):
        """Make a handshake message. kind: the type. data: the bytes."""
        return bytes([kind, len(data), 0, *data])

    commands = bytes([0x44, 0, 0, 0x05, 2, 1, 1])
    data = (GREETING + message(0, 7, 0, 0, 1, 4, 0, 4, 0, 1, 0)
            + message(2, 12, 0, 1, 4, 1, 4, 4, 0, 0, 8, 6, 0) + message(2, 8, 0, 0, 5, 1, 1, 1, 0)
            + len(commands).to_bytes(2, "little") + commands)
    with tempfile.TemporaryDirectory() as folder:
        file = os.path.join(folder, "session.rec")
        with open(file, "wb") as out:
            out.write(b"SVNCREC1S" + len(data).to_bytes(4, "big") + data)
        code, lines = probe("replay", file)
    assert code == 0 and "sign-in: user name and password" in lines, lines


# WinFrame 1.6 sends this short answer if it has no names.
HELLO = (request(0x30, 30), [bytes([36]) + bytes(29) + b"\1" + bytes(5)])
check_list("servers", [HELLO, (request(0x32, 42, b28=0x01, b30=0x02),
                               [answer([b"CITRIX1"], 0), answer([b"CITRIX\x1b2"], 1)])],
           ["CITRIX1", "CITRIX?2"])
check_list("apps", [HELLO, (request(0x36, 32), [answer([], 1)]),
                    (request(0x32, 42, b28=0x21, b30=0x02), [answer([b"Notepad"], 1)])],
           ["Notepad"])
check_detect(GREETING * 2, 0)
check_detect(b"RFB 003.008\n", 1)
check_record()
check_sign_in()
print("icaprobe: all checks passed")
