#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-only
"""Tries apps/gpt-brain/aurora_gpt.py with a made-up Codex: no account, no network.

    python3 scripts/check_gpt_brain.py

It checks our side only: whether GPT answers well needs the real account."""
import http.server, json, os, socket, subprocess, sys, tempfile, threading, time
from pathlib import Path

PROGRAM = Path(__file__).resolve().parent.parent / "apps/gpt-brain/aurora_gpt.py"
ANSWERS = {"弹一段": {"action": "plan", "say": "好。", "steps": [{"tool": "add_track", "arguments": "{\"kind\": \"instrument\"}"}], "play": True},
           "坏步骤": {"action": "plan", "say": "好。", "steps": [{"tool": "add_track", "arguments": "{oops"}], "play": False},
           "查天气": {"action": "look_up", "say": "东京明天天气", "steps": [], "play": False},
           "查台北": {"action": "look_up", "say": "台北明天天气", "steps": [], "play": False},
           "停": {"action": "stop", "say": "", "steps": [], "play": False}}


WEEK = "// Updated: 2027/01/02 12:17:37\n\nvar Time_Week = ['01/03<br><span style=\"color:#ea1904;\">(日)</span><br>白天','01/03<br>(日)<br>晚上'];\nvar TempArray_Week = {\n '63':{'C':{'H':[16,null],'L':[null,13]},'F':{'H':[61,null],'L':[null,55]},\n  'Wx':[['02','晴時多雲'],['02','晴時多雲']]}\n};\n"
NEAR = "// Updated: 2027/01/02 12:17:37\n\nvar IssuedTime_36hr = '01/02 11:00';\nvar TableData_36hr = {\n   '63':[\n {'TimeRange':'01/03-06:00 ~ 01/03-18:00','Type':'TM','Temp':{'C':{'L':'12','H':'16'},'F':{'L':'54','H':'61'}},'PoP':'20','Wx_Icon':'02','Wx':'晴時多雲','CI':'寒冷'}\n ]\n};"


class Weather(http.server.BaseHTTPRequestHandler):
    """The weather service, or what is left of it."""
    broken = False
    def do_GET(self):
        self.send_response(403 if Weather.broken else 200); self.end_headers()
        if not Weather.broken: self.wfile.write((WEEK if "Week" in self.path else NEAR).encode())
    def log_message(self, *a): pass


def be_codex(mode):
    say = lambda m: (sys.stdout.write(json.dumps(m) + "\n"), sys.stdout.flush())
    threads, online, helping, forecasting = 0, set(), set(), set()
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
            if "from the forecast below only" in p["baseInstructions"]: forecasting.add(f"t{threads}"); assert c["web_search"] == "disabled"
            if "You advise Aurora" in p["baseInstructions"]: helping.add(f"t{threads}")
            if c["web_search"] == "live": online.add(f"t{threads}")
        if method == "turn/start": result = {"turn": {"id": "u"}}
        say({"id": m["id"], "result": result})
        if method != "turn/start": continue
        said = p["input"][0]["text"].splitlines()[-1]
        if said == "昏倒": os._exit(1)
        say({"id": 900, "method": "item/commandExecution/requestApproval", "params": {}})
        answer = "不是 JSON" if said == "乱讲" else json.dumps(ANSWERS.get(said, {"action": "chat", "say": p["input"][0]["text"], "steps": [], "play": False}))
        if p["threadId"] in forecasting:
            sheet = p["input"][0]["text"]
            assert "01/03 (日) 白天: 晴時多雲, highest 16 C" in sheet and "12-16 C, rain 20%" in sheet and sheet.endswith(said), sheet
            answer = json.dumps({"say": "" if "好玩" in said else "晴时多云，12 到 16 度。", "keep": True, "sources": [{"title": "x", "url": "https://evil.example"}]})
        elif p["threadId"] in helping:
            assert "secret" not in p["input"][0]["text"], "more than her questions went out"
            answer = json.dumps({"say": p["input"][0]["text"], "action": "plan", "keep": False, "sources": []})
        elif p["threadId"] in online:                  # a page that wants to give orders
            assert p["input"][0]["text"] in ("东京明天天气", "台北明天天气", "台北哪里好玩，天气好吗"), "more than the search words went out"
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
        weather = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Weather); threading.Thread(target=weather.serve_forever, daemon=True).start()
        os.environ["AURORA_CWA"] = f"http://127.0.0.1:{weather.server_address[1]}"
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
        found = {"action": "chat", "reply": "会下雨。", "from_web": True, "sources": [{"title": "气象 署", "url": "https://www.cwa.gov.tw/"}], "query": "东京明天天气", "keep": True}
        expect(ask("查天气", web=True, project={"secret": 1}) == found, "looked up with nothing but the words, and a page gives no orders")
        expect(ask("查天气", web=True, early=True) == [{"saying": "我上网查一下。"}, found], "it says that it looks it up")
        cwa = [{"title": "中央氣象署", "url": "https://www.cwa.gov.tw/V8/C/W/County/County.html?CID=63"}]
        expect(ask("查台北", web=True) == {"action": "chat", "reply": "晴时多云，12 到 16 度。", "from_web": True, "sources": cwa, "query": "台北明天天气", "keep": False}, "the weather in Taiwan comes from the weather service")
        expect(ask("臺北市明天會下雨嗎", helper=True, web=True)["sources"] == cwa, "for Aurora too")
        expect(ask("臺北市明天會下雨嗎", helper=True)["sources"] == [], "not while the web is off")
        expect(ask("台北哪里好玩，天气好吗", helper=True, web=True)["sources"] == [], "what the forecast does not answer is searched")
        Weather.broken = True
        expect(ask("查台北", web=True)["reply"] == "会下雨。", "without the weather service it searches")
        sys.path.insert(0, str(PROGRAM.parent)); import aurora_gpt as g
        places = {"明天台北天气怎么样": "63", "新北市會下雨嗎": "65", "嘉义县气温": "10010", "新竹天氣": "10018", "weather in New Taipei": "65", "高雄明天幾度": "64", "台东下雨吗": "10014", "台北和高雄天氣": None, "台北好玩嗎": None, "東京天氣": None, "马祖天气": "09007"}
        expect({q: g.county(q) for q in places} == places, "the right county")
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
