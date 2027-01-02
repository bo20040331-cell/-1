#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-only
"""Opens the real AURORA with a made-up brain that has ears: does it get the sound
that was played, and is everything it does written down, also what fails?

    python3 scripts/check_listen.py --app path/to/AURORA --bridge path/to/aurora-mcp [--pictures folder]

Linux only; needs PulseAudio and xclip besides what check_aurora.py needs. The brain
answers from a table: this proves neither that a model hears anything nor Windows."""
import argparse, base64, io, json, os, shutil, socketserver, struct, subprocess, sys, threading, time, wave
from pathlib import Path
import check_voice

ANSWERS = {"鋼琴小聲 3 dB": {"action": "set_track_volume", "params": {"track": 1, "db": -3}},
           "刪掉第九軌": {"action": "delete_track", "params": {"track": 9}},
           "幫我訂披薩": {"action": "refuse", "reason": "這個我做不到"}}


def serve(kind, hello, folder):
    n = [0]

    class Line(socketserver.StreamRequestHandler):
        def handle(self):
            request = json.loads(self.rfile.readline()); assert request.pop("token") == "key"
            if "wav" in request:
                with wave.open(io.BytesIO(base64.b64decode(request["wav"]))) as w:
                    data = w.readframes(w.getnframes()); k = len(data) // 2
                    request["wav"] = {"rate": w.getframerate(), "channels": w.getnchannels(), "seconds": k / w.getframerate(), "peak": max(map(abs, struct.unpack(f"<{k}h", data))) / 32768}
            with open(Path(folder) / f"{kind}.jsonl", "a") as f: f.write(json.dumps(request, ensure_ascii=False) + "\n")
            n[0] += 1
            if request.get("op") == "listen":
                answer = {"error": "沒有耳朵"} if (Path(folder) / "deaf").exists() else {"heard": "音很密、越彈越大聲"}
            else: answer = {**ANSWERS.get(request["said"], {"action": "chat", "reply": "嗯，" + request["said"]}), "trace": {"id": f"t{n[0]}", "ms": 5, "heard": "音很密、越彈越大聲"}}
            self.wfile.write(json.dumps(answer, ensure_ascii=False).encode() + b"\n")
    with socketserver.ThreadingTCPServer(("127.0.0.1", 0), Line) as server:
        parent = os.getppid()
        def leave():
            while os.getppid() == parent: time.sleep(0.5)
            os._exit(0)
        threading.Thread(target=leave, daemon=True).start()
        Path(hello + ".new").write_text(json.dumps({"port": server.server_address[1], "token": "key"})); os.replace(hello + ".new", hello)
        server.serve_forever()


