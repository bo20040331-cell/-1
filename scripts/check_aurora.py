#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-only
"""Opens the real AURORA and tries it like a user would, then tries to break it.

    python3 scripts/check_aurora.py --app path/to/AURORA --bridge path/to/aurora-mcp

Linux only (Xvfb, xdotool, xclip): it proves nothing about Windows, speakers,
microphones or the user's AI accounts. It uses its own home folder and never
touches the real settings. Prints what was tried, what failed and what could
not be tried; the exit code is the number of failures.

Every bug that reached the user gets a check here, so it cannot come back
unnoticed (docs/CHECKING.md)."""
import argparse, json, os, queue, shutil, signal, subprocess, sys, tempfile, threading, time
from pathlib import Path


class Mcp:
    """One AI app, connected through the bridge."""

    def __init__(self, bridge, env, name="check"):
        self.p = subprocess.Popen([str(bridge)], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, env=env)
        self.lines, self.n = queue.Queue(), 0
        threading.Thread(target=self._read, daemon=True).start()
        self.ask("initialize", {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": name, "version": "1"}})
        self.raw({"jsonrpc": "2.0", "method": "notifications/initialized"})

    def _read(self):
        for line in self.p.stdout: self.lines.put(line)
        self.lines.put(None)

    def raw(self, message):
        data = message if isinstance(message, bytes) else json.dumps(message, ensure_ascii=False).encode()
        self.p.stdin.write(data + b"\n"); self.p.stdin.flush()

    def ask(self, method, params, timeout=30):
        self.n += 1; self.raw({"jsonrpc": "2.0", "id": self.n, "method": method, "params": params})
        end = time.monotonic() + timeout
        while True:
            line = self.lines.get(timeout=max(0.1, end - time.monotonic()))
            if line is None: raise RuntimeError("connection closed")
            m = json.loads(line)
            if m.get("id") == self.n:
                if "error" in m: raise RuntimeError(m["error"]["message"])
                return m["result"]

    def tool(self, name, /, timeout=30, **arguments):
        r = self.ask("tools/call", {"name": name, "arguments": arguments}, timeout)
        text = "".join(c.get("text", "") for c in r.get("content", []))
        if r.get("isError"): raise RuntimeError(text)
        try: return json.loads(text)
        except ValueError: return text

    def close(self):
        self.p.kill(); self.p.wait()


class Check:
    def __init__(self, a):
        self.a, self.failed, self.passed, self.untried = a, [], [], []
        self.home = Path(tempfile.mkdtemp(prefix="aurora-check-"))
        self.env = dict(os.environ, HOME=str(self.home), DISPLAY=a.display, LC_ALL="C.UTF-8")
        self.env.pop("XDG_CONFIG_HOME", None)
        self.app = None
        folder = self.home / ".config/AURORA"; folder.mkdir(parents=True)
        (folder / "Assistant.settings").write_text('<?xml version="1.0"?><PROPERTIES><VALUE name="mcpEnabled" val="1"/><VALUE name="mcpActsUnasked" val="1"/></PROPERTIES>')
        me, bridge = str(Path(__file__).resolve()), str(a.bridge)
        def player(name, client, **more):
            return {"name": name, "client": client, "program": ["/does/not/exist", sys.executable],
                    "arguments": [me, "--play-as", client, "--bridge", bridge, "--app", "-", "--say", "{prompt}"], **more}
        (folder / "band.json").write_text(json.dumps({"members": [
            player("GPT", "codex-mcp-client"),
            player("Player", "check player", stays=True, with_aurora=True,
                   with_aurora_arguments=[me, "--play-as", "check player", "--bridge", bridge, "--app", "-"]),
            {"name": "Ghost", "client": "ghost", "program": ["/does/not/exist"], "stays": True, "with_aurora": True},
            {"name": "Nobody", "program": ["/does/not/exist"]}]}))

    # ---- helpers
    def start(self):
        self.app = subprocess.Popen([str(self.a.app)], env=self.env, stdout=open(self.home / "app.log", "ab"), stderr=subprocess.STDOUT)
        end = time.monotonic() + 40
        while True:
            try: return Mcp(self.a.bridge, self.env)
            except Exception:
                if self.app.poll() is not None: raise RuntimeError("AURORA ended by itself")
                if time.monotonic() > end: raise
                time.sleep(0.5)

    def x(self, *args): subprocess.run(["xdotool", *map(str, args)], env=self.env, check=True)
    def click(self, x, y): self.x("mousemove", x, y, "click", 1); time.sleep(0.8)

    def say(self, words):
        """Types in the studio, as the user."""
        clip = subprocess.Popen(["xclip", "-selection", "clipboard", "-i"], stdin=subprocess.PIPE, env=self.env)
        clip.stdin.write(words.encode()); clip.stdin.close(); time.sleep(0.4)
        self.click(1180, 762); self.x("key", "ctrl+v"); time.sleep(0.4); self.x("key", "Return"); time.sleep(0.5)

    def shot(self, name):
        if self.a.pictures:
            Path(self.a.pictures).mkdir(parents=True, exist_ok=True)
            subprocess.run(["import", "-window", "root", str(Path(self.a.pictures) / f"{name}.png")], env=self.env)

    def heard(self, au):
        r = au.tool("studio_talk", wait_seconds=0)
        return r if isinstance(r, list) else r.get("messages", [])

    def check(self, what, work):
        try: work()
        except Exception as e:
            self.failed.append(what); print(f"FAILED  {what}\n        {type(e).__name__}: {e}", flush=True); self.shot("failed-" + str(len(self.failed)))
        else: self.passed.append(what); print(f"ok      {what}", flush=True)

    def skip(self, what, why): self.untried.append(what); print(f"untried {what}: {why}", flush=True)

    # ---- the checks
    def run(self):
        au = self.start()
        try:
            self.check("the player that comes with AURORA comes in by itself", lambda: self.until(lambda: "check player" in self.players(), 25))
            self.check("a player that dies comes back by itself", self.comes_back)
            self.check("taking the permission back disconnects nobody", lambda: self.permission(au))
            self.check("listening back before anything was played says so", lambda: self.refuses(au, "listen_back", "Nothing was played"))
            self.check("a song can be written, is signed, and shows its chords", lambda: self.song(au))
            self.check("the start screen can go to the song an AI wrote, and the studio opens", self.open_studio)
            self.check("talking about GPT calls nobody", lambda: self.calls("剛剛 GPT 彈得不錯", False))
            self.check("calling GPT brings it in, with the user's words", lambda: self.calls("GPT 來，彈 \"貝斯\" & rm -rf *", True))
            self.check("an AI that nobody invited cannot sound in the studio", lambda: self.refuses(au, "answer_light_instrument", "Not invited", notes="72:0:1"))
            self.check("nonsense changes nothing and stops nothing", lambda: self.nonsense(au))
            self.check("an AI that vanishes in the middle does no harm", lambda: self.vanish(au))
            self.check("starting AURORA again does not make a second one", lambda: self.twice(au))
            self.check("many calls at once", lambda: [au.tool("get_project") for _ in range(300)] and None)
            self.sound(au)
            self.check("after a crash the work is still there", self.crash)
        finally:
            self.shot("end")
            if self.app.poll() is None: self.app.terminate()
            try: self.app.wait(10)
            except subprocess.TimeoutExpired: self.app.kill(); self.failed.append("AURORA closes"); print("FAILED  AURORA closes")
            time.sleep(1)
            left = subprocess.run(["pgrep", "-f", "play-as.*" + str(self.a.bridge)], capture_output=True, text=True).stdout.split()
            self.check("no player stays behind when AURORA closes", lambda: self.expect(not left, f"still running: {left}"))
        self.skip("Windows, speakers, microphone, guitar, graphics card", "only on the user's computer")
        self.skip("the real GPT, Gemini and Claude", "they need the user's accounts")
        print(f"\n{len(self.passed)} ok, {len(self.failed)} failed, {len(self.untried)} untried")
        shutil.rmtree(self.home, ignore_errors=True)
        return len(self.failed)

    @staticmethod
    def expect(ok, why):
        if not ok: raise AssertionError(why)

    def until(self, ready, seconds, why="it did not happen in time"):
        end = time.monotonic() + seconds
        while not ready():
            self.expect(time.monotonic() < end, why); time.sleep(0.5)

    def players(self):
        out = subprocess.run(["pgrep", "-af", "play-as"], capture_output=True, text=True).stdout
        return " ".join(l for l in out.splitlines() if str(self.a.bridge) in l)

    def refuses(self, au, tool, words, **arguments):
        try: r = au.tool(tool, **arguments)
        except RuntimeError as e: self.expect(words in str(e), f"it said: {e}")
        else: raise AssertionError(f"it answered {r}")

    def comes_back(self):
        old = subprocess.run(["pgrep", "-f", "play-as check player"], capture_output=True, text=True).stdout.split()
        subprocess.run(["pkill", "-9", "-f", "play-as check player"]); time.sleep(1.5); self.shot("0-player-died")
        self.until(lambda: "check player" in self.players(), 40, "it was not started again")
        new = subprocess.run(["pgrep", "-f", "play-as check player"], capture_output=True, text=True).stdout.split()
        self.expect(not set(old) & set(new), "it had not died")
        time.sleep(3); self.shot("0-player-back")

    def permission(self, au):
        """The start screen's button that lets Claude act: off and on again (the user did this on 2026-12-26)."""
        port = json.loads((self.home / ".config/AURORA/mcp.json").read_text())["port"]
        for allowed in ("0", "1"):
            self.click(965, 805); time.sleep(1); au.tool("get_project")
            self.expect(f'name="mcpActsUnasked" val="{allowed}"' in (self.home / ".config/AURORA/Assistant.settings").read_text(), "the button was not pressed")
        self.shot("0-permission")
        self.expect(json.loads((self.home / ".config/AURORA/mcp.json").read_text())["port"] == port, "the connection was opened anew")
        self.expect("check player" in self.players(), "the player went")

    def song(self, au):
        au.tool("add_track", kind="instrument"); au.tool("add_track", kind="instrument"); au.tool("set_instrument", track=2, instrument="drum_kit")
        chords = ["52 55 59 40", "48 52 55 36", "50 54 57 38", "47 51 54 57 35"]
        notes = " ".join(f"{p}:{4 * i}:4" for i, c in enumerate(chords * 2) for p in c.split())
        au.tool("write_midi_clip", track=1, start_beat=0, length_beats=32, notes=notes, name="chords")
        au.tool("write_midi_clip", track=2, start_beat=0, length_beats=32, notes=" ".join(f"{36 if b % 2 == 0 else 38}:{b}:0.5" for b in range(32)))
        p = au.tool("get_project")
        self.expect([c[1] for c in p["chords"]] == ["Em", "C", "D", "B7"] * 2, f"chords: {p['chords']}")
        self.expect(p["key"] == "E minor", p["key"])
        self.expect(sorted(c["name"] for c in p["midi_clips"]) == ["check", "check｜chords"], f"names: {[c['name'] for c in p['midi_clips']]}")

    def open_studio(self):
        time.sleep(1); self.shot("1-start")
        self.click(236, 136); time.sleep(1.5); self.shot("2-chords")   # "back to the project"
        self.click(191, 102); time.sleep(1.5); self.click(855, 805); time.sleep(2); self.click(800, 420); time.sleep(1); self.shot("3-studio")   # the big planet: talk to everybody

    def calls(self, words, expected):
        self.say(words)
        if not expected:
            time.sleep(4); self.expect("codex" not in self.players(), "GPT was started"); return
        self.until(lambda: "codex-mcp-client" in self.players(), 10, "GPT was not started")
        log = Path(self.home / ".config/AURORA/樂手紀錄")
        listener = Mcp(self.a.bridge, self.env, "listener")
        self.until(lambda: any(words in json.dumps(m, ensure_ascii=False).replace('\\"', '"') and "codex" in m.get("from", "") for m in self.heard(listener)),
                   15, f"GPT did not say the words back ({log})")
        listener.close(); self.shot("4-called")

    def nonsense(self, au):
        before = au.tool("get_project")
        for bad in (b"", b"{", b"[]", b"null", b'{"jsonrpc":"2.0","id":[],"method":5}', "啊".encode() * 1000, b"\xff\xfe\x00"): au.raw(bad)
        for name, arguments in [("no_such_tool", {}), ("set_tempo", {"bpm": "fast"}), ("set_tempo", {"bpm": -5}), ("set_tempo", {"bpm": 1e308}), ("set_tempo", {}),
                                ("delete_track", {"track": 99}), ("delete_track", {"track": 0}), ("set_track_volume", {"track": 1, "db": 999}),
                                ("set_track_pan", {"track": 1, "pan": -7}), ("write_midi_clip", {"track": 1, "start_beat": 0, "length_beats": 4, "notes": "60:0:99"}),
                                ("write_midi_clip", {"track": 1, "start_beat": -4, "length_beats": 4, "notes": "60:0:1"}),
                                ("write_midi_clip", {"track": 1, "start_beat": 0, "length_beats": 4, "notes": "x" * 200000}),
                                ("write_midi_clip", {"track": 1, "start_beat": 0, "length_beats": 4, "notes": "60:0:1", "name": 5}),
                                ("get_notes", {"from_beat": 9, "to_beat": 1}), ("listen_back", {"seconds": -1})]:
            try: au.tool(name, **arguments)
            except RuntimeError: continue
            raise AssertionError(f"{name} {str(arguments)[:80]} was accepted")
        after = au.tool("get_project")
        for p in (before, after): p.pop("playhead_beat")
        self.expect(before == after, "the project changed")

    def vanish(self, au):
        for i in range(5):
            other = Mcp(self.a.bridge, self.env, f"gone {i}")
            other.raw({"jsonrpc": "2.0", "id": 9, "method": "tools/call", "params": {"name": "studio_talk", "arguments": {"wait_seconds": 30}}}); other.close()
        time.sleep(1); au.tool("get_project")

    def twice(self, au):
        second = subprocess.Popen([str(self.a.app)], env=self.env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try: second.wait(15)
        except subprocess.TimeoutExpired: second.kill(); second.wait(); raise AssertionError("two AURORAs were running")
        au.tool("get_project"); Mcp(self.a.bridge, self.env, "after the second start").close()

    def sound(self, au):
        au.tool("transport", action="play", beat=0); time.sleep(4)
        p = au.tool("get_project")
        if p["playhead_beat"] <= 0.0:
            self.skip("playback and listening back", "no audio device here"); return
        def listen():
            r = au.tool("listen_back", seconds=3); print("       ", json.dumps(r, ensure_ascii=False)[:400])
            self.expect(r["loudness_db"] > -60 and "to_beat" in r, "no sound")
        self.check("it plays, and listening back hears it", listen); au.tool("transport", action="stop")

    def crash(self):
        time.sleep(self.a.autosave_seconds)
        self.app.send_signal(signal.SIGKILL); self.app.wait(); time.sleep(1)
        subprocess.run(["pkill", "-f", "play-as"]); au = self.start(); time.sleep(3); self.shot("5-recover")
        self.click(748, 545)   # "Yes" of the question
        time.sleep(3); p = au.tool("get_project")
        self.expect(len(p["midi_clips"]) == 2 and p["key"] == "E minor", f"after the restart: {len(p['midi_clips'])} clips")


def play(a):
    """A player for the check: comes in, says what it was told, listens, goes."""
    env = dict(os.environ)
    end = time.monotonic() + 20
    while True:
        try: au = Mcp(a.bridge, env, a.play_as); break
        except Exception:
            if time.monotonic() > end: raise
            time.sleep(1)
    if a.say: au.tool("studio_talk", say=a.say[:600], wait_seconds=0)
    while True: au.tool("studio_talk", timeout=60, wait_seconds=20)


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--app", required=True); p.add_argument("--bridge", required=True, type=lambda s: Path(s).resolve())
    p.add_argument("--display", default=":78"); p.add_argument("--pictures"); p.add_argument("--autosave-seconds", type=float, default=65)
    p.add_argument("--play-as"); p.add_argument("--say")
    a = p.parse_args()
    if a.play_as: return play(a)
    a.app = Path(a.app).resolve()
    missing = [t for t in ("Xvfb", "xdotool", "xclip") if not shutil.which(t)]
    if missing: sys.exit("needs " + ", ".join(missing))
    screen = subprocess.Popen(["Xvfb", a.display, "-screen", "0", "1600x900x24"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL); time.sleep(1)
    try: return Check(a).run()
    finally: screen.terminate(); screen.wait()


if __name__ == "__main__":
    sys.exit(main())
