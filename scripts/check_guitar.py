#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-only
"""Plays a made-up guitar into the real AURORA's microphone socket and looks at
whether the improvisation studio hears it, and only when asked to.

    python3 scripts/check_guitar.py --app path/to/AURORA --bridge path/to/aurora-mcp [--pictures folder]

Linux only; needs PulseAudio besides what check_aurora.py needs. The guitar is a
few decaying overtones: it proves nothing about a real one, nor about
Windows, nor about the delay of a real sound card."""
import argparse, json, math, shutil, struct, subprocess, sys, time
from pathlib import Path
import check_voice

RATE = 48000


def pluck(note, seconds, loud=0.4):
    """One plucked string as floats: overtones that die away, the high ones sooner."""
    f = 440 * 2 ** ((note - 69) / 12); out = []
    for i in range(int(seconds * RATE)):
        t = i / RATE
        out.append(loud * min(1, t / 0.003) * min(1, (seconds - t) / 0.02) * sum(math.sin(2 * math.pi * f * k * t) / k ** 1.3 * math.exp(-t * (1.0 + 0.8 * k)) for k in range(1, 9)) / 2)
    return out


class Check(check_voice.Check):
    jam, guitar, record, band, close = (257, 146), (261, 103), (409, 103), (1180, 103), (1382, 103)

    def play_guitar(self, notes, seconds=0.5, channels=1, socket=0):
        """Into the microphone socket; in one of two when channels is 2."""
        one = [v for n in notes for v in pluck(n, seconds)]
        data = b"".join(struct.pack("<h", int(32000 * v)) if channels == 1 else struct.pack("<2h", *(int(32000 * v) if c == socket else 0 for c in range(2))) for v in one)
        return subprocess.Popen(["pacat", "--device=air", "--format=s16le", f"--rate={RATE}", f"--channels={channels}", "--latency-msec=30"], stdin=subprocess.PIPE, env=self.env), data

    def while_playing(self, look, *a, **k):
        p, data = self.play_guitar(*a, **k)
        import threading
        t = threading.Thread(target=lambda: (p.stdin.write(data), p.stdin.close())); t.start(); seen = []
        end = None      # a sound server holds the last second back
        while end is None or time.time() < end:
            if end is None and p.poll() is not None: end = time.time() + 1.5
            seen.append(look()); time.sleep(0.03)
        t.join(); return seen

    def run(self):
        au = self.au = self.start()
        here = lambda: au.tool("hear_light_instrument")
        names = lambda seen: [n for i, n in enumerate(seen) if n >= 0 and (i == 0 or seen[i - 1] != n)]
        try:
            self.click(525, 800); time.sleep(1.5); self.click(*self.jam); time.sleep(1.5); self.shot("guitar-1-studio")

            def off():
                self.expect(not here()["hears_guitar"], "it listens before being asked")
                seen = self.while_playing(lambda: here()["guitar_note"], [52, 55], 0.6)
                self.expect(set(seen) == {-1}, f"it heard {set(seen)}")
            self.check("nothing is heard before the user asks for it", off)

            def on():
                self.click(*self.guitar); time.sleep(0.5); self.shot("guitar-2-on"); self.expect(here()["hears_guitar"], "the switch does nothing")
                want = [40, 45, 52, 57, 64]
                seen = names(self.while_playing(lambda: here()["guitar_note"], want, 0.7)); self.shot("guitar-3-heard")
                self.expect([n for n in seen if n in want] == want and len(seen) <= len(want) + 1, f"played {want}, heard {seen}")
            self.check("switched on, every note arrives under its own name", on)

            def answer():
                seen = self.while_playing(here, [52, 55, 57, 59] * 4, 0.5); self.shot("guitar-3a-with-him"); t = time.time(); who = set()     # 120 a minute
                self.expect(seen[-1]["playing"], "they did not come in")
                self.expect(abs(seen[-1]["bpm"] - 120) <= 4, f"they play at {seen[-1]['bpm']}")
                while time.time() < t + 8: who.add(here()["speaker"]); time.sleep(0.05)
                self.shot("guitar-3b-answered"); self.expect(3 in who, f"the guitarist did not answer: {who}")
                self.expect(self.loudest(3) > 0.03, "nothing came out of the loudspeaker")
                self.click(*self.band); time.sleep(1)     # stop
                self.while_playing(here, [52, 55], 0.4); self.expect(not here()["playing"], "stopped players began again by themselves")
            self.check("they begin with him, and the guitarist answers", answer)

            for socket in (0, 1):
                def second():
                    time.sleep(1.5); seen = names(self.while_playing(lambda: here()["guitar_note"], [52, 59, 52], 0.7, channels=2, socket=socket))
                    self.expect([n for n in seen if n in (52, 59)] == [52, 59, 52], f"heard {seen}")
                self.check(f"a guitar in socket {socket + 1} is found", second)

            def silence():
                time.sleep(9); self.shot("guitar-4-nothing"); self.expect(here()["guitar_note"] == -1, "it hears a note in silence")
            self.check("silence stays silence, and the screen says so", silence)

            def record():
                self.click(*self.record); self.while_playing(here, [52, 55, 57, 59, 57, 55], 0.5); time.sleep(0.5); self.click(*self.record); time.sleep(1.5); self.shot("guitar-5-recorded")
                self.expect(au.tool("get_project")["midi_clips"], "the phrase is lost")
                names = [(t["name"], t.get("instrument")) for t in au.tool("get_project")["tracks"]]; self.expect("吉他" in str(names) and "Guitar" in str(names) and "人声" not in str(names), f"tracks {names}")
                text = str(au.tool("get_notes", from_beat=0, to_beat=400)); print("        recorded:", text[:400])
                self.expect("E3" in text and "G3" in text or "52" in text and "55" in text, "the notes are not the ones played")
            self.check("the phrase comes into the project when it is recorded", record)

            def leave():
                self.click(*self.jam); time.sleep(1); self.click(*self.guitar); time.sleep(0.3); self.click(*self.close); time.sleep(1); self.click(*self.jam); time.sleep(1)
                self.expect(not here()["hears_guitar"], "it still listens after the studio was closed"); self.click(*self.close)
                log = [json.loads(l) for l in (self.home / ".config/AURORA/Operations.jsonl").read_text().splitlines()]; jams = [l for l in log if l["log_type"] == "jam"]
                self.expect(len(jams) == 2 and jams[0]["success"] and jams[0]["metrics"]["notes"] >= 17 and 0.2 < jams[0]["metrics"]["peak"] < 1, f"{jams}")
                self.expect(not jams[1]["success"] and jams[1]["failure_type"] == "no_sound", f"{jams[1]}")
            self.check("closing the studio ends the listening, and how it went is written down", leave)
        finally:
            self.app.terminate()
            try: self.app.wait(10)
            except subprocess.TimeoutExpired: self.app.kill(); self.failed.append("AURORA closes")
            self.pulse.kill()
        print(f"\n{len(self.passed)} ok, {len(self.failed)} failed"); shutil.rmtree(self.home, ignore_errors=True)
        return len(self.failed)


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--app", required=True, type=lambda s: Path(s).resolve()); p.add_argument("--bridge", required=True, type=lambda s: Path(s).resolve())
    p.add_argument("--display", default=":79"); p.add_argument("--pictures")
    p.add_argument("--plugin", type=lambda s: Path(s).resolve(), help="the tests' AURORA Test Gain.vst3")
    a = p.parse_args()
    missing = [t for t in ("Xvfb", "xdotool", "pulseaudio", "pactl", "parec", "pacat") if not shutil.which(t)]
    if missing: sys.exit("needs " + ", ".join(missing))
    screen = subprocess.Popen(["Xvfb", a.display, "-screen", "0", "1600x900x24"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL); time.sleep(1)
    try: return Check(a).run()
    finally: screen.terminate(); screen.wait()


if __name__ == "__main__":
    sys.exit(main())