class Check(check_voice.Check):
    box, apply = (1220, 716), (1156, 672)   # on the start screen

    def __init__(self, a):
        super().__init__(a)
        folder = self.folder = self.home / ".config/AURORA"
        (folder / "aurora-voice.json").unlink(); (folder / "aurora-gpt.json").unlink()
        settings = folder / "Assistant.settings"; settings.write_text(settings.read_text().replace('name="mcpActsUnasked" val="0"', 'name="mcpActsUnasked" val="1"'))
        self.setup("brain")

    def setup(self, kind, **more):
        (self.folder / f"aurora-{kind}.json").write_text(json.dumps({"name": kind, "program": sys.executable, "arguments": [str(Path(__file__).resolve()), "--serve", kind, str(self.home)], **more}))

    def say(self, words, wait=2.0):
        clip = subprocess.Popen(["xclip", "-selection", "clipboard", "-i"], stdin=subprocess.PIPE, env=self.env)
        clip.stdin.write(words.encode()); clip.stdin.close(); time.sleep(0.3)
        self.click(*self.box); self.x("key", "ctrl+v"); time.sleep(0.3); self.x("key", "Return"); time.sleep(wait)

    def record(self):
        f = self.folder / "Operations.jsonl"
        return [json.loads(l) for l in f.read_text().splitlines()] if f.exists() else []

    def play(self, seconds): self.say("播放", 0); time.sleep(seconds); self.say("停", 1)

    def run(self):
        au = self.au = self.start()
        project = lambda: au.tool("get_project")
        volume = lambda: project()["tracks"][0]["volume_db"]
        listened = lambda: [h for h in self.heard("brain") if h.get("op") == "listen"]
        try:
            au.tool("add_track", kind="instrument"); au.tool("rename_track", track=1, name="鋼琴")
            au.tool("write_midi_clip", track=1, start_beat=0, length_beats=400, notes="60:0:1 64:1:1 67:2:1 72:3:1", repeat_beats=4)
            self.click(800, 440); time.sleep(3)

            def silence():
                self.say("你好嗎"); self.expect(self.heard("brain") and not listened(), "it was sent something although nothing was played")
            self.check("nothing played, nothing sent", silence)

            def short():
                self.play(5); self.say("剛剛那段聽起來怎樣"); self.expect(not listened(), "five seconds were sent")
                last = [r for r in self.record() if r["log_type"] == "listen"][-1]; self.expect(not last["success"] and 3 < last["parameters"]["seconds"] < 9, f"{last}")
            self.check("too short to judge: not sent, and written down as such", short)

            def hears():
                self.play(20); self.say("剛剛那段聽起來怎樣"); self.shot("listen-1-asked")
                got = self.heard("brain"); self.expect(len(listened()) == 1, f"{len(listened())} sent")
                w = listened()[0]["wav"]; self.expect(w["channels"] == 1 and 16 <= w["seconds"] <= 17.1 and w["peak"] > 0.02, f"{w}")
                self.expect(got[-2].get("op") == "listen" and got[-1]["said"] == "剛剛那段聽起來怎樣", "the words came before the sound")
                last = [r for r in self.record() if r["log_type"] == "listen"][-1]; self.expect(last["success"] and last["heard"] == "音很密、越彈越大聲" and last["parameters"]["source"] == "project", f"{last}")
                self.say("再說一次那段怎樣"); self.expect(len(listened()) == 1, "the same sound was sent again")
            self.check("it hears what was played, before the question about it, and once", hears)

            def deaf():
                (self.home / "deaf").touch(); self.play(18); self.say("這段呢"); self.expect(self.heard("brain")[-1]["said"] == "這段呢", "no ears, no talk")
                last = [r for r in self.record() if r["log_type"] == "listen"][-1]; self.expect(not last["success"] and last["error"] == "沒有耳朵", f"{last}"); (self.home / "deaf").unlink()
            self.check("a brain whose ears fail still talks, and the failure is written down", deaf)

            def does():
                self.say("鋼琴小聲 3 dB"); self.click(*self.apply); time.sleep(1); self.shot("listen-2-applied"); self.expect(volume() == -3, f"{volume()}")
                did = self.record()[-1]
                self.expect(did["log_type"] == "command" and did["success"] and did["agent"] == "brain" and did["said"] == "鋼琴小聲 3 dB" and did["heard"] and did["trace"]["id"], f"{did}")
                self.expect(did["before"] == {"tracks/1/volume_db": 0.0} and did["after"] == {"tracks/1/volume_db": -3.0}, f"{did['before']} {did['after']}")
                self.expect("check_listen.py " in did["model_version"], f"which brain: {did.get('model_version')}")
                self.say("復原"); self.expect(volume() == 0, "undo"); back = [r for r in self.record() if r["log_type"] == "undo"][-1]
                self.expect(back["parent_run_id"] == did["run_id"] and back["restored"] and back["state_after"] == did["state_before"], f"{back}")
                self.say("重做"); self.expect(volume() == -3 and [r for r in self.record() if r["log_type"] == "redo"][-1]["parent_run_id"] == did["run_id"], "redo")
            self.check("what it does is written down with both values, and so is taking it back", does)

            def fails():
                n = len(self.record()); self.say("刪掉第九軌"); self.say("幫我訂披薩"); self.say("鋼琴小聲 3 dB"); self.say("算了")
                new = [r for r in self.record()[n:] if r["log_type"] == "command"]; self.shot("listen-3-failures")
                self.expect([r["said"] for r in new] == ["刪掉第九軌", "幫我訂披薩", "鋼琴小聲 3 dB"] and not any(r["success"] for r in new) and all(r["error"] for r in new), f"{new}")
                self.expect(new[2]["check"] == "passed" and not new[2]["applied"], f"{new[2]}")
            self.check("what fails, what it declines and what was not wanted stay in the record", fails)

            def outsider():
                au.tool("set_tempo", bpm=101); last = self.record()[-1]; self.expect(last["success"] and last["after"] == {"tempo_bpm": 101.0} or "tempo_bpm" in last["after"], f"{last}")
                self.expect(last["agent"] not in ("brain", "aurora") and "heard" not in last, f"{last}")
            self.check("an AI program's change says whose it was", outsider)

            def private():
                text = (self.folder / "Operations.jsonl").read_text()
                self.expect(any(r["log_type"] == "chat" for r in self.record()), "talk is not counted"); self.expect("你好嗎" not in text and "聽起來怎樣" not in text and "wav" not in text, "talk or sound is in it")
                self.expect(len({r["run_id"] for r in self.record()}) == len(self.record()), "an id came twice")
            self.check("talk is counted without its words, and no sound is kept", private)

            def online():
                n = len(self.record()); self.app.terminate(); self.app.wait(10); time.sleep(1); self.setup("gpt", tools=True, online=True)
                for slot in self.home.rglob("recovery.json"): shutil.rmtree(slot.parent)
                au2 = self.start(); au2.tool("add_track", kind="instrument"); au2.tool("write_midi_clip", track=1, start_beat=0, length_beats=64, notes="60:0:1 64:1:1", repeat_beats=2)
                before = len(listened()); self.click(800, 440); time.sleep(3); self.play(18); self.say("剛剛那段聽起來怎樣", 3); self.shot("listen-4-stand-in")
                got = self.heard("gpt"); self.expect(got and got[-1]["said"] == "剛剛那段聽起來怎樣", "GPT did not answer"); self.expect("wav" not in json.dumps(got) and len(listened()) == before, "sound went out")
                self.expect(len(self.record()) > n, "the record began anew")
            self.check("while GPT stands in no sound is sent, and the record goes on after a restart", online)
        finally:
            self.app.terminate()
            try: self.app.wait(10)
            except subprocess.TimeoutExpired: self.app.kill(); self.failed.append("AURORA closes")
            time.sleep(2); self.check("no sound was written to a file", lambda: self.expect(not list(self.home.rglob("*.wav")), "there is one"))
            if self.a.pictures and self.record(): shutil.copy(self.folder / "Operations.jsonl", self.a.pictures)
            self.pulse.kill()
        print(f"\n{len(self.passed)} ok, {len(self.failed)} failed"); shutil.rmtree(self.home, ignore_errors=True)
        return len(self.failed)


def main():
    if "--serve" in sys.argv:
        at = sys.argv.index("--serve"); return serve(sys.argv[at + 1], sys.argv[sys.argv.index("--hello") + 1], sys.argv[at + 2])
    p = argparse.ArgumentParser()
    p.add_argument("--app", required=True, type=lambda s: Path(s).resolve()); p.add_argument("--bridge", required=True, type=lambda s: Path(s).resolve())
    p.add_argument("--display", default=":77"); p.add_argument("--pictures")
    a = p.parse_args()
    missing = [t for t in ("Xvfb", "xdotool", "xclip", "pulseaudio", "pactl") if not shutil.which(t)]
    if missing: sys.exit("needs " + ", ".join(missing))
    screen = subprocess.Popen(["Xvfb", a.display, "-screen", "0", "1600x900x24"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL); time.sleep(1)
    try: return Check(a).run()
    finally: screen.terminate(); screen.wait()


if __name__ == "__main__":
    sys.exit(main())
