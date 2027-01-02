#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-only
"""Talks to the real AURORA through a made-up microphone and listens to its
loudspeaker: click a planet, speak, hear the answer, say yes, and break it.

    python3 scripts/check_voice.py --app path/to/AURORA --bridge path/to/aurora-mcp [--pictures folder]

Linux only; needs PulseAudio besides what check_aurora.py needs. The brain and the
ears are made up (they answer from a list): this checks AURORA's side, not whether
anything understands speech, nor Windows, a real microphone or a real voice."""
import argparse, base64, io, json, math, os, random, shutil, socketserver, struct, subprocess, sys, threading, time, wave
from pathlib import Path
import check_aurora

PART = [{"tool": "add_track", "arguments": {"kind": "instrument"}}, {"tool": "rename_track", "arguments": {"track": 1, "name": "钢琴"}},
        {"tool": "write_midi_clip", "arguments": {"track": 1, "start_beat": 4, "length_beats": 64, "notes": "60:0:4 64:0:4 67:0:4", "name": "和弦"}}]
ANSWERS = {"第五拍開始來一段鋼琴，C 和弦": {"action": "plan", "reply": "好，第五拍进来。", "steps": PART, "play": True},
           "明天台北天气": {"action": "chat", "reply": "明天台北会下雨，十八到二十二度。", "from_web": True, "sources": [{"title": "气象署", "url": "https://www.cwa.gov.tw/V8/"}, {"title": "x", "url": "file:///etc/passwd"}]},
           "富士山多高": {"action": "chat", "reply": "三千七百七十六公尺。", "from_web": True, "keep": True, "query": "富士山有多高", "sources": [{"title": "x", "url": "https://www.example.org/fuji"}]},
           "坏掉": {"action": "refuse", "reason": "GPT 的额度暂时用完了，过一阵子再试。"}}


def tone(seconds, hz=300, loud=0.25, rate=16000):
    s = [loud * math.sin(2 * math.pi * hz * i / rate) for i in range(int(seconds * rate))]
    out = io.BytesIO()
    with wave.open(out, "wb") as w: w.setnchannels(1); w.setsampwidth(2); w.setframerate(rate); w.writeframes(struct.pack(f"<{len(s)}h", *(int(v * 32767) for v in s)))
    return out.getvalue()


def serve(kind, hello, folder):
    folder = Path(folder)

    class Line(socketserver.StreamRequestHandler):
        def handle(self):
            request = json.loads(self.rfile.readline()); assert request.pop("token") == "key"
            if request.get("op") == "hear":
                with wave.open(io.BytesIO(base64.b64decode(request["wav"]))) as w:
                    data = w.readframes(w.getnframes()); n = len(data) // 2
                    request["wav"] = {"rate": w.getframerate(), "seconds": n / w.getframerate(), "peak": max(map(abs, struct.unpack(f"<{n}h", data))) / 32768}
            with open(folder / f"{kind}.jsonl", "a") as f: f.write(json.dumps(request, ensure_ascii=False) + "\n")
            if kind == "gpt" and request["said"] == "慢慢写":      # the sentence first, the notes later
                assert request["early"] is True
                self.wfile.write(json.dumps({"saying": "好，我来写一段。"}, ensure_ascii=False).encode() + b"\n"); time.sleep(4)
                answer = {"action": "plan", "reply": "好，我来写一段。", "steps": PART, "play": False}
            elif kind == "gpt": answer = ANSWERS.get(request["said"], {"action": "chat", "reply": "嗯，" + request["said"]})
            elif request["op"] == "speak": answer = {"wav": base64.b64encode(tone(0.8, 500)).decode()}
            else:
                said = (folder / "say.txt").read_text()
                if said == "昏倒": os._exit(3)
                answer = {"said": said}
            self.wfile.write(json.dumps(answer, ensure_ascii=False).encode() + b"\n")
    with socketserver.ThreadingTCPServer(("127.0.0.1", 0), Line) as server:
        parent = os.getppid()
        def leave():
            while os.getppid() == parent: time.sleep(0.5)
            os._exit(0)
        threading.Thread(target=leave, daemon=True).start()
        Path(hello + ".new").write_text(json.dumps({"port": server.server_address[1], "token": "key"})); os.replace(hello + ".new", hello)
        server.serve_forever()


