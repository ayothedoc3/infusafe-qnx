#!/usr/bin/env python3
# Copyright 2026 InfuSafe-QNX contributors
# SPDX-License-Identifier: Apache-2.0
#
# Simulation only. Not a medical device. Not for clinical use.
#
# Small read-only web UI. It serves tools/dash/index.html and proxies one
# JSON line from alarmd's TCP status port. It accepts no pump commands.

import argparse
import os
import socket
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
PAGE = os.path.join(ROOT, "tools", "dash", "index.html")
STATUS_HOST = "127.0.0.1"
STATUS_PORT = 9000


def read_status(host, port, timeout=1.5):
    sock = socket.create_connection((host, port), timeout=timeout)
    try:
        sock.settimeout(timeout)
        data = b""
        while b"\n" not in data:
            chunk = sock.recv(4096)
            if not chunk:
                break
            data += chunk
            if len(data) > 65536:
                break
    finally:
        sock.close()
    line = data.split(b"\n", 1)[0].strip()
    if not line:
        raise OSError("empty status")
    return line


class Handler(BaseHTTPRequestHandler):
    def log_message(self, fmt, *args):
        return

    def do_GET(self):
        path = self.path.split("?", 1)[0]
        if path in ("/", "/index.html"):
            with open(PAGE, "rb") as fh:
                body = fh.read()
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Cache-Control", "no-store")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return
        if path == "/api/status":
            try:
                body = read_status(STATUS_HOST, STATUS_PORT)
            except OSError:
                body = b'{"sim":true,"disclaimer":"simulation, not a medical device","alarm_highest":"NONE","alarms":[],"pump":{"present":false}}'
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.send_header("Cache-Control", "no-store")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return
        self.send_error(404)


def main():
    global STATUS_HOST, STATUS_PORT
    parser = argparse.ArgumentParser(description="InfuSafe read-only dashboard")
    parser.add_argument("--host", default="0.0.0.0")
    parser.add_argument("--port", type=int, default=8080)
    parser.add_argument("--status-host", default="127.0.0.1")
    parser.add_argument("--status-port", type=int, default=9000)
    args = parser.parse_args()
    STATUS_HOST = args.status_host
    STATUS_PORT = args.status_port
    server = ThreadingHTTPServer((args.host, args.port), Handler)
    print("infusafe-dash http://%s:%d  status tcp %s:%d" % (
        args.host, args.port, STATUS_HOST, STATUS_PORT))
    print("Simulation only. Not a medical device.")
    server.serve_forever()


if __name__ == "__main__":
    main()
