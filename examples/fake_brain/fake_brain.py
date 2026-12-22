#!/usr/bin/env python3
"""A stand-in for a brain: it says hello, hears the microphone level and, while
AURORA plays, schedules a chord one beat ahead every two beats. With --drums it
reports a steady beat instead, for "跟着我打鼓", and can misbehave on purpose.
Python standard library only; it talks to 127.0.0.1 and nothing else. See docs/BODY_LINK.md."""
import argparse
import json
import math
import os
import select
import socket
import struct
import sys
import time
from pathlib import Path

HOST, MAGIC, VERSION = "127.0.0.1", 0x41555242, 2
HEADER = struct.Struct("<IHHIQ")
HELLO, MIC, TRANSPORT, NOTE, CANCEL, VOICE, STATE, USER, HEARTBEAT, BEAT = range(1, 11)
RESTING, LISTENING, THINKING, SPEAKING, PLAYING = range(5)
CHORDS = ((60, 64, 67), (57, 60, 64), (53, 57, 60), (55, 59, 62))  # C, Am, F, G


def default_connection_file():
    if sys.platform == "win32":
        base = Path(os.environ["APPDATA"])
    elif sys.platform == "darwin":
        base = Path.home() / "Library"
    else:
        base = Path.home() / ".config"
    return base / "AURORA" / "body-link.json"


def frame(kind, payload=b""):
    return HEADER.pack(MAGIC, VERSION, kind, len(payload), time.monotonic_ns()) + payload


def take_frame(buffer):
    """Removes one complete frame from the buffer; None while it is incomplete."""
    if len(buffer) < HEADER.size:
        return None
    magic, version, kind, length, _ = HEADER.unpack_from(buffer)
    if magic != MAGIC or version != VERSION or kind not in range(1, 11) or length > 1 << 20:
        raise ValueError("invalid BodyLink frame")
    if len(buffer) < HEADER.size + length:
        return None
    payload = bytes(buffer[HEADER.size:HEADER.size + length])
    del buffer[:HEADER.size + length]
    return kind, payload


class Drums:
    """Reports the beats of a perfectly steady music that starts with the first sound it gets."""

    def __init__(self, args):
        self.args, self.start, self.count, self.beats_sent = args, None, 0, 0

    def heard(self, position, rate, length):
        """The frames to send after hearing this block."""
        args = self.args
        if self.start is None:
            self.start = position + rate // 2
        frames, now = [], position + length
        while True:
            at = self.start + self.count * 60.0 * rate / args.bpm
            if at + args.delay_ms * rate / 1000 > now:
                return frames
            self.count += 1
            seconds = (at - self.start) / rate
            if args.silent_from <= seconds < args.silent_from + args.silent_for:
                continue
            good = frame(BEAT, struct.pack("<QQdfBB", self.count, round(at), args.bpm, 0.9, (self.count - 1) % 4 + 1, 4))
            frames += [good] * (2 if args.duplicate else 1)
            self.beats_sent += 1
            if args.stale:
                frames.append(frame(BEAT, struct.pack("<QQdfBB", self.count, max(0, round(at - 3 * rate)), args.bpm, 0.9, 1, 4)))
            if args.garbage:
                frames.append(frame(BEAT, struct.pack("<QQdfBB", self.count, round(at), math.nan, 9.0, 0, 0)))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--connection-file", type=Path, default=default_connection_file())
    parser.add_argument("--seconds", type=float, default=0, help="stop after this long (0 = until Ctrl+C)")
    parser.add_argument("--drums", action="store_true", help="report beats for the drummer instead of playing chords")
    parser.add_argument("--bpm", type=float, default=100, help="tempo to report with --drums")
    parser.add_argument("--delay-ms", type=float, default=20, help="how long after a beat it is reported")
    parser.add_argument("--silent-from", type=float, default=math.inf, help="stop reporting after this many seconds")
    parser.add_argument("--silent-for", type=float, default=5, help="and start again after this many more")
    parser.add_argument("--duplicate", action="store_true", help="report every beat twice")
    parser.add_argument("--stale", action="store_true", help="also report beats that are three seconds old")
    parser.add_argument("--garbage", action="store_true", help="also report beats with impossible numbers")
    args = parser.parse_args()
    drums = Drums(args) if args.drums else None
    config = json.loads(args.connection_file.read_text(encoding="utf-8"))
    token = config["token"].encode("utf-8")

    sock = socket.create_connection((HOST, int(config["port"])), timeout=5)
    sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
    sock.sendall(frame(HELLO, struct.pack("<HHH", VERSION, VERSION, len(token)) + token))

    buffer, started, last_ping, last_print = bytearray(), time.monotonic(), 0.0, 0.0
    accepted, chord, state, level, samples = False, None, None, 0.0, 0
    try:
        while not args.seconds or time.monotonic() - started < args.seconds:
            now = time.monotonic()
            if accepted and now - last_ping >= 0.5:
                sock.sendall(frame(HEARTBEAT, struct.pack("<Q", int(now * 1000))))
                last_ping = now
            if select.select([sock], [], [], 0.05)[0]:
                data = sock.recv(65536)
                if not data:
                    raise ConnectionError("AURORA closed the connection")
                buffer += data
            while (message := take_frame(buffer)) is not None:
                kind, payload = message
                if kind == HELLO:
                    accepted = True
                    print("Connected to AURORA.", flush=True)
                elif kind == MIC:
                    values = struct.unpack(f"<{(len(payload) - 12) // 4}f", payload[12:])
                    samples += len(values)
                    if drums:
                        position, rate = struct.unpack_from("<QI", payload)
                        for message_bytes in drums.heard(position, rate, len(values)):
                            sock.sendall(message_bytes)
                    level = math.sqrt(sum(v * v for v in values) / max(1, len(values)))
                elif kind == TRANSPORT and not drums:
                    beat, _bpm, playing = struct.unpack("<ddB", payload)
                    wanted = PLAYING if playing else LISTENING if level > 0.02 else RESTING
                    if wanted != state:
                        state = wanted
                        sock.sendall(frame(STATE, bytes((state,))))
                    bar = int(beat + 1) // 2 + 1  # the next chord starts one to three beats ahead
                    if playing and bar != chord:
                        chord = bar
                        for pitch in CHORDS[bar % len(CHORDS)]:
                            sock.sendall(frame(NOTE, struct.pack("<BBBdd", 0, pitch, 82, bar * 2.0, 1.8)))
                        print(f"Beat {beat:.2f}: chord scheduled for beat {bar * 2}", flush=True)
                    elif not playing:
                        chord = None
            if now - last_print >= 2 and samples:
                beats = f", {drums.beats_sent} beats reported" if drums else ""
                print(f"Microphone: {samples} samples, level {level:.3f}{beats}", flush=True)
                last_print = now
    except KeyboardInterrupt:
        pass
    finally:
        sock.close()
    return 0 if accepted else 1


if __name__ == "__main__":
    raise SystemExit(main())
