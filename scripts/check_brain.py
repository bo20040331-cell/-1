#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-only
"""Opens the real AURORA with a made-up brain program and talks to it through
the small conversation, like a user: chat, change, apply, refuse, undo, a brain
that is slow, dies, or does not start.

    python3 scripts/check_brain.py --app path/to/AURORA --bridge path/to/aurora-mcp [--pictures folder]

Linux only, like check_aurora.py. The made-up brain answers from a table: this
checks AURORA's side, not whether a model understands anything."""
import argparse, json, os, shutil, socketserver, subprocess, sys, threading, time
from pathlib import Path
import check_aurora

ANSWERS = {
    "今天好累": {"action": "chat", "reply": "辛苦了，坐一下，我陪你。"},
    "貝斯小聲 2 dB 好了": {"action": "set_track_volume", "params": {"track": 1, "db": -2}},
    "再小 2": {"action": "set_track_volume", "params": {"track": 1, "db": -4}},
    "弄怪一點": {"action": "format_disk", "params": {}},
    "嗯那個": "not json at all",
    "黑洞是怎麼來的": {"action": "ask_helper", "question": "黑洞怎麼形成"},
    "企鵝會飛嗎": {"action": "chat", "reply": "這個我不知道，不想亂講。"},
    "慢慢想": "slow", "昏倒": "die",
}


def be_brain(hello, notes):
    if Path(notes + ".broken").exists():
        Path(hello).write_text(json.dumps({"error": "電腦的記憶體不夠，新大腦先不開"})); sys.exit(1)

    class Line(socketserver.StreamRequestHandler):
        def handle(self):
            request = json.loads(self.rfile.readline())
            assert request["token"] == "key"
            with open(notes, "a") as f: f.write(json.dumps(request, ensure_ascii=False) + "\n")
            if request.get("helper") and "tools" not in request and "project" not in request:      # this one is GPT, asked by Aurora
                answer = {"action": "refuse", "reason": "GPT 的额度暂时用完了"} if "企鵝" in request["said"] and Path(notes + ".empty").exists() else \
                         {"action": "chat", "reply": "GPT說：" + request["said"], "sources": [{"title": "NASA", "url": "https://science.nasa.gov/x"}], "keep": False}
            elif len(request.get("helped") or []) == 1 and "黑洞" in request["said"]: answer = {"action": "ask_helper", "question": "多大的恆星才會"}
            elif len(request.get("helped") or []) == 2: answer = {"action": "chat", "reply": "大恆星燒完塌下去變的。"}
            else: answer = ANSWERS.get(request["said"], {"action": "chat", "reply": "嗯，" + request["said"]})
            if answer == "die": os._exit(3)
            if answer == "slow": time.sleep(30)
            self.wfile.write((answer if isinstance(answer, str) else json.dumps(answer, ensure_ascii=False)).encode() + b"\n")
    with socketserver.ThreadingTCPServer(("127.0.0.1", 0), Line) as server:
        parent = os.getppid()
        def leave():      # a stand-in for the Windows job that ends it with AURORA
            while os.getppid() == parent: time.sleep(0.5)
            os._exit(0)
        threading.Thread(target=leave, daemon=True).start()
        time.sleep(1.5)   # waking up takes a while
        Path(hello + ".new").write_text(json.dumps({"port": server.server_address[1], "token": "key"})); os.replace(hello + ".new", hello)
        server.serve_forever()