class Check(check_aurora.Check):
    def __init__(self, a):
        super().__init__(a)
        folder = self.home / ".config/AURORA"; (folder / "band.json").write_text('{"members": []}')
        settings = folder / "Assistant.settings"; settings.write_text(settings.read_text().replace('name="mcpActsUnasked" val="1"', 'name="mcpActsUnasked" val="0"'))
        for kind, name, more in (("gpt", "aurora-gpt.json", {"tools": True, "online": True}), ("ears", "aurora-voice.json", {})):
            (folder / name).write_text(json.dumps({"name": kind, "program": sys.executable, "arguments": [str(Path(__file__).resolve()), "--serve", kind, str(self.home)], **more}))
        (self.home / ".asoundrc").write_text("pcm.!default pulse\nctl.!default pulse\n")
        self.env["XDG_RUNTIME_DIR"] = str(self.home / "run"); (self.home / "run").mkdir(mode=0o700)
        self.env.pop("PULSE_SERVER", None)
        self.pulse = subprocess.Popen(["pulseaudio", "-n", "--exit-idle-time=-1", "--disallow-exit", "-L", "module-native-protocol-unix", "-L", "module-null-sink sink_name=speaker", "-L", "module-null-sink sink_name=air",
                                       "-L", "module-always-sink"], env=self.env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        time.sleep(2)
        for c in (["set-default-source", "air.monitor"], ["set-default-sink", "speaker"]): subprocess.run(["pactl", *c], env=self.env, check=True)

    def heard(self, kind): f = self.home / f"{kind}.jsonl"; return [json.loads(l) for l in f.read_text().splitlines()] if f.exists() else []
    def running(self, kind): return subprocess.run(["pgrep", "-f", "--", f"--serve {kind} {self.home}"], capture_output=True, text=True).stdout.split()

    def speak(self, words, wait=5.0, seconds=1.2):
        """Says something into the air; the made-up ears know what it was."""
        (self.home / "say.txt").write_text(words)
        subprocess.run(["paplay", "--device=air", "/dev/stdin"], input=tone(seconds), env=self.env, check=True)
        time.sleep(wait)

    def loudest(self, seconds):
        """What came out of the loudspeaker meanwhile."""
        p = subprocess.Popen(["parec", "-d", "speaker.monitor", "--format=s16le", "--channels=1", "--rate=16000", "--latency-msec=50"], env=self.env, stdout=subprocess.PIPE)
        timer = threading.Timer(seconds, p.terminate); timer.start(); data = p.stdout.read(); p.wait()
        n = len(data) // 2; return max(map(abs, struct.unpack(f"<{n}h", data[:2 * n])), default=0) / 32768

    def run(self):
        au = self.au = self.start()
        notes = lambda: au.tool("get_project")["midi_clips"]
        try:
            self.click(800, 440); time.sleep(1.5); self.shot("voice-1-home")
            self.check("the conversation opens without a microphone", lambda: self.expect(not self.running("ears"), "it listens before being asked"))
            self.click(*self.mic); time.sleep(4); self.shot("voice-2-listening")
            self.check("the button wakes the ears", lambda: self.expect(self.running("ears"), "not started"))

            def talk():
                (self.home / "say.txt").write_text("今天好累")
                spoken = []; t = threading.Thread(target=lambda: spoken.append(self.loudest(6))); t.start(); time.sleep(0.5)
                self.speak("今天好累", 5); t.join(); self.shot("voice-3-answered")
                ear = self.heard("ears"); self.expect(ear and ear[0]["op"] == "hear", f"{ear}")
                self.expect(ear[0]["wav"]["rate"] == 16000 and 1.0 < ear[0]["wav"]["seconds"] < 4 and ear[0]["wav"]["peak"] > 0.1, f"{ear[0]['wav']}")
                self.expect(self.heard("gpt")[-1]["said"] == "今天好累", "the words did not arrive")
                self.expect(ear[-1] == {"op": "speak", "text": "嗯，今天好累"}, f"read aloud: {ear[-1]}")
                self.expect(spoken[0] > 0.1, f"nothing came out of the loudspeaker: {spoken[0]}")
                self.expect("wav" not in json.dumps(self.heard("gpt")), "sound went to the brain")
            self.check("spoken words go there and an answer comes back aloud", talk)

            def part():
                self.speak("第五拍開始來一段鋼琴，C 和弦", 6); self.shot("voice-4-proposal")
                self.expect(not notes(), "it changed something before 'yes'")
                got = self.heard("gpt")[-1]; self.expect(got["to"] == "Aurora" and any(t["name"] == "write_midi_clip" for t in got["tools"]), "no tools")
                self.speak("好", 1.5); self.shot("voice-5-done")
                clips = notes(); self.expect(len(clips) == 1 and clips[0]["start_beat"] == 4 and clips[0]["length_beats"] == 64, f"{clips}")
                self.expect(au.tool("get_project")["playing"], "it was to be heard at once")
            self.check("a wish becomes a part at the right beat after 'yes', and plays", part)

            def music():
                n = len(self.heard("ears")); self.speak("音乐", 3); self.expect(not [e for e in self.heard("ears")[n:] if e["op"] == "hear"], "it takes the music for words")
                self.click(*self.mic); time.sleep(1); self.expect(not au.tool("get_project")["playing"], "the button does not stop the music"); self.speak("復原", 4); self.expect(not notes(), "undo by voice")
            self.check("it does not listen while music plays, and goes on afterwards", music)

            def distress():
                n = len(self.heard("gpt")); self.speak("我不想活了", 5); self.shot("voice-6-distress"); self.expect(len(self.heard("gpt")) == n, "it went to GPT")
            self.check("a user in distress is answered without any model", distress)

            def limit(): self.speak("坏掉", 5); self.shot("voice-7-limit"); self.expect("额度" in self.heard("ears")[-1].get("text", ""), "the reason is not told")
            self.check("GPT's limit is told, and nobody else is woken", limit)

            def die():
                self.speak("昏倒", 3); self.shot("voice-8-ears-died"); self.expect(self.app.poll() is None, "AURORA ended")
                self.click(*self.mic); time.sleep(4); self.speak("今天好累", 5); self.expect(self.heard("gpt")[-1]["said"] == "今天好累" and self.running("ears"), "it does not come back")
            self.check("ears that die come back with the next press", die)

            def studio():
                self.click(*self.close); self.click(855, 805); time.sleep(1); self.shot("voice-9-studio")
                self.click(800, 420); time.sleep(4); self.shot("voice-10-studio-listening")
                self.speak("一起弹吧", 5); self.shot("voice-11-studio-answered"); self.expect(self.heard("gpt")[-1]["said"] == "一起弹吧", "the planet does not listen")
                self.click(1382, 104); time.sleep(1); self.shot("voice-12-after-studio"); self.click(800, 440); time.sleep(1)
                self.click(*self.mic); time.sleep(4)
            self.check("a click on a planet in the studio starts talking", studio)

            def everybody():
                self.click(*self.close); self.click(855, 805); time.sleep(1); self.click(800, 420); time.sleep(4)
                def tell(words, wait):
                    clip = subprocess.Popen(["xclip", "-selection", "clipboard", "-i"], stdin=subprocess.PIPE, env=self.env)
                    clip.stdin.write(words.encode()); clip.stdin.close(); time.sleep(0.3)
                    self.click(*self.field); self.x("key", "ctrl+v"); time.sleep(0.3); self.x("key", "Return"); time.sleep(wait)
                tell("大家好吗，今天弹蓝调", 2); self.shot("voice-14-everybody")
                self.expect(self.heard("gpt")[-1]["said"] == "大家好吗，今天弹蓝调" and self.heard("gpt")[-1]["to"] == "Aurora", "nobody answers in the studio")
                self.speak("明天台北天气", 5); self.shot("voice-14b-looked-up")
                self.expect(self.heard("gpt")[-1]["web"] is True, "it may not look things up")
                self.expect([l["text"] for l in self.heard("ears") if l.get("op") == "speak"][-1] == "明天台北会下雨，十八到二十二度。", f"read aloud: {[l.get('text') for l in self.heard('ears')][-4:]}")
                book = lambda: [json.loads(f.read_text())["notes"] for f in (self.home / ".config").rglob("Notebook.json")]
                self.expect(not book(), "the weather was written down")
                tell("富士山多高", 2); self.shot("voice-14c-noted"); self.expect([n["asked"] for n in book()[0]] == ["富士山有多高"], f"notebook: {book()}")
                tell("富士山高不高", 2); self.expect([n["text"] for n in self.heard("gpt")[-1]["notebook"]] == ["三千七百七十六公尺。"], "it does not look into the notebook")
                tell("慢慢写", 2); self.shot("voice-15-first-sentence"); time.sleep(4); self.shot("voice-16-proposal")
                self.expect(not notes(), "it changed something before 'yes'")
                n = len(self.heard("gpt")); tell("我不想活了", 2); self.shot("voice-17-distress-there"); self.expect(len(self.heard("gpt")) == n, "it went to GPT")
                self.click(1382, 104); time.sleep(1); self.click(800, 440); time.sleep(1); self.click(*self.mic); time.sleep(4)
            self.check("what is said to everybody in the studio is answered, the first sentence at once", everybody)

            def close():
                self.click(*self.close); time.sleep(0.5); self.shot("voice-13-closed")
                n = len(self.heard("ears")); self.speak("偷听", 3); self.expect(len(self.heard("ears")) == n, "it listens although the conversation is closed")
                sources = subprocess.run(["pactl", "list", "short", "source-outputs"], env=self.env, capture_output=True, text=True).stdout
                self.sources = sources
                time.sleep(62); self.expect(not self.running("ears"), "the ears keep their memory for ever")
            self.check("closing ends the listening, and a minute later the program", close)
        finally:
            self.app.terminate()
            try: self.app.wait(10)
            except subprocess.TimeoutExpired: self.app.kill(); self.failed.append("AURORA closes")
            time.sleep(2); self.check("nothing stays behind", lambda: self.expect(not self.running("ears") and not self.running("gpt"), "a program is left"))
            self.check("no sound was written to a file", lambda: self.expect(not list(self.home.rglob("*.wav")), "there is one"))
            self.pulse.kill()
        print(f"\n{len(self.passed)} ok, {len(self.failed)} failed"); shutil.rmtree(self.home, ignore_errors=True)
        return len(self.failed)

    mic, close = (1314, 716), (1398, 430)   # on the start screen
    field = (1180, 762)                      # in the improvisation studio


def main():
    if "--serve" in sys.argv:
        at = sys.argv.index("--serve"); return serve(sys.argv[at + 1], sys.argv[sys.argv.index("--hello") + 1], sys.argv[at + 2])
    p = argparse.ArgumentParser()
    p.add_argument("--app", required=True, type=lambda s: Path(s).resolve()); p.add_argument("--bridge", required=True, type=lambda s: Path(s).resolve())
    p.add_argument("--display", default=":78"); p.add_argument("--pictures")
    a = p.parse_args()
    missing = [t for t in ("Xvfb", "xdotool", "pulseaudio", "pactl", "paplay", "parec") if not shutil.which(t)]
    if missing: sys.exit("needs " + ", ".join(missing))
    screen = subprocess.Popen(["Xvfb", a.display, "-screen", "0", "1600x900x24"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL); time.sleep(1)
    try: return Check(a).run()
    finally: screen.terminate(); screen.wait()


if __name__ == "__main__":
    sys.exit(main())
