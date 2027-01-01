import socket, ssl, time
for groups, tickets in ((None, True), ("prime256v1", True), ("secp384r1", True), ("x25519", True), (None, False)):
    c = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT); c.check_hostname = False; c.verify_mode = ssl.CERT_NONE
    c.minimum_version = ssl.TLSVersion.TLSv1_3
    if groups: c.set_ecdh_curve(groups)
    if not tickets: c.options |= ssl.OP_NO_TICKET
    def info(conn, direction, version, content, kind, data):
        print("   ", direction, getattr(content, "name", content), getattr(kind, "name", kind), len(data), data[:80].hex() if getattr(kind, "name", "") not in ("CERTIFICATE",) else "")
    c._msg_callback = info
    s = socket.create_connection(("127.0.0.1", 3389)); s.settimeout(3)
    s.sendall(bytes([3,0,0,19,14,0xE0,0,0,0,0,0,1,0,8,0,3,0,0,0])); print("TLS13", groups, tickets, s.recv(100).hex())
    try:
        t = c.wrap_socket(s); print("  cipher", t.cipher()); print("  read", t.recv(100))
    except Exception as e: print("  result", repr(e))
    s.close()
