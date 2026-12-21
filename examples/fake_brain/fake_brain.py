#!/usr/bin/env python3
"""Loopback BodyLink fake brain. Token file format is JSON: {"port":47800,"token":"..."}."""
import argparse
import json
import socket
import struct
import time

HOST, MAGIC, VERSION = "127.0.0.1", 0x41555242, 1
HEADER = struct.Struct("<IHHIQ")
HELLO, MIC, TRANSPORT, NOTE, CANCEL, VOICE, STATE, USER, HEARTBEAT = range(1, 10)

def frame(kind, payload=b""):
    return HEADER.pack(MAGIC, VERSION, kind, len(payload), time.monotonic_ns()) + payload

def read_exact(sock, count):
    data = bytearray()
    while len(data) < count:
        part = sock.recv(count - len(data))
        if not part:
            raise ConnectionError("BodyLink closed the connection")
        data.extend(part)
    return bytes(data)

def receive(sock):
    raw = read_exact(sock, HEADER.size)
    magic, version, kind, length, timestamp = HEADER.unpack(raw)
    if magic != MAGIC or version != VERSION or kind not in range(1, 10) or length > 1 << 20:
        raise ValueError("invalid BodyLink frame")
    return kind, read_exact(sock, length)

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--connection-file", help="BodyLink connection JSON file")
    args = parser.parse_args()
    path = args.connection_file or str(__import__("pathlib").Path.home() / ".aurora" / "body-link.json")
    with open(path, "r", encoding="utf-8") as f:
        config = json.load(f)
    port, token = int(config.get("port", 47800)), str(config["token"])
    if not 1 <= port <= 65535 or not token:
        raise ValueError("invalid BodyLink connection file")
    sock = socket.create_connection((HOST, port), timeout=5)
    sock.settimeout(None)
    try:
        token_bytes = token.encode("utf-8")
        sock.sendall(frame(HELLO, struct.pack("<HHH", 1, 1, len(token_bytes)) + token_bytes))
        kind, payload = receive(sock)
        if kind != HELLO or payload != struct.pack("<H", 1):
            raise ConnectionError("BodyLink rejected hello or version negotiation")
        print("Connected to BodyLink on 127.0.0.1; Ctrl+C to stop.")
        sock.settimeout(0.1)
        last_beat, last_state, last_ping = -1, 0, 0.0
        states = (0, 1, 2, 3, 4)
        while True:
            now = time.monotonic()
            if now - last_ping >= 1.0:
                sock.sendall(frame(HEARTBEAT, struct.pack("<Q", int(now * 1000))))
                last_ping = now
            try:
                kind, payload = receive(sock)
            except socket.timeout:
                continue
            if kind == TRANSPORT and len(payload) == 17:
                beat, bpm, playing = struct.unpack("<ddB", payload)
                if playing:
                    current = int(beat)
                    if current >= 2 and current // 2 != last_beat // 2:
                        # Chord is scheduled one beat ahead; piano pitches C/E/G.
                        start = beat + 1.0
                        for pitch in (60, 64, 67):
                            note = struct.pack("<BBBdd", 0, pitch, 82, start, 0.8)
                            sock.sendall(frame(NOTE, note))
                        last_beat = current
                    sock.sendall(frame(STATE, bytes((states[last_state % len(states)],))))
                    last_state += 1
    except KeyboardInterrupt:
        print("Stopping fake brain.")
    finally:
        sock.close()

if __name__ == "__main__":
    main()
