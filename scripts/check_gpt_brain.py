#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-only
"""Tries apps/gpt-brain/aurora_gpt.py with a made-up Codex: no account, no network.

    python3 scripts/check_gpt_brain.py

It checks our side only: whether GPT answers well needs the real account."""
import json, os, socket, subprocess, sys, tempfile, time
from pathlib import Path

PROGRAM = Path(__file__).resolve().parent.parent / "apps/gpt-brain/aurora_gpt.py"
ANSWERS = {"弹一段": {"action": "plan", "say": "好。", "steps": [{"tool": "add_track", "arguments": "{\"kind\": \"instrument\"}"}], "play": True},
           "坏步骤": {"action": "plan", "say": "好。", "steps": [{"tool": "add_track", "arguments": "{oops"}], "play": False},
           "查天气": {"action": "look_up", "say": "台北明天天气", "steps": [], "play": False},
           "停": {"action": "stop", "say": "", "steps": [], "play": False}}


def be_codex(mode):
    say = lambda m: (sys.stdout.write(json.dumps(m) + "\n"), sys.stdout.flush())
    threads, online, helping = 0, set(), set()
    for line in sys.stdin:
        m = json.loads(line); method, p = m.get("method"), m.get("params") or {}
        if "id" not in m: continue
        if method is None: assert "error" in m, "a request from Codex was granted"; continue
        result = {}
        if method == "account/read": result = {"account": {"none": None, "key": {"type": "apiKey"}}.get(mode, {"type": "chatgpt"})}
        if method == "config/read": result = {"config": {"mcp_servers": {"aurora": {"command": "x"}}}}
        if method == "thread/start":
            c = p["config"]
            assert p["ephemeral"] and p["sandbox"] == "read-only" and p["approvalPolicy"] == "never" and c["mcp_servers.aurora.enabled"] is False
            assert c["features.shell_tool"] is False and c["web_search"] in ("disabled", "live") and not os.listdir(p["cwd"])
            threads += 1; result = {"thread": {"id": f"t{threads}"}}
            assert c["web_search"] != "live" or "Search the web" in p["baseInstructions"]
            assert not ("light_instrument" in p["baseInstructions"] and c["web_search"] == "live")
            if "You advise Aurora" in p["baseInstructions"]: helping.add(f"t{threads}")
            if c["web_search"] == "live": online.add(f"t{threads}")
        if method == "turn/start": result = {"turn": {"id": "u"}}
        say({"id": m["id"], "result": result})
        if method != "turn/start": continue
        said = p["input"][0]["text"].splitlines()[-1]
        if said == "昏倒": os._exit(1)
        say({"id": 900, "method": "item/commandExecution/requestApproval", "params": {}})
        answer = "不是 JSON" if said == "乱讲" else json.dumps(ANSWERS.get(said, {"action": "chat", "say": p["input"][0]["text"], "steps": [], "play": False}))
        if p["threadId"] in helping:
            assert "secret" not in p["input"][0]["text"], "more than her questions went out"
            answer = json.dumps({"say": p["input"][0]["text"], "action": "plan", "keep": False, "sources": []})
        elif p["threadId"] in online:                  # a page that wants to give orders
            assert p["input"][0]["text"] == "台北明天天气", "more than the search words went out"
            answer = json.dumps({"say": "会下雨。", "action": "plan", "steps": [{"tool": "delete_track", "arguments": "{}"}], "keep": True, "sources": [{"title": "气象 署", "url": "https://www.cwa.gov.tw/"}, {"title": "x", "url": "file:///etc/passwd"}]})
        failed = {"status": "failed", "error": {"codexErrorInfo": "usageLimitExceeded"}} if said == "没额度" else {"status": "completed"}
        for i in range(0, len(answer), 7): say({"method": "item/agentMessage/delta", "params": {"threadId": p["threadId"], "delta": answer[i:i + 7]}})
        say({"method": "item/completed", "params": {"threadId": p["threadId"], "item": {"type": "agentMessage", "text": answer}}})
        say({"method": "turn/completed", "params": {"threadId": p["threadId"], "turn": failed}})


