#!/usr/bin/env python3
"""Minimal local protocol demonstration. See README.md for wire details."""
import json
import socket
import struct
import time
import uuid

HOST, PORT = "127.0.0.1", 0  # Fill with BodyLink listener's port.
MAGIC, VERSION = 0x41555242, 1
HEADER = struct.Struct("<IHHIQ")

def send_frame(sock, kind, payload=b""):
    sock.sendall(HEADER.pack(MAGIC, VERSION, kind, len(payload), time.monotonic_ns()) + payload)

def main():
    # The real listener publishes this ephemeral endpoint and random token in a private local file.
    # Port 0 is intentionally not a usable destination until that listener exists.
    raise SystemExit("BodyLink TCP listener is not yet integrated; this example documents the planned handshake.")

if __name__ == "__main__":
    main()
