#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-only
"""Lets the players of the real AURORA improvise, records them, and looks at the
tracks that come of it; then tries to lose a take.

    python3 scripts/check_jam.py --app path/to/AURORA --bridge path/to/aurora-mcp [--pictures folder]

Linux only; needs PulseAudio besides what check_aurora.py needs. Nobody waves a
hand here (tests/jam has made-up hands), and it proves nothing about Windows."""
import argparse, shutil, subprocess, sys, time
from pathlib import Path
import check_voice


class Check(check_voice.Check):
    jam, record, keep, band, close, fx = (257, 146), (537, 103), (409, 103), (1116, 103), (1382, 103), (188, 676)

    def play(self): self.click(*self.band); self.click(1111, 137)      # the menu's first line: begin, or stop

    def run(self):
        if self.a.plugin: shutil.copytree(self.a.plugin, self.home / ".vst3" / self.a.plugin.name)
        au = self.au = self.start()
        project = lambda: au.tool("get_project")
        try:
            self.click(525, 800); time.sleep(1.5)      # a new project
            self.shot("jam-1-arrange"); self.click(*self.jam); time.sleep(1); self.shot("jam-2-studio")

            def record():
                self.click(*self.record); self.play(); time.sleep(9); self.shot("jam-3-recording")
                self.click(*self.record); time.sleep(1.5); self.shot("jam-4-tracks")
                p = project(); clips = p["midi_clips"]
                self.expect(len(p["tracks"]) >= 3 and len(clips) == len(p["tracks"]), f"{p['tracks']}")
                self.expect(all(c["start_beat"] == 0 and c["length_beats"] % 4 == 0 for c in clips), f"{clips}")
                self.expect([c[1] for c in p["chords"]][:2] == ["C", "G"] and all(c[0] % 4 == 0 for c in p["chords"]), f"chords not on the bars: {p['chords']}")
                self.first = len(clips); self.click(900, 700)   # without a window manager the menu took the keyboard
                self.x("key", "space"); loud = self.loudest(3); self.shot("jam-4b-plays"); self.expect(0.05 < loud < 0.99, f"loudness {loud}"); self.x("key", "space")
            self.check("the players are recorded, each on his own track, and it sounds", record)

            def undo():
                self.x("key", "ctrl+z"); time.sleep(1); self.expect(not project()["tracks"], "one undo is not enough")
                self.x("key", "ctrl+shift+z"); time.sleep(1); self.expect(len(project()["midi_clips"]) == self.first, "redo")
            self.check("one undo takes it all away, one redo brings it back", undo)

            def keep():
                end = max(c["start_beat"] + c["length_beats"] for c in project()["midi_clips"])
                self.click(*self.jam); self.play(); time.sleep(6); self.shot("jam-5-not-recorded"); self.click(*self.keep); time.sleep(1.5); self.shot("jam-6-kept")
                new = project()["midi_clips"][self.first:]
                self.expect(len(new) >= 3 and all(c["start_beat"] >= end for c in new), f"{new}")
            self.check("what nobody recorded can still be kept, after what is there", keep)

            def follow():
                here = lambda: au.tool("hear_light_instrument")
                self.click(*self.jam); time.sleep(1); self.play(); time.sleep(2); self.expect(not here()["follows_project"], "it follows a project that does not play")
                self.x("key", "Home"); self.click(*self.band); self.click(1111, 162); time.sleep(4); self.shot("jam-6b-follows")   # the menu's second line: the project too
                self.expect(here()["follows_project"], "the players do not follow the project")
                self.click(*self.band); self.shot("jam-6c-menu"); self.click(1111, 162); time.sleep(1); self.expect(not here()["follows_project"], "it still follows")
                self.play(); self.click(*self.close); time.sleep(1)
            self.check("while the project plays, the players keep its bars and chords", follow)

            def leave():
                n = len(project()["midi_clips"]); self.click(*self.jam); time.sleep(1); self.click(*self.record); self.play(); time.sleep(5); self.click(*self.close); time.sleep(1.5)
                self.shot("jam-7-closed"); self.expect(len(project()["midi_clips"]) > n, "the take is lost")
            self.check("leaving the studio while it records loses nothing", leave)

            def nothing():
                n = len(project()["midi_clips"]); self.click(*self.jam); time.sleep(1)
                self.click(*self.record); time.sleep(2); self.click(*self.record); time.sleep(1); self.shot("jam-8-nothing")
                self.expect(len(project()["midi_clips"]) == n, "an empty take came in"); self.click(*self.close)
            self.check("a recording of nothing changes nothing", nothing)

            def plugins():
                self.click(1334, 101); time.sleep(8); self.shot("jam-9-mixer")   # nobody asks it to look
                known = "".join(f.read_text(errors="ignore") for f in (self.home / ".config").rglob("*.xml"))
                self.expect("AURORA Test Gain" in known, "the plug-in was not found by itself")
                self.click(*self.fx); self.shot("jam-10-fx-menu"); self.x("key", "Escape")
            if self.a.plugin: self.check("the mixer finds the user's plug-ins by itself", plugins)
            else: self.skip("plug-ins", "no --plugin given")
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
    missing = [t for t in ("Xvfb", "xdotool", "pulseaudio", "pactl", "parec") if not shutil.which(t)]
    if missing: sys.exit("needs " + ", ".join(missing))
    screen = subprocess.Popen(["Xvfb", a.display, "-screen", "0", "1600x900x24"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL); time.sleep(1)
    try: return Check(a).run()
    finally: screen.kill()


if __name__ == "__main__":
    sys.exit(main())
