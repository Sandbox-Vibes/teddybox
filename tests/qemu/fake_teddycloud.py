#!/usr/bin/env python3
"""Stands in for teddyCloud in mkqcloudreset.sh: TLS with a client
certificate, and one behaviour per connection, which the real one cannot be
asked for (refuse, stay silent, another CA). Local only.

  fake_teddycloud.py <folder with the certificates> <log>

Ports of 127.0.0.1: 443 teddyCloud at home, 8443 its address for outside,
4443 another server, whose certificate is of another CA. The log has one line
per connection: the request with its headers, or why there was none.
"""
import json
import os
import socket
import ssl
import sys
import threading
import time

folder, log = sys.argv[1], open(sys.argv[2], "w")
HOME = ["ok", "refuse", "silent"]
lock = threading.Lock()


def note(**line):
    with lock:
        print(json.dumps(line), file=log, flush=True)


def read_request(s):
    d = b""
    while b"\r\n\r\n" not in d:
        p = s.recv(4096)
        if not p:
            return None
        d += p
    head, body = d.split(b"\r\n\r\n", 1)
    lines = head.decode().split("\r\n")
    return lines[0], dict(l.split(": ", 1) for l in lines[1:]), body


def serve(port, cert, steps):
    c = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    c.load_cert_chain(os.path.join(folder, cert + ".pem"), os.path.join(folder, cert + ".key"))
    c.load_verify_locations(os.path.join(folder, "client.pem"))
    c.verify_mode = ssl.CERT_REQUIRED
    c.verify_flags |= ssl.VERIFY_X509_PARTIAL_CHAIN
    srv = socket.create_server(("127.0.0.1", port))
    n = 0
    while True:
        raw, _ = srv.accept()
        raw.settimeout(40)
        step = steps[n] if n < len(steps) else "ok"
        n += 1
        try:
            s = c.wrap_socket(raw, server_side=True)
            r = read_request(s)
            if not r:
                note(port=port, step=step, error="closed without a request")
                continue
            cn = dict(x[0] for x in s.getpeercert()["subject"])["commonName"]
            note(port=port, step=step, line=r[0], headers=r[1], body=len(r[2]), client=cn)
            if step == "silent":
                time.sleep(30)
            elif step == "refuse":
                s.sendall(b"HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\n\r\n")
            else:
                s.sendall(b"HTTP/1.1 200 OK\r\nContent-Type: application/json; charset=utf-8\r\nContent-Length: 2\r\n\r\n{}")
            s.close()
        except (OSError, ValueError) as e:
            note(port=port, step=step, error=str(e))
        finally:
            raw.close()


for a in ((443, "server", HOME), (8443, "server", []), (4443, "other", [])):
    threading.Thread(target=serve, args=a, daemon=True).start()
while True:
    time.sleep(60)