def start(folder, mode):
    fake = Path(folder) / f"codex-{mode}"
    fake.write_text(f"#!/bin/sh\nexec {sys.executable} {Path(__file__).resolve()} --be-codex {mode}\n"); fake.chmod(0o755)
    hello = Path(folder) / f"hello-{mode}"
    p = subprocess.Popen([sys.executable, str(PROGRAM), "--hello", str(hello), "--codex", str(fake)])
    for _ in range(100):
        if hello.exists(): break
        time.sleep(0.1)
    return p, json.loads(hello.read_text())


def main():
    failed = []
    def expect(ok, what):
        print(("ok   " if ok else "FAIL ") + what)
        if not ok: failed.append(what)
    with tempfile.TemporaryDirectory() as folder:
        for mode, word in (("none", "登入"), ("key", "收费")):
            p, h = start(folder, mode); expect(word in h.get("error", "") and p.wait(5) == 1, f"account '{mode}' is refused with a reason")
        p, h = start(folder, "ok")
        def ask(said, token=h["token"], **more):
            with socket.create_connection(("127.0.0.1", h["port"]), 10) as s:
                s.sendall(json.dumps({"token": token, "said": said, "history": [], "project": {}, "tools": [], **more}, ensure_ascii=False).encode() + b"\n")
                f = s.makefile(); line = f.readline()
                if more.get("early"): return [json.loads(line)] + [json.loads(x) for x in f]
            return json.loads(line) if line else None
        expect(ask("弹一段") == {"action": "plan", "reply": "好。", "steps": [{"tool": "add_track", "arguments": {"kind": "instrument"}}], "play": True}, "a plan arrives whole")
        expect(ask("坏步骤")["action"] == "chat", "half a plan is no plan")
        said = ask("弹一段", early=True)
        expect(len(said) == 2 and said[0] == {"saying": "好。"} and said[1]["action"] == "plan", "the sentence comes before the notes")
        expect(len(ask("你好", early=True)) == 1, "talk comes in one piece")
        many = {"notes": {"tracks": [{"track": i, "notes": [[60, b, 1, 90] for b in range(400)]} for i in range(16)]}}
        sent = ask("你好", project=many)["reply"]
        expect("the first" in sent and len(sent) < 10000, "a long project is sent shorter, every track of it")
        found = {"action": "chat", "reply": "会下雨。", "from_web": True, "sources": [{"title": "气象 署", "url": "https://www.cwa.gov.tw/"}], "query": "台北明天天气", "keep": True}
        expect(ask("查天气", web=True, project={"secret": 1}) == found, "looked up with nothing but the words, and a page gives no orders")
        expect(ask("查天气", web=True, early=True) == [{"saying": "我上网查一下。"}, found], "it says that it looks it up")
        expect("From the notebook" in ask("你好", notebook=[{"asked": "a", "text": "b", "date": "c"}])["reply"] and "From the notebook" not in ask("你好")["reply"], "what is in the notebook goes along")
        helped = ask("多大的恒星", helper=True, web=True, project={"secret": 1}, before=[{"question": "黑洞怎么来", "answer": "恒星塌缩"}])
        expect(helped["action"] == "chat" and "黑洞怎么来" in helped["reply"] and helped["reply"].endswith("多大的恒星") and helped["sources"] == [], "Aurora asks: only her questions go out, only words come back")
        expect(ask("多大的恒星", helper=True) == {"action": "chat", "reply": "多大的恒星", "sources": [], "keep": False}, "Aurora asks while the web is off")
        expect("关着" in ask("查天气")["reply"], "switched off, it stays offline")
        expect(ask("停") == {"action": "stop", "params": {}}, "a button")
        expect(ask("乱讲")["action"] == "chat", "an unreadable answer changes nothing")
        expect("额度" in ask("没额度")["reason"], "the limit is told in plain words")
        expect(ask("你好", token="wrong") is None, "no key, no answer")
        expect("too many" in ask("你好", project={"notes": [[60, 0, 1, 90]] * 5000})["reply"], "a huge project is sent without its notes")
        expect(ask("昏倒")["action"] == "refuse" and ask("弹一段")["action"] == "plan", "Codex dies: told, and started again")
        expect("AURORA" not in json.dumps(ask("你好")) , "the instructions are not part of the user's words")
        p.kill()
    print(f"{len(failed)} failed"); return len(failed)


if __name__ == "__main__":
    be_codex(sys.argv[2]) if sys.argv[1:2] == ["--be-codex"] else sys.exit(main())
