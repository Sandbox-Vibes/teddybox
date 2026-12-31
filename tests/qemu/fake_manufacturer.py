#!/usr/bin/env python3
"""Stands in for the manufacturer cloud in mkqrelease.sh: TLS with a client
certificate, answers as recorded in issue #172. Never the real cloud.

  fake_manufacturer.py <port> <folder with the certificates> <log>

The first connections are the releases of qemu_release_test.c, one behaviour
each; after them it answers like the real one. The log has one line per
connection: the request with its headers, or why there was none.
"""
import json
import os
import socket
import ssl
import sys
import time

port, folder, log = int(sys.argv[1]), sys.argv[2], open(sys.argv[3], "w")
STEPS = ["ok", "refuse", "wrong name", "silent"]


def context(name):
    c = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    c.load_cert_chain(os.path.join(folder, name + ".pem"), os.path.join(folder, name + ".key"))
    c.load_verify_locations(os.path.join(folder, "manufacturer.pem"))
    c.verify_mode = ssl.CERT_REQUIRED
    return c


good, wrong = context("server"), context("wrong")


def note(**line):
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
    headers = dict(l.split(": ", 1) for l in lines[1:])
    while len(body) < int(headers.get("Content-Length", 0)):
        body += s.recv(4096)
    return lines[0], headers, body


srv = socket.create_server(("127.0.0.1", port))
n = 0
while True:
    raw, _ = srv.accept()
    raw.settimeout(40)
    step = STEPS[n] if n < len(STEPS) else "cloud"
    n += 1
    try:
        s = (wrong if step == "wrong name" else good).wrap_socket(raw, server_side=True)
        r = read_request(s)
        if not r:
            note(step=step, error="closed without a request")
            continue
        line, headers, body = r
        cn = dict(x[0] for x in s.getpeercert()["subject"])["commonName"]
        note(step=step, line=line, headers=headers, body=len(body), client=cn)
        if step == "silent":
            time.sleep(30)
        elif step == "refuse":
            s.sendall(b"HTTP/1.1 403 Forbidden\r\nServer: nginx\r\nContent-Length: 0\r\n\r\n")
        elif "/v1/time" in line:
            t = str(int(time.time())).encode()
            s.sendall(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n%s" % (len(t), t))
        elif "/v1/claim/" in line:
            s.sendall(b"HTTP/1.1 204 No Content\r\nServer: nginx\r\n\r\n")
            time.sleep(3)  # keeps the connection open: the box has to end it
        else:
            s.sendall(b"HTTP/1.1 200 OK\r\nContent-Type: application/json; charset=utf-8\r\nContent-Length: 2\r\n\r\n{}")
        s.close()
    except (OSError, ValueError) as e:
        note(step=step, error=str(e))
    finally:
        raw.close()
