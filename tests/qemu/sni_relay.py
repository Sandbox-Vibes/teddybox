#!/usr/bin/env python3
"""What lies between the box and teddyCloud away from home, for mkqaway.sh:
a relay that, like Tailscale Funnel, reads the server name of the TLS
ClientHello, passes the connection on untouched if it knows the name and
closes it otherwise (also without a name). Plus the DNS for that name.
  sni_relay.py <name> <teddyCloud host:port>
Listens on 127.0.0.1: 8443 the relay, 53/udp the DNS (name -> 10.0.2.77,
where nothing answers, and 10.0.2.2, the PC as QEMU sees it). 4450 is teddyCloud's address at home: it opens once a
line comes on stdin."""
import socket, struct, sys, threading

NAME = sys.argv[1]
TC = (sys.argv[2].rsplit(":", 1)[0], int(sys.argv[2].rsplit(":", 1)[1]))


def log(*a):
    print(*a, flush=True)


def server_name(hello):
    """name in a ClientHello record, None without one"""
    try:
        p = 5 + 4 + 2 + 32
        p += 1 + hello[p]
        p += 2 + struct.unpack_from(">H", hello, p)[0]
        p += 1 + hello[p]
        end = p + 2 + struct.unpack_from(">H", hello, p)[0]
        p += 2
        while p < end:
            kind, n = struct.unpack_from(">HH", hello, p)
            if kind == 0:
                size = struct.unpack_from(">H", hello, p + 7)[0]
                return hello[p + 9:p + 9 + size].decode()
            p += 4 + n
    except (IndexError, struct.error):
        pass
    return None


def copy(a, b):
    try:
        while data := a.recv(16384):
            b.sendall(data)
    except OSError:
        pass
    for s in (a, b):
        try:
            s.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass


def serve(c, by_name):
    hello = b""
    if by_name:
        while len(hello) < 5 or len(hello) < 5 + struct.unpack_from(">H", hello, 3)[0]:
            data = c.recv(4096)
            if not data:
                c.close()
                return
            hello += data
        name = server_name(hello)
        log("relay: server name", name)
        if name != NAME:
            c.close()
            return
    else:
        log("home: connection")
    s = socket.create_connection(TC)
    s.sendall(hello)
    threading.Thread(target=copy, args=(s, c), daemon=True).start()
    copy(c, s)


def listen(port, by_name):
    l = socket.create_server(("127.0.0.1", port))
    while True:
        c, _ = l.accept()
        threading.Thread(target=serve, args=(c, by_name), daemon=True).start()


def dns():
    u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    u.bind(("127.0.0.1", 53))
    want = b"".join(bytes([len(p)]) + p.encode() for p in NAME.split(".")) + b"\0"
    while True:
        q, a = u.recvfrom(512)
        end = q.index(b"\0", 12) + 1
        known = q[12:end].lower() == want and q[end:end + 2] == b"\0\1"
        r = q[:2] + (b"\x81\x80" if known else b"\x81\x83") + b"\0\1" + (b"\0\2" if known else b"\0\0") + b"\0\0\0\0" + q[12:end + 4]
        u.sendto(r + (b"".join(b"\xc0\x0c\0\1\0\1\0\0\0\x3c\0\4\x0a\0\2" + last for last in (b"\x4d", b"\2")) if known else b""), a)


threading.Thread(target=dns, daemon=True).start()
threading.Thread(target=listen, args=(8443, True), daemon=True).start()
sys.stdin.readline()
log("teddyCloud answers at home")
listen(4450, False)
