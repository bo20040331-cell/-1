# Codex 任務：M6f 助手裡的「問怎麼做」聊天

先用 Graphify 了解程式碼（pip install graphifyy，在 repo 根目錄 graphify update .，再用 graphify callers/explain/path 查 AssistantPanel、AppController::previewAiRequest、RuleBasedIntentParser、LocalLlmPlanner、CloudModelClient），之後才讀檔。遵守 AGENTS.md。這台電腦不能編譯，請特別小心寫對 C++（JUCE 8、C++20），並寫好 Catch2 測試。

## 目標
使用者在 AI Studio 的助手面板可以「問問題」（例如「怎麼錄音？」「怎麼把鼓變小聲？」），助手用淺白中文回答怎麼做；原本的「下指令 → 看步驟 → Apply」照舊。

## 要做的
1. 面板改成聊天紀錄樣式（使用者訊息、助手回答、步驟預覽都留在紀錄裡，可捲動）。
2. 判斷是「問題」還是「指令」：規則判斷（問號、怎麼/如何/為什麼/what/how 等）；判斷不了就先當指令試，失敗再當問題。
3. 規則模式（免費、離線）：內建說明主題（core/agent 純 C++ 資料，如錄音、匯入、MIDI、混音、效果器、匯出、存檔/復原、MCP、本機/雲端模型），用關鍵字比對回答；沒對到就說找不到並列出可問的主題。
4. 本機模型／雲端模型：若已啟用，把說明主題 + 專案摘要（軌道名稱、數量、速度、調性，不送音訊）給模型自由回答；雲端請求計入每月上限（CloudUsageLedger）。
5. 回答裡若能直接做，附一個按鈕，按下等同送出對應指令 → 走原本的預覽/Apply（不可直接改專案）。
6. 測試：問題/指令判斷、主題比對、按鈕產生的指令經 CommandBus 可 Undo、雲端計次；smoke 加一段問答。
7. 文件：docs/AI_AGENT.md（加 M6f 列）、docs/ROADMAP.md。

## 交付
commit 在 codex/m6f-ask-how，完成後 git format-patch origin/main --stdout 存到 C:\Users\admin\Desktop\機掰\aurora-review\m6\codex-M6f.patch。