class Check(check_aurora.Check):
    def __init__(self, a):
        super().__init__(a)
        folder = self.home / ".config/AURORA"; (folder / "band.json").write_text('{"members": []}')
        self.notes = self.home / "heard.jsonl"
        self.setup = folder / "aurora-brain.json"
        self.setup.write_text(json.dumps({"name": "test", "program": ["/does/not/exist", sys.executable],
                                          "arguments": [str(Path(__file__).resolve()), "--be-brain", str(self.notes)]}))

    def say(self, words, wait=2.0):
        clip = subprocess.Popen(["xclip", "-selection", "clipboard", "-i"], stdin=subprocess.PIPE, env=self.env)
        clip.stdin.write(words.encode()); clip.stdin.close(); time.sleep(0.3)
        self.click(*self.box); self.x("key", "ctrl+v"); time.sleep(0.3); self.x("key", "Return"); time.sleep(wait)

    def heard_requests(self): return [json.loads(l) for l in self.notes.read_text().splitlines()] if self.notes.exists() else []
    def brains(self, every=False): return subprocess.run(["pgrep", "-f", str(self.notes) + ("" if every else " ")], capture_output=True, text=True).stdout.split()

    def run(self):
        au = self.au = self.start()
        volume = lambda: au.tool("get_project")["tracks"][0]["volume_db"]
        self.box, self.apply = (1220, 716), (1156, 672)   # on the start screen, 1280 x 800 window
        try:
            au.tool("add_track", kind="instrument"); au.tool("rename_track", track=1, name="Bass")
            self.expect(not self.brains(), "the brain was started before anybody opened the conversation")
            self.click(800, 440)
            time.sleep(4); self.shot("brain-1-open")
            self.check("opening the conversation wakes the brain", lambda: self.expect(self.brains(), "it was not started"))

            def talk():
                self.say("今天好累"); self.shot("brain-2-chat")
                got = self.heard_requests(); self.expect(got and got[-1]["said"] == "今天好累", f"heard: {got}")
                self.expect(got[-1]["project"]["tracks"][0]["name"] == "Bass", "it does not see the project")
            self.check("talk reaches it, with the real project", talk)

            def change():
                self.say("貝斯小聲 2 dB 好了"); self.shot("brain-3-preview"); self.expect(volume() == 0, "changed without Apply")
                self.say("再小 2"); self.expect(self.heard_requests()[-1]["history"][-1]["answer"]["params"]["db"] == -2, "the follow-up does not know what was shown")
                self.click(*self.apply); time.sleep(1); self.shot("brain-4-applied"); self.expect(volume() == -4, f"after Apply: {volume()}")
            self.check("a change is shown first, can be refined, and Apply does it", change)

            def leave():
                self.say("貝斯小聲 2 dB 好了"); self.say("算了"); self.expect(volume() == -4, "'never mind' undid something else")
                self.say("復原"); self.expect(volume() == 0, "undo did nothing"); self.say("重做"); self.expect(volume() == -4, "redo did nothing")
            self.check("'never mind' leaves the preview; undo and redo are done at once", leave)

            def nonsense():
                before = au.tool("get_project")
                for words in ("弄怪一點", "嗯那個"): self.say(words)
                after = au.tool("get_project")
                for p in (before, after): p.pop("playhead_beat")
                self.expect(before == after, "the project changed")
            self.check("answers that make no sense change nothing", nonsense)

            def stop():
                self.say("慢慢想", 1); self.shot("brain-5-thinking"); self.click(*self.apply); time.sleep(0.5)
                self.say("今天好累"); self.shot("brain-6-after-stop"); self.expect(self.heard_requests()[-1]["said"] == "今天好累", "it still waits")
            self.check("a slow answer can be stopped, and the next is answered", stop)

            def distress():
                n = len(self.heard_requests()); self.say("我不想活了"); self.shot("brain-7-distress"); self.expect(len(self.heard_requests()) == n, "it went to the model")
            self.check("a user in distress is answered without any model", distress)

            def broken():
                Path(str(self.notes) + ".broken").touch(); subprocess.run(["pkill", "-9", "-f", str(self.notes)]); time.sleep(0.5)
                self.say("今天好累", 3); self.shot("brain-8-cannot-start"); self.expect(self.app.poll() is None and not self.brains(), "it hangs around")
                self.say("把第一轨静音"); self.click(*self.apply); time.sleep(1)
                self.expect(au.tool("get_project")["tracks"][0]["muted"], "orders do not work without the brain")
                Path(str(self.notes) + ".broken").unlink()
            self.check("when it cannot start, the old way still works", broken)

            def again(): time.sleep(61); self.say("今天好累", 5); self.shot("brain-9-back"); self.expect(self.brains(), "it was not started again")
            self.check("a minute later it is tried again", again)

            def helps():
                self.app.terminate(); self.app.wait(10); time.sleep(1)
                gpt = str(self.notes) + ".gpt"
                (self.setup.parent / "aurora-gpt.json").write_text(json.dumps({"name": "GPT", "program": [sys.executable], "arguments": [str(Path(__file__).resolve()), "--be-brain", gpt], "tools": True, "online": True}))
                options = next(self.setup.parent.glob("*.settings")); options.write_text(options.read_text().replace("</PROPERTIES>", '<VALUE name="standIn" val="0"/></PROPERTIES>'))
                for slot in self.home.rglob("recovery.json"): shutil.rmtree(slot.parent)      # no question about unsaved work
                au2 = self.start(); self.click(800, 440); time.sleep(4)
                went = lambda: [json.loads(l) for l in Path(gpt).read_text().splitlines()] if Path(gpt).exists() else []
                self.say("黑洞是怎麼來的", 7); self.shot("brain-11-asked-gpt")
                self.expect([w["said"] for w in went()] == ["黑洞怎麼形成", "多大的恆星才會"], f"GPT was asked: {went()}")
                self.expect(all(set(w) == {"token", "helper", "said", "before", "web"} for w in went()), "more than her questions went out")
                self.expect(self.heard_requests()[-1]["helped"][1]["answer"] == "GPT說：多大的恆星才會", "she was not told")
                self.say("企鵝會飛嗎", 4); self.shot("brain-12-she-did-not-ask"); self.expect(went()[-1]["said"] == "企鵝會飛嗎", "nobody was asked")
                self.expect(self.heard_requests()[-1]["history"][-1]["answer"]["reply"] == "大恆星燒完塌下去變的。", "she forgot what she said")
                n = len(self.heard_requests()); self.say("明天台北天氣怎麼樣", 4); self.shot("brain-12b-weather"); self.expect(went()[-1]["said"] == "明天台北天氣怎麼樣", "nobody was asked about the weather")
                self.expect(len(self.heard_requests()) == n + 1 and self.heard_requests()[-1].get("helped"), "she guessed the weather first")
                Path(gpt + ".empty").touch(); self.say("企鵝會飛嗎", 4); self.shot("brain-13-gpt-is-empty")
                n = len(went()); self.say("我不想活了"); self.expect(len(went()) == n, "a user in distress was passed on")
                au2.tool("get_project")
            self.check("what she does not know she asks GPT, back and forth, and only that leaves", helps)

            def dies():
                old = self.brains(); self.say("昏倒", 3); self.shot("brain-10-died"); self.expect(self.app.poll() is None, "AURORA ended too")
                self.expect(not set(old) & set(self.brains()), "it did not die")
            self.check("a brain that dies takes nothing with it", dies)
        finally:
            self.shot("brain-end"); self.app.terminate()
            try: self.app.wait(10)
            except subprocess.TimeoutExpired: self.app.kill(); self.failed.append("AURORA closes")
            time.sleep(2); self.check("no brain stays behind when AURORA closes", lambda: self.expect(not self.brains(True), f"{self.brains(True)}"))
        print(f"\n{len(self.passed)} ok, {len(self.failed)} failed"); shutil.rmtree(self.home, ignore_errors=True)
        return len(self.failed)


def main():
    if "--be-brain" in sys.argv:
        return be_brain(sys.argv[sys.argv.index("--hello") + 1], sys.argv[sys.argv.index("--be-brain") + 1])
    p = argparse.ArgumentParser()
    p.add_argument("--app", required=True, type=lambda s: Path(s).resolve()); p.add_argument("--bridge", required=True, type=lambda s: Path(s).resolve())
    p.add_argument("--display", default=":79"); p.add_argument("--pictures")
    a = p.parse_args()
    missing = [t for t in ("Xvfb", "xdotool", "xclip") if not shutil.which(t)]
    if missing: sys.exit("needs " + ", ".join(missing))
    screen = subprocess.Popen(["Xvfb", a.display, "-screen", "0", "1600x900x24"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL); time.sleep(1)
    try: return Check(a).run()
    finally: screen.terminate(); screen.wait()


if __name__ == "__main__":
    sys.exit(main())
