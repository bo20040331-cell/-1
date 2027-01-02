# AI 助手（M6）

AURORA 的 AI 助手讓使用者用一句話操作 DAW，例如「把第二軌靜音，然後把速度設為 90」。
它遵守 AGENTS.md §3／§6：AI 不直接改音訊、不執行任意程式碼；**每個修改都是既有的 Command**，
經 CommandBus 驗證與執行，使用者**同意後才執行**，整組修改是**一個 Undo 步驟**。

## 分塊

| 塊 | 內容 | 狀態 |
|---|---|---|
| M3d | 新增 `set_instrument` 工具，支援七種內建樂器與 Undo／Redo | 本地實作完成；待 CI 編譯與測試 |
| M6a | 助手核心（`core/agent`）、離線規則解析、操作專案的工具（`core/agent/daw`） | 完成，已合併（PR #12） |
| M6b | AI Studio 的助手面板（`AssistantPanel`，放在 M5 的 AIStudioView 分析面板下方）：輸入一句話 → 看步驟 → Apply／Cancel → Undo AI change | 完成，已合併（PR #26） |
| M6c | MCP 伺服器（標準 MCP，stdio）：任何支援 MCP 的用戶端（Claude Desktop、OpenCode 等，可接免費模型）都能用同一套工具操作 AURORA；修改仍需使用者在 AURORA 裡按 Apply | 完成，已合併（PR #27） |
| M6d | 本機小模型：規則聽不懂時，交給本機的小型語言模型產生 Plan（離線、免費；模型授權須與 AGPLv3 相容） | 完成，已合併（PR #28） |
| M6e | 雲端模型：仍然太複雜時，用使用者自己的 API key 送到雲端（只送指令與必要的軌道資訊，不送音訊），可設每月上限 | 進行中（PR 審查中） |
| 之後 | M4（混音器、效果器）合併後註冊 `set_track_volume`、`add_effect` 等工具；M5 合併後註冊唯讀的 BPM／Key 分析工具 | 未開始 |

**三層理解（省錢）**：一句話先給免費的內建規則（M6a）；聽不懂才交給本機小模型（M6d）；還是不行才用雲端（M6e）。
三層產生的都是同一種 `Plan`，之後的檢查、預覽、同意、Undo 完全相同。

AI 模型不在 M6a：規則解析器先讓助手離線可用；之後的模型或 MCP 用戶端只要產生同樣的 `Plan`（JSON）即可。
Model Manager、ONNX、背景工作佇列屬於 M5（`core/analysis`），M6 不重複實作。

## 模組

```
aurora_agent (core/agent)          純 C++20＋nlohmann/json，不依賴 JUCE／Tracktion
├── ToolRegistry.h                 Tool／ToolSpec／ToolParameter、ToolRegistry
├── Plan.h                         PlanStep、Plan（toJson／fromJson）
├── Agent.h                        PendingChange、ExecutionReport、Agent
└── RuleBasedIntentParser.h        一句話 → Plan（中文／英文）

│                                  McpServer.h（M6c）：MCP 的 JSON-RPC 處理（與傳輸方式無關）

aurora_agent_daw (core/agent/daw)  連結 aurora::engine；只用 EditSession／ProjectDocument 的公開介面，不 include Tracktion
├── DawTools.h                     registerDawTools()、resolveTrack()
├── McpSocketServer.h（M6c）       本機 TCP（127.0.0.1）＋權杖，把每行訊息交給訊息執行緒上的 McpServer
└── LocalModelStore.h（M6d）       本機模型的位置、是否已安裝、背景下載＋SHA-256 檢查

aurora_agent (core/agent) 另有（M6d）：LlmPlanPrompt.h（系統提示、限制輸出的 GBNF 文法、解析模型輸出）、Sha256.h；
                                   （M6e）CloudModel.h：雲端請求內容、讀取回答與錯誤、每月上限（不含網路程式碼）
aurora_agent_daw 另有（M6e）：CloudModelClient.h：用 juce::WebInputStream 送出 HTTPS POST（背景執行緒、可立即取消）

aurora_agent_llm (core/agent/llm)  M6d：唯一連結 llama.cpp 的模組；LocalLlmPlanner（載入 GGUF、套聊天模板、
                                   以文法限制產生 Plan JSON、可取消）。`-DAURORA_WITH_LOCAL_LLM=OFF` 時不編譯，
                                   程式其餘部分照常（面板不顯示模型列）

aurora_mcp_bridge / aurora-mcp     apps/mcp-bridge（M6c）：AI 應用程式啟動的小程式，stdin/stdout ⇄ 本機 socket；
                                   純 C++＋nlohmann/json＋作業系統 socket，不需 JUCE
```

## 流程

```
一句話 ──RuleBasedIntentParser──▶ Plan ──Agent::prepare──▶ PendingChange（預覽）
                                                     │
                              使用者同意 ─────────────┘
                                   │
                         Agent::approve：CommandBus 交易「AI: <摘要>」
                         逐步建立命令並執行；任何一步失敗 → 全部回復
                                   │
                         Agent::undoLastChange（或一般的 Undo）一次復原整組
```

1. **prepare**：檢查每一步——工具存在、是修改類工具、參數符合規格，並以目前的專案建立命令並 `validate()`。
   第一步之後的步驟若因為「要靠前面步驟」而失敗（例如「加兩條軌，然後把第二軌靜音」時第二軌還不存在），
   不算錯誤，標記為**執行時再檢查**（`PendingChange::isCheckedWhenRun`）。工具不存在、參數錯誤一律立即拒絕。不改任何東西。
2. **預覽**：`describeSteps()` 每步一行，**一律來自真正會執行的東西**：命令自己的描述（例如 `Delete Track "Drums"`），執行時再檢查的步驟則顯示工具與參數（`set_track_mute track=3, muted=true`）。計畫自己的說明文字（`getExplanation()`）只能附在後面，不能取代它，以免計畫寫「靜音」實際卻刪除。
   交易進行中（例如正在拖推桿）不做預覽：那時做的預覽可能在交易回復後對到別的軌道。
3. **approve**：
   - 預覽之後專案若有任何改變（CommandBus 歷史位置不同），拒絕並要求重新預覽。
   - 有未結束的交易（例如正在拖推桿）時拒絕。
   - 在一個交易中**依序**建立並執行每一步的命令，所以每一步看到的是前面步驟做完後的專案。
   - 任何一步失敗：整個交易回復，專案不留半套修改，回報失敗的步驟與原因。
4. **撤銷**：整組是一個 Undo 步驟（名稱 `AI: <摘要>`）。`undoLastChange()` 只在它仍是最後一步時撤銷；之後一般的 Redo 可以重做整組。

唯讀工具（`get_project`）用 `Agent::read()` 執行，不需要同意，也不能放進修改計畫。

## 工具

軌道以 `track`（1 = 最上面的軌，和 Arrange 一樣）或 `track_name`（不分大小寫，必須剛好對到一條軌）指定，兩者擇一。

| 工具 | 參數 | 命令 |
|---|---|---|
| `get_project`（唯讀） | 無 | 回傳名稱、tempo、拍號、總音量、長度、軌道清單（編號、名稱、種類、靜音、獨奏、片段數）、調（`key`）與和弦（`chords`：從所有非鼓的音符算出，看不出來就留空，不猜） |
| `listen_back`（唯讀） | `seconds` | 剛才真的從 AURORA 出去的聲音：響度、峰值、調、速度、和弦、對應的拍子。播放前先說「還沒播過」 |
| `set_tempo` | `bpm`（20–999）或 `change_bpm` | SetTempoCommand；相對變化會限制在合法範圍 |
| `set_time_signature` | `numerator`、`denominator` | SetTimeSignatureCommand |
| `rename_project` | `name` | RenameProjectCommand |
| `set_master_volume` | `db`（-60–+6）或 `change_db` | SetMasterVolumeCommand；相對變化會限制在合法範圍 |
| `add_track` | `kind`（`audio`／`instrument`，預設 audio）、`position`（選填，1 = 最上面） | AddTrackCommand |
| `delete_track` | 軌道 | DeleteTrackCommand |
| `set_track_mute` | 軌道、`muted` | SetTrackFlagCommand |
| `set_track_solo` | 軌道、`solo` | SetTrackFlagCommand |

每個工具的 `ToolSpec::inputSchema()` 會產生 JSON Schema，M6c 的 MCP 伺服器直接用它描述工具。

### 計畫的 JSON 格式

```json
{
  "summary": "Mute track 2 and set the tempo to 90",
  "steps": [
    { "tool": "set_track_mute", "arguments": { "track": 2, "muted": true }, "explanation": "Mute track 2" },
    { "tool": "set_tempo", "arguments": { "bpm": 90 } }
  ]
}
```

## 規則解析器（離線）

一句話先依「，」「、」「。」「；」「然後」「並且」「and」「then」等切成幾段，每段對應一個（或數個）步驟。
一段沒說是哪一軌時，沿用前一段的軌（「把第二軌調小聲、加一點混響」）。

| 說法（例） | 工具 |
|---|---|
| 把速度設為 120、速度快一點、速度放慢 10、tempo to 90 | `set_tempo` |
| 拍號改成 3/4、改成八六拍（= 6/8）、time signature to 6/8 | `set_time_signature` |
| 加兩條樂器軌、新建一條音軌、add 3 tracks | `add_track`（一次最多 16 條） |
| 刪除第一軌、delete track 2 | `delete_track` |
| 把第二軌靜音、取消第 3 條軌的靜音、mute／unmute track 4 | `set_track_mute` |
| 獨奏第三軌、只聽軌道 1、solo／unsolo track 1 | `set_track_solo` |
| 總音量調小一點（-3 dB）、總音量調到 -6 dB、make the master quieter | `set_master_volume` |
| 把第二軌調小聲、把第二軌音量調到 -12 | `set_track_volume`（M4 合併後才有此工具） |
| 把第二軌換成電鋼琴、把第一軌換成鼓組 | `set_instrument`（Piano、Electric Piano、Bass、Pad、Lead、Pluck、Drum Kit；可 Undo） |
| 給第二軌加混響／延遲／壓縮／EQ | `add_effect`（M4 合併後才有此工具） |
| 把專案改名為「夏天」、rename the project to Summer | `rename_project` |

`set_instrument` 的 AI 參數為 `track` 或 `track_name` 加上 `instrument`。穩定值為 `piano`、`electric_piano`、`bass`、`pad`、`lead`、`pluck`、`drum_kit`。規則式解析器接受中文與英文音色名稱；修改只透過 `SetInstrumentCommand` 寫入，並由 CommandBus 管理 Undo／Redo。

- 軌道：「第二軌」「第 2 條軌」「軌道 2」「track 2」，或引號中的名稱（「"Vocal" 軌」、`track "Vocal"`）。中文數字一到九百九十九、「兩」、「負」都可以；「一點」「一些」「一下」不當成數字 1。
- 「去掉／刪除 … 混響」這類**移除效果器**的說法一律拒絕，絕不會被當成刪除音軌。
- **刪除整條音軌**只在句子明確只說這件事時才做（「刪除第二軌」「請把第二軌刪掉」「delete track 2」）。有否定（別、不要、don't）或提到軌上的其他東西（「把第二軌上的人聲去掉」）一律拒絕並說明。
- 數字大到超出範圍時不會溢位：工具參數的整數必須在 int 範圍內，解析器把過大的數字限制成一定會被檢查拒絕的值。
- 聽不懂、沒說是哪一軌、或需要的工具還沒註冊時，回傳清楚的訊息（中文請求用中文，否則英文），不產生任何步驟。

## 助手面板（M6b）

對話在右下角小球上方的 `AssistantPopup`；`AssistantPanel` 保存狀態。AI Studio 沒有聊天區，是一片星空：「生出星球」→ 選一個 AI 放上去 → 取名字。Aurora 自己的大腦（BodyLink）不在名單裡：它就是首頁最大那顆星球，接上會亮、下面寫「Aurora，已接上」，沒接上則變暗。其他接上的 AI 會以小星球出現在首頁。新接上的 AI 若還沒有星球會自動得到一顆；使用者移除過的不會自己回來。名單存在 `Assistant.settings` 的 `planets`。移除星球不會切斷那個 AI 的連線。

- 輸入一句話，按 Enter 或 **Preview**：`AppController::previewAiRequest` 用規則解析並 `Agent::prepare`，面板列出步驟（要靠前面步驟的會註明「執行時再檢查」）。**專案不會改變。**
- **Apply**：`applyAiChange` 先結束推桿拖動，錄音中則拒絕；再 `Agent::approve`。成功後顯示「Done」，整組是一個 Undo 步驟；失敗則顯示原因，專案不變。
- **Cancel**：丟掉預覽。
- **Undo AI change**：只有最後一步仍是 AI 的修改時可按（一般的 Ctrl+Z 也可以）。
- 預覽之後只要專案有任何改變（手動修改、Undo、開新專案），預覽自動清除並提示重新 Preview。
- 冒煙測試會實際走一遍：預覽不改專案、Apply 是一個 Undo 步驟、Undo AI change、聽不懂的句子、過期的預覽不能套用；設定 `AURORA_SMOKE_SCREENSHOT` 時另存 `-ai.png` 截圖。

## MCP 伺服器（M6c）

讓支援 MCP 的 AI 應用程式（Claude Desktop、OpenCode 等，可接免費模型）讀取專案並**提議**修改。

```
AI 應用程式 ──stdin/stdout（MCP, JSON-RPC 一行一則）──▶ aurora-mcp
   aurora-mcp ──127.0.0.1 TCP，第一行 {"auth": 權杖}──▶ AURORA（McpSocketServer）
   每行 → 訊息執行緒 → McpServer → Agent ──提議──▶ 助手面板，等使用者按 Apply／Cancel
```

- **開關**：AI Studio 的「Allow AI apps (MCP)」，預設關閉，記在 `<使用者應用程式資料>/AURORA/Assistant.settings`。打開時只在 127.0.0.1 的空閒埠聆聽，並把埠號與隨機權杖寫入 `<使用者應用程式資料>/AURORA/mcp.json`（Windows：`%APPDATA%\AURORA\mcp.json`；非 Windows 一建立就是只有本人可讀寫（0600），做不到就不啟動）；關閉或正常結束時刪除。沒有正確權杖的連線會收到「Not authorised」並被斷開。
- **工具**：`tools/list` 提供所有唯讀工具（立即回答）、每個修改工具（一次呼叫＝提議一步）以及 `propose_change`（多步、一次 Undo）。說明文字會告訴 AI：修改必須等使用者在 AURORA 按 Apply，回答在那之後才會來。
- **同意流程**：提議先經 `Agent::prepare` 檢查（不合格立即回錯誤，使用者不會看到），再打開小球的對話顯示（寫明是哪個用戶端想改），不切換頁面。Apply → 執行並回報結果；Cancel、使用者改打別的指令、另一個提議取代、預覽後專案有變、關掉 MCP → 回報「未套用」與原因。一次只有一個等待中的提議。用戶端送 `notifications/cancelled` 或斷線時，它等待中的提議會從面板撤下（依 MCP 規定，被取消的請求不再回答）。
- **aurora-mcp**：放在 AURORA 旁邊（建置後自動複製；Windows CI 一起上傳）。AURORA 沒開或 MCP 關閉時，每個請求都回「AURORA is not running, or MCP is off…」；下一個請求會再試一次連線。stdin 結束時，最多等 10 分鐘把還欠的回答收完再結束。可用環境變數 `AURORA_MCP_CONNECTION_FILE` 指定連線檔。
- **版本**：支援 MCP 協定 2025-06-18、2025-03-26、2024-11-05（用戶端要求的版本不支援時回最新版）。`initialize` 必須帶字串 `protocolVersion`。
- **防護**：欄位型別不對的訊息一律回錯誤，不會讓 AURORA 出例外。單行超過 1 MB（aurora-mcp 與 AURORA 都檢查）、一個用戶端有超過 64 則訊息排隊等訊息執行緒、未讀回覆超過 8 MB，或有回覆要寫但用戶端 3 秒都不讀：該用戶端被斷開。

### 讓 AI 直接動手（使用者自己打開）

開始畫面的「交给 Claude」、View 選單的 **Let Claude Act**，或 AI Studio 裡的「让它直接动手」。預設關閉，只有使用者能打開，設定記在這台電腦（`mcpActsUnasked`）。

- 打開後，`agent::mayRunUnasked` 准許的步驟不用按 Apply 就執行：可撤銷的 Command，以及 `undo`、`redo`、`transport`、`light_instrument`、`write_down_feedback`。走的仍是 `Agent::approve` 同一條路，每次呼叫一個 Undo 步驟。
- `new_project`、`open_project`、`save_project`、`export_wav` 永遠要問。
- 正在錄音等不能改的時候，直接回錯誤，不會讓 AI 一直等。
- 對所有連進來的 AI 應用程式都有效，不只 Claude。

這條路多了幾個工具：`write_midi_clip`（一次寫完一段，`notes` 是 `音高:開始:長度[:力度]`，以空格分開；給 `repeat_beats` 就只寫一次花樣，自動重複到片段滿）、`silence_range`（讓一軌或全部的某一段停下來，前後不動，一次復原）、`split_clip`、`move_clip`、`delete_clip`、`transport`（播放、停止、移動播放線）、`light_instrument`（指揮光琴的四個樂手）、`write_down_feedback` 與 `get_feedback`（使用者對 AURORA 的意見，存在 `<使用者應用程式資料>/AURORA/Feedback.txt`，不上傳）。

還沒有的：效果器、自動化、總線、修剪、量化、開始錄音；AI 也讀不到播放線、選取、音量與實際聲音。

### 設定 AI 應用程式

Claude Desktop 可以直接安裝 `Aurora.mcpb`（`apps/mcp-bridge/claude-extension/manifest.json` 加上 `server/aurora-mcp.exe`，用 `mcpb pack` 打包）。其他程式用下面的設定。

按 AI Studio 的「Copy setup」會複製 Claude Desktop 等用的格式（`claude_desktop_config.json`）：

```json
{ "mcpServers": { "aurora": { "command": "C:\\...\\aurora-mcp.exe" } } }
```

OpenCode（`opencode.json` 的 `mcp`，格式見 https://opencode.ai/docs/mcp-servers ）：

```json
{ "mcp": { "aurora": { "type": "local", "command": ["C:\\...\\aurora-mcp.exe"], "enabled": true } } }
```

### 看得出是誰

`McpServer::displayName()` 把技術名字換成大家認得的（`codex-mcp-client` → GPT）。AI 用 `write_midi_clip` 寫的片段名稱會簽上作者（「GPT｜貝斯」）。

## 會聊天的大腦（外部程式）

使用者自己的大腦是另一個程式，AURORA 只認得一個小接口；模型、提示和檢查程式都不在這個 repo，AURORA 也不下載、不上傳它們。

- **設定檔**：`<使用者應用程式資料>/AURORA/aurora-brain.json`，或 AURORA 資料夾旁邊的 `Aurora新大腦/aurora-brain.json`：`{"name", "program": [第一個存在的], "arguments": []}`。沒有設定檔，一切照舊。
- **開關**：打開對話時才啟動（`BrainCaller`），AURORA 關閉時一起結束。AURORA 在參數後面加 `--hello <檔案>`；程式準備好後寫入 `{"port", "token"}`，開不起來就寫 `{"error"}`。它可以自己睡著，下次說話會再叫醒。View 選單可以換回之前的大腦。
- **一問一答**：連到 127.0.0.1，一行 JSON 過去（`token`、`said`、`history`、`project`），一行回來：`chat`／`ask`／`refuse`，或 `{"action", "params"}`。軌道用編號（可以是陣列）。
- **AURORA 這邊的檢查（`BrainTalk`）**：不認得的動作不做；使用者說的軌比模型選的優先；刪除要使用者自己說過；「我昨天刪了…」「會不會…」這種話什麼都不改。通過後仍是 `Plan`：先給人看，按套用才做，一次復原。預覽上的白話由 AURORA 用真正要執行的數字寫。
- **記得前文**：每句附上最近 40 句。之前改過的數字會換成專案現在的值，所以「再小 2 dB」從現在的音量算。只存在記憶體，關掉就忘。
- **先後**：危急的話只用寫好的回覆，不給模型；存檔、播放、停、復原、重做是整句比對；再來是寫和弦／鼓、內建說明、內建規則，其他才問大腦。大腦開不起來或斷線時，改用下面的小模型或固定回覆，一分鐘後再試。
- **測試**：`tests/agent/BrainTalkTests.cpp`、`tests/engine/BrainTests.cpp`、自我檢查，以及 `scripts/check_brain.py`（用假大腦開真的 AURORA 聊天）。這些不證明任何模型聽得懂。

### 先由別的 AI 代答（`aurora-gpt.json`）

Aurora 自己的大腦還沒練好之前，可以先由 GPT 回答和做事。

- **設定檔**：位置同上，檔名 `aurora-gpt.json`，多兩個欄位：`"tools": true`（要工具清單，可以一次回好幾步）、`"online": true`（文字會離開電腦，畫面要寫出來）。有這個檔就由它回答，Aurora 自己的大腦不會被叫醒；View 選單可以隨時換回來。換人時對話清空，兩邊看不到彼此的對話。
- **程式**：`apps/gpt-brain/aurora_gpt.py`。經過這台電腦上已經登入的 Codex（`codex app-server`）用使用者自己的 ChatGPT 帳號，不用金鑰；看到按次收費的帳號就拒絕。GPT 沒有 shell、沒有網路工具，只在空資料夾裡，只能回 JSON。
- **送出去的**：打的字或聽寫出來的字、這段對話、專案的軌道和音符。不送聲音、檔案、任何 Aurora 大腦的東西。
- **協定**：請求多了 `"to"`（在跟哪顆星球說話）、`"tools"`、`project` 裡的 `midi_clips`、`notes` 等；回答可以是 `{"action": "plan", "reply", "steps": [{"tool", "arguments"}], "play"}`。工具只有會改專案、能復原的那些，加上 `light_instrument`（只給大星球；小星球是一個樂手，不帶別人）；`project.studio` 寫著即興工作室現在的樣子；沒有檔案、讀取和存檔。`Talk::read` 檢查每一步，刪軌道一定要使用者自己說刪；請求裡有 `"early": true` 時，程式可以先送一行 `{"saying": "第一句話"}`，畫面先顯示，音符寫完再送答案；畫面上每一步的字由 `brain::inWords` 從真正要做的值寫出來。
- **照舊先看過才做**：按「套用」或說「好」。使用者打開「讓它直接動手」才會直接做。
- 傷心、想不開的話不送給它（`SmallTalk`）。它沒回答時只說原因，不會偷偷換別人。
- **測試**：`python3 scripts/check_gpt_brain.py`（假的 Codex，不用帳號）。

### 用說的（`VoiceChat`）

在首頁點星球打開對話，按「用說的」；在即興工作室點星球就直接開始聽。每顆星球各有一段對話；小星球本身只會彈，由代答的 AI 或 Aurora 回答，畫面會寫。

- **順序**：聽 → 停一秒算說完 → 聽寫 → 想 → 念出來 → 再聽。念的時候和放音樂的時候不聽。按鈕可以提早說完、打斷、或停下。
- **聲音**：用系統預設的麥克風，只有在聽的時候才打開；只在記憶體裡，不存檔，只交給本機的語音程式。念出來走 AURORA 自己的輸出。
- **語音程式**：`aurora-voice.json`，開法跟大腦一樣。一行一問：`{"token", "op": "hear", "wav": <base64, 16 kHz 單聲道 16 位元>, "tracks": [軌名]}` → `{"said"}`；`{"token", "op": "speak", "text"}` → `{"wav"}`。關掉對話一分鐘後就結束它，把記憶體還回去；60 秒沒人說話也會自己停。
- **程式**：`core/voice`（切句子、換取樣率、執行緒間傳聲音，純 C++）、`apps/desktop/Source/VoiceChat`。音訊執行緒只從無鎖的環狀緩衝讀寫。
- **測試**：`tests/voice/SpeechTests.cpp`、`scripts/check_voice.py`（假麥克風、假喇叭、假耳朵，開真的 AURORA 對話）。這些不證明真人的聲音聽得懂，也不證明 Windows 上的麥克風。

## 本機小模型（M6d）

**何時用**：按 Preview 時先給規則解析器；它回報「聽不懂」（`parse(text, notUnderstood)`）且模型已下載時，才交給本機模型。
模型沒下載時照舊顯示規則的說明，不會自己下載。

**下載**：AI Studio 的模型列顯示「Download (1.1 GB)」。按下後在背景執行緒用 `juce::WebInputStream` 下載到 `<AppData>/AURORA/Models/*.part`，
完成後計算 SHA-256，與內建的值相同才（先關閉檔案再）改名成正式檔案，並寫入 `<檔名>.verified`（校驗值＋大小）；不同就刪掉並顯示錯誤。任何失敗或取消都會刪掉 `.part`。
下載中按鈕變成「Cancel download」；取消會用 `WebInputStream::cancel()` 立即中斷卡住的連線或讀取，所以關閉 AURORA 也不會等網路。
**已安裝**＝模型檔存在且 `.verified` 與它相符（不必重讀 1 GB 檔）。手動放進去、被截斷或被換掉的檔案不算；模型載入失敗時會刪掉 `.verified`，下載按鈕重新出現。
模型不隨程式散布，授權見 THIRD_PARTY_LICENSES.md。

**產生計畫**：`LocalLlmPlanner` 在單一背景執行緒（「AURORA AI」）第一次使用時載入模型（4096 tokens 上下文，最多輸出 512 tokens），
系統提示列出目前註冊的工具（`ToolRegistry` 的 JSON Schema）與專案摘要（`get_project`），
輸出由 GBNF 文法限制成 `{"summary":…,"steps":[{"tool":…,"arguments":{…},"description":…}]}`（最多 16 步，工具名只能是已註冊的），
並用貪婪取樣（相同輸入 → 相同輸出）。結果回到訊息執行緒後，和規則產生的 Plan 一樣走 `Agent::prepare` → 預覽 → Apply → 一次 Undo。
模型想出的參數不合法時，prepare 會拒絕，不會改任何東西。

**思考中**：面板顯示「asking the local model...」（第一次會先載入模型），Preview／Apply 暫停；按 Cancel 會設定取消旗標，模型在下一個 token 停下；結果若已過時（之後又送了新請求、或 AURORA 正在關閉）直接丟棄。

**誠實說明**：雲端開發環境連不到 huggingface.co（網路政策阻擋），所以**真正的 Qwen 模型還沒有實際跑過**。
已測：llama.cpp 編譯與連結、文法能被 llama.cpp 接受、聊天模板（用 llama.cpp 附的只有詞表的 Qwen2 檔）、缺檔／壞檔的錯誤、提示與解析。
真模型的測試（`[.model]`，需設環境變數 `AURORA_TEST_LLM_MODEL=<gguf 路徑>`）預設隱藏。小模型對複雜句子可能產生不理想的計畫，這正是要使用者先看步驟再按 Apply 的原因。

### 自己的小助手（底模 + LoRA）

`AdapterAgent`（`core/agent`，純 C++）接的是專案自己練的小模型：一個開放底模加一個 LoRA。它回一個扁平 JSON：`{"action","params"}`、`{"action":"refuse","reason"}` 或 `{"action":"ask","question"}`。

- **放哪裡**：`%APPDATA%\AURORA\Models\aurora-agent\`，或 AURORA 資料夾旁邊的 `Aurora小助手腦\`。裡面要有 `aurora-agent.json`（`name`、`base`、`adapter`、`system_prompt`，提示詞裡的 `{tracks}`、`{tempo}` 會換成現在的專案）和兩個 GGUF。找到就優先用它，沒有才用上面的一般模型。
- **權重不在這個 repo**，AURORA 也不會下載或上傳它。
- **防護在身體這邊**：需要音軌時，用使用者的話決定是哪一軌；沒說清楚就反問，不採用模型猜的編號。沒說數字的「大聲／小聲一點」從現在的音量加減。文法只准上面三種形式，參數不能巢狀。之後一樣要預覽、按套用、可以復原。
- **說到刪除不等於叫它刪**：問「刪掉會怎樣？」、說「我昨天刪了鋼琴軌」「不要刪」，都不會變成指令（`SmallTalk::isNotAnOrder`，在規則和模型之前）。引號裡的名字不算。
- **不清楚就由身體先問**：模型很少反問，所以刪除一定要使用者自己說了「刪掉」之類的字；要動片段時，片段編號必須是使用者自己打的（模型看不到片段，它給的編號是猜的）。
- **只有一個 Aurora**：這個小助手和會彈琴的大腦，對使用者是同一個 Aurora，都是中間那顆大星球，不另外給小星球（`PlanetList::isAurora`）。星球下面那行字說它現在能做什麼（`AuroraPresence`）：已接上／正在醒來／聽得懂指令，還不能即興／還沒接上。沒有任何本機模型時，View 選單可以下載一般模型。
- 測試：`AdapterAgentTests.cpp` 不需要模型；設 `AURORA_TEST_AGENT_BRAIN` 指到資料夾，會用真的模型跑一次。

- **做完回頭看**：按套用之後，`lookBack()` 重新讀專案，核對真的改到了才說做好；沒改到就照實說。

## 自己做、自己檢查、不對自己改（PartWork）

使用者只講目標，例如「写四小节 C G Am F 的和弦加鼓」。`core/agent/PartWork` 做四件事：

1. **讀目標**（`read`）：和弦名（C、Am、G7、Fmaj7、Dm7）或級數（1645）、調、幾小節、速度、聲音、鼓的打法（搖滾、舞曲、慢歌）。沒說和弦就自己選，並在預覽裡講明。做不到的（減和弦、斜線和弦、爵士鼓、吉他聲）直接說，不亂做。問句、過去式、「不要寫」、提到現有音軌的，都不接。
2. **預覽**：和其他修改一樣，按「套用」才動。只開新軌，不碰原來的內容。
3. **回頭檢查**（`check`）：重新讀工程，不看自己送出了什麼。和弦用 `findSongChords` 從音符重新認一次，逐小節比對；鼓看每小節第一拍的大鼓和小鼓；所有音要在拍子上；離線算最後一小節，看有沒有聲音。正在播放時不量聲音，因為離線算會停掉播放，並且會老實說沒量。
4. **不對就重來**（`workUntilRight`）：先整個撤掉，再換寫法，最多 3 次。三次都不對就全部撤回，說卡在哪裡。成功的那次是一個復原步驟。

限制：這是規則和樂理，不是大腦自己想的；好不好聽它判斷不了，要人聽。旋律、貝斯、整首歌還不會。量聲音每軌約半秒，這時畫面會停一下。第三方 AI 經 MCP 送來的修改不走這條，仍由它自己用 `get_notes`、`listen_back` 檢查。

## 上網查資料（WebLookup）

**GPT 頂替時什麼都能查**（網頁、新聞、天氣）：GPT 覺得自己可能不知道、或會變的事，回 `look_up` 加一句要查的話；`aurora_gpt.py` 另開一段只有上網、沒有工具的對話去查，只給它那句話，不給專案和對話。查到的只能變成文字加來源（`Reply::sources`，只收 http/https），不能變成步驟，所以網頁沒辦法指揮 AURORA。用的是使用者 ChatGPT 方案裡的 Codex 網頁搜尋，算在同一個用量裡，沒有另外的金鑰。同一個開關（View 選單「允许上网查资料」）關掉就不查。

下面是 Aurora 自己的大腦或規則在回答時的做法：

核心不用網路。使用者自己說要查（「上網查藍調音階」「查一下周杰倫是誰」「look up …」），或按了「上网查」那顆鈕，才會連出去一次。

- **只連兩個網站**：`zh.wikipedia.org`（問題裡有中文）和 `en.wikipedia.org`（沒有中文）。不跟著轉址去別處，不用金鑰，不收費。
- **只送要查的那幾個字**（最多 80 個字）：不送歌、錄音、對話、軌名或檔名。跟任何網站一樣，維基百科看得到這台電腦的 IP。「查一下第二轨的音量」這種跟專案有關的話不會送出去。
- **查到的字只顯示，不執行**：沒有模型讀它，也不會變成指令，不存檔、不當教材。附上出處和授權（CC BY-SA 4.0）；按「用浏览器打开出处」才開使用者的瀏覽器，AURORA 不操作瀏覽器。
- **不知道的問題**：先說不知道，再給「上网查」鈕，等使用者按。
- **沒網路、太頻繁、找不到**：照實說，不編答案。「停下」可以中斷，最多等 15 秒。
- **不亂給**：條目名字和問的不一樣時，直接說「最接近的是……不一定是你要的」；一整段話不送出去，請使用者用幾個字說（電腦實測：一段話查到了不相干的歌）。
- **關掉**：View 選單「允许上网查资料」，會記住。關掉後完全不連、也不再提議。

## 學習筆記本（core/notebook）

上網查到、過幾個月還會是對的東西（天氣、新聞、價格不算），存一條：問題、答案、日期、誰查的、出處。回答前先翻，合得上的最多三條跟問題一起交給正在回答的大腦（請求裡的 `notebook`，Aurora 自己的大腦也拿得到）。

- **看和刪**：View 選單「学习笔记本……」。一條一條刪，或全部刪（要按兩次）；上面的勾拿掉就不再記，也不再翻。
- **存在哪**：這台電腦的 `Notebook.json`（跟設定檔放一起），最多 500 條，不上傳。GPT 頂替時，合得上的那幾條會跟問題一起送給 GPT。檔案壞了會改名留在旁邊，不覆蓋。
- **不是訓練**：不改任何模型，也不會自動變成教材；`by` 寫著是誰查的，GPT 查的不能當教材。
- **不綁音樂**：`core/notebook` 不認得專案、音樂或哪一個大腦，也不讀寫檔案。
- **還不會**：簡體問、繁體記的對不上；找法是看有沒有共同的字詞，不懂意思相近的說法。

## 聽彈奏（大腦的 `listen`）

問 Aurora 自己的大腦之前，AURORA 先把最近彈的聲音送過去，同一個連線口，一行 JSON：

```
{"token", "op": "listen", "wav": <base64，16 位元單聲道 WAV>}   →   {"heard": "音很密、越彈越大聲"} 或 {"error": "原因"}
```

- 聲音從哪來：優先用手在即興工作室彈的那一份（`LightInstrument::getYourSound`，不含伴奏、樂手和回音）；沒有的話用工程剛播出來的（`OutputHistory`）。超過 10 分鐘前的不送，同一段不送第二次。
- 取最後一段，最多 17 秒，中間停太久就算另一段（`analysis::lastPhrase`）。不到 16 秒不送，只記一筆「太短」。
- 在背景執行緒送，最多等 6 秒。失敗不擋聊天。大腦不認得 `listen` 也照常聊。
- 聲音只在記憶體，不存檔。**GPT 代答時完全不送**，因為那會上網。
- 大腦的回答可以多帶 `"trace"`（編號、花多久、用到的 `heard`），AURORA 原樣寫進操作記錄。

## 操作記錄（`OperationLog`）

AI 或 AURORA 自己的規則對工程做的每件事，寫一行 JSON 到設定資料夾的 `Operations.jsonl`（Windows：`%APPDATA%\AURORA`）。View 選單的「操作记录」會打開那個資料夾。只加不刪，只在本機。

欄位照 2026-12-30 會議的名字（`schema_version` 2）。每一行都有：`schema_version`, `log_type`, `run_id`, `parent_run_id`, `timestamp`, `agent`, `model_version`, `DAW_version`, `commit`, `interface`（`AURORA` 或 `MCP`）, `action`, `parameters`, `elapsed_ms`, `success`, `error`, `failure_type`。考試和評分才有的欄位（`test_id`, `test_material_id`, `segment`, `task`, `expected_result`, `artifact_refs`, `scores`, `metrics`, `reviewer`, `fix_suggestion`, `retest_run_id`, `review_status`）平常是 `null`，不猜。舊的行不改；修正就加一行，用 `parent_run_id` 連回去。

| log_type | 什麼時候 | 另外有 | failure_type |
|---|---|---|---|
| `command` | 改工程，包含沒過、不要、失敗 | `said`, `answer`, `check`, `applied`, `before`, `after`, `state_before`, `state_after` | `check_failed`, `declined`, `not_carried_out`, `execution_failed` |
| `undo` / `redo` | 上面那些被退回或重做，不管誰按的 | `restored`；`parent_run_id` 是那一筆 | `not_restored` |
| `button` | 播放、停、存檔、沒東西可退 | `said` | `nothing_to_do` |
| `listen` | 送聲音給大腦 | `heard`；來源和秒數在 `parameters` | `too_short`, `not_heard` |
| `jam` | 「用吉他合奏」關掉時 | `metrics`：最大音量、認出幾個音、樂手的速度，沒有聲音內容 | `no_sound`, `no_note_recognised` |
| `chat` / `error` | 聊天、沒回答 | **不寫內容** | `no_answer` |

`before`、`after` 只放有變的值，例如 `{"tracks/1/volume_db": -3.0}`。`state_*` 是整個工程（不含播放頭）的指紋：復原之後指紋要跟改之前一樣，不一樣就記成失敗。`model_version` 是大腦程式檔的名字和 SHA-256 前 8 碼。使用者自己動手改的不記。

## Aurora 自己去問 GPT

Aurora 用自己的大腦回答、但不知道的時候，AURORA 替她去問 GPT（`aurora-gpt.json` 那一支，走使用者自己的 ChatGPT 帳號，沒有另外的費用），再把答案交回給她，由她用自己的話說。View 選單「Aurora 不会的可以自己去问 GPT」可以關掉。GPT 正在代答時用不到。

- **誰開口**：大腦回 `{"action": "ask_helper", "question"}`；或只說「不知道」，而使用者問的不是要在專案裡做的事，就拿使用者那句去問。請求裡的 `helper: true` 告訴大腦現在可以問。
- **來回**：答案放在 `helped: [{question, answer}]` 再送給大腦一次，還差一點可以接著問，最多三次；同一句不問第二次。
- **天氣、新聞、價格，或他說「查一下」**：不先讓她猜，直接拿那一句去問 GPT（`needsToday`；台灣的天氣由 `aurora_gpt.py` 直接讀中央氣象署的縣市預報，讀不到才上網查；要「允许上网查资料」也開著）。關掉時照舊只查維基百科。
- **送出去的**：只有問題（最多 600 位元組）和同一件事前面問過的幾句（`helperRequest`）。沒有專案、對話、錄音、筆記。使用者很難過、可能傷害自己的話，不送給任何模型。
- **回來的**：只會是說話，不會變成動作。大腦講不出來，就照實說「這個我自己不會，GPT 是這樣說的：……」。畫面寫問過幾次和來源；GPT 問不到就說原因。
- **不當教材**：這種回答在對話裡標 `from_web`，不能拿去訓練。GPT 查到出處、又會一直對的，記進學習筆記本（`by` 寫 GPT）。

## 從 AURORA 叫人進來（樂手名單）

AI 程式連進 AURORA 之後，AURORA 沒辦法反過來叫醒它們；但它們多半有指令版，本機的樂手也是程式。`BandRoster`（`core/agent`，純 C++）讀使用者的名單，`BandCaller`（桌面版）負責開程式。

- **名單**：`%APPDATA%\AURORA\band.json`，或 AURORA 資料夾旁邊的 `樂手名單.json`。每位：`name`、`call`（別名）、`client`（連進來時的名字）、`program`（由上往下找，第一個存在的就用；可用 `%LOCALAPPDATA%` 等和一個 `*`）、`arguments`（`{prompt}` 換成交代的話）、`folder`、`stays`（本機樂手，留著不走）、`with_aurora`＋`with_aurora_arguments`（跟 AURORA 一起開，先坐著等）、`brain`。
- **自己保持連線**（`core/agent/StayConnected`、`BandCaller`）：`with_aurora` 而且 `stays` 或 `brain` 的成員，AURORA 每秒看一次在不在。程式結束就再開，程式開著卻一直沒接進來（樂手 60 秒、大腦 120 秒）就關掉重開；連續失敗時間隔越來越長，最長 5 分鐘，不會放棄。AI 連線關著時不叫樂手，大腦走自己的連線所以照樣接。首頁一句話寫誰接上、誰正在連、誰連不上和原因；有人不在就有「重新连接」，按下去會把 AI 連線打開並馬上去叫。在即興工作室喊名字效果一樣。
- **「交给 Claude」只管准不准直接動手**：收回時 AI 要改東西會先問，連線不會斷。
- **AURORA 開的程式拿不到 AURORA 的連線口**（`core::keepSocketFromChildren`，Windows 另外只交給它兩個檔案）：否則關掉的連線口會被它們留著，別人連得上卻沒人回答。
- **怎麼叫**：在即興工作室打名字開頭，或名字加「來／叫／進／找／請」；「大家進來」叫全部。只是提到名字不會叫。
- **安全**：只有使用者自己打的字能叫人，AI 說的話不行，也沒有工具能改名單。只開 `.exe`，不經過命令列殼層，使用者的話是一個完整參數。開起來的程式跟 AURORA 一起結束（Windows job object），輸出寫在名單旁的 `樂手紀錄`。
- 名單含個人電腦路徑，不放進 repo。

## 雲端模型（M6e）

**何時用**：規則聽不懂、而且本機模型沒裝或也做不出可用的計畫時，**只有在使用者自己打開「Cloud model」並貼上 Anthropic API key** 才會問雲端。
預設關閉；沒有 key 什麼都不送。

**送出什麼**：Anthropic Messages API（`POST https://api.anthropic.com/v1/messages`，`anthropic-version: 2026-10-21`），
內容只有：系統提示（與本機模型相同：工具清單＋`get_project` 的摘要：速度、拍號、主音量、軌道名稱／種類／靜音／獨奏、片段數量）和使用者那句話。
不送音訊、檔案路徑或專案檔。key 只放在 `x-api-key` 標頭。模型可在 AI Studio 選 `claude-opus-5-5`（預設）、`claude-sonnet-5-5` 或 `claude-haiku-5-5`（`cloud::selectableModels()`；設定檔裡的其他名稱會改回預設），`output_config.effort` 設為 `low`（計畫很短，思考少、費用低）；
支援的模型並開啟伺服器端的拒答備援（`fallbacks: "default"`，beta 標頭 `server-side-fallback-2026-07-01`）。回答的文字一樣交給 `llm::parsePlanOutput`，
之後和規則、本機模型完全相同：`Agent::prepare` → 預覽 → Apply → 一次 Undo。

**每月上限**：以「請求次數」計（使用者設定，預設 100，0 = 不送）。每次送出前先計入（中途失敗也算，因為供應商可能已收費），
回答後再加上供應商回報的 token 數；面板顯示「本月已用 N / 上限 次（多少 tokens）」。換月自動歸零。
用量存在獨立的 `<AppData>/AURORA/CloudUsage.json`（`CloudUsageLedger`）：每次在跨程序鎖（`juce::InterProcessLock`，加上程序內互斥鎖）之下重新讀檔、計數、經暫存檔寫回，
所以同時開好幾個 AURORA 也共用同一個上限；寫不進去就不送出。檔案損壞（格式、型別、負數或超大數字）視為「本月已用完」，絕不當成「沒用過」。

**設定存放**：`Assistant.settings`（與 MCP 開關同檔，在使用者自己的 AppData 資料夾）以**明文**保存 key、模型與上限（儲存失敗會在面板顯示）。
key 不會顯示在畫面上（輸入後即清空，只提示「Key saved」）。冒煙測試不讀也不寫這兩個檔（用量只記在記憶體）。
**已知限制**：取消用 `WebInputStream::cancel()` 立即中斷連線與讀取；但 JUCE 在 macOS 上若取消剛好發生在建立連線的瞬間可能沒效，最壞要等連線逾時（120 秒）才結束，期間面板已回到可用狀態，結果會被丟棄。

**錯誤**：沒網路、key 錯（401）、額度不足（400，顯示供應商的簡短原因）、限流（429）、過載（529）、拒答、回答被截斷，都只顯示一行說明，不改專案。
回答內容本身不會原樣顯示（可能夾帶請求內容）。

**取消**：Cancel 或關閉 AURORA 會立刻中斷連線（監看執行緒呼叫 `WebInputStream::cancel()`）。

**誠實說明**：雲端開發環境沒有 API key，也不應花使用者的錢，所以**尚未真的呼叫過 Anthropic**。已測：請求內容（key 只在標頭）、各種回答與錯誤的讀取、
每月上限與換月、以及透過本機 127.0.0.1 的假伺服器走完真正的 HTTP 來回（`tests/engine/CloudModelClientTests.cpp`）。Linux 版 JUCE 未開 curl，所以 HTTPS 只在 Windows／macOS 有效（Linux 只是開發檢查）。

## 重複片段工具

`core/agent/daw` 註冊 `duplicate_clip`，用 `RepeatClipCommand` 複製音訊或 MIDI 片段，音訊仍引用同一個來源檔。工具需要 `times`（1–64），並以其中一種方式指定片段：

- `{ "clip": 123, "times": 4 }`：指定片段 id。
- `{ "track": 2, "sequence": 1, "times": 4 }`：指定音軌及片段排序位置；省略 `sequence` 時使用該軌第一段。也可用 `track_name` 代替 `track`。

解析器支援「把第二軌的片段重複 4 次」與「repeat the clip on track 2 four times」。重複緊接在原片段之後；工具預覽、核准、驗證、執行與 Undo 都遵守一般 Agent 的 CommandBus 交易流程。

## 執行緒

除了本機模型的推論與雲端請求（背景執行緒「AURORA AI」，只產生 Plan，不碰專案），全部在訊息（UI）執行緒執行，和 CommandBus 一樣。助手不碰音訊執行緒；工具只建立命令，命令由 CommandBus 執行。
MCP 的 socket 接受連線與讀取在背景執行緒，每行訊息用 `MessageManager::callAsync` 交給訊息執行緒；回覆只放進該連線的佇列，由連線自己的寫入執行緒寫回 socket，所以訊息執行緒永遠不會等用戶端。關掉 MCP 或 AURORA 結束時，先停 socket 執行緒，尚未處理的訊息直接丟棄。

## 測試

- `tests/agent/AgentTests.cpp`（`aurora_tests`）：參數檢查、JSON Schema、計畫 JSON 往返、prepare／approve／回復／撤銷、預覽過期、交易中拒絕、唯讀工具。
- `tests/agent/IntentParserTests.cpp`（`aurora_tests`）：中英文說法、中文數字、多段與沿用軌道、拒絕情況。
- `tests/agent/McpServerTests.cpp`（`aurora_tests`）：initialize／版本協商、tools/list、唯讀工具、等待同意後 Apply／Cancel、propose_change、各種錯誤碼、型別錯誤的欄位、取消與斷線撤回提議；aurora-mcp 在 AURORA 沒開時的回答與超長訊息。
- `tests/engine/McpEndToEndTests.cpp`（`aurora_engine_tests`）：aurora-mcp 的橋接 → 真的 socket → McpSocketServer → 真的專案，含使用者同意；沒有權杖會被拒絕；停止後刪除連線檔；超長行、洗版、不讀回覆的用戶端被斷開且不卡訊息執行緒；斷線撤回提議；連線檔權限 0600。
- 冒煙測試：MCP 開關與連線檔、用戶端的修改在面板等待、Apply 後回答、Cancel 回「未套用」、用戶端取消後面板撤下預覽。
- `tests/agent/LlmPromptTests.cpp`（`aurora_tests`）：SHA-256 標準向量、系統提示、文法內容、模型輸出解析（含錯誤輸出）、規則「聽不懂」旗標。
- `tests/engine/LocalLlmTests.cpp`（`aurora_engine_tests`）：llama.cpp 接受文法、Qwen 聊天模板、缺檔／壞檔；真模型測試隱藏（見上）。
- `tests/engine/LocalModelDownloadTests.cpp`（`aurora_engine_tests`）：對 127.0.0.1 的假伺服器下載：成功並標記已安裝、檔案被改或手動放入不算已安裝、校驗不符／404／中途斷線都不留檔、伺服器卡住時取消與銷毀都在幾百毫秒內結束且不再回報。
- `tests/agent/CloudModelTests.cpp`（`aurora_tests`）：雲端請求內容、回答與各種錯誤、每月上限與換月、損壞的用量紀錄被拒且不會拋例外。
- `tests/engine/CloudUsageLedgerTests.cpp`（`aurora_engine_tests`）：兩個「視窗」與 8 個執行緒同時用，送出次數剛好等於上限；損壞的檔案擋下請求；存不了檔就不送。
- `tests/engine/CloudModelClientTests.cpp`（`aurora_engine_tests`）：對本機假伺服器的真正 HTTP 來回、錯誤原因、連不上、伺服器一直不回答時按取消在幾秒內結束。
- `tests/engine/AgentDawToolsTests.cpp`（`aurora_engine_tests`）：在真正的 EditSession／ProjectDocument 上，一句話 → 一個 Undo 步驟、`get_project`、相對變化與範圍、軌道名稱、錯誤訊息、`duplicate_clip` 重複後的位置與 Undo、執行中失敗整組回復。

## 目前的限制

- 只懂固定說法；不支援「所有軌」「最後一軌」、一次指定多條軌（「第二軌和第三軌」）。
- 本機模型尚未用真模型實際跑過（見 M6d）；雲端模型（M6e）尚未用真的 key 呼叫過；目前只支援 Anthropic（Claude）。用 MCP 時，理解句子的是使用者自己的 AI 應用程式。
- 尚未在開發者的 Windows 電腦上實機試用；雲端 Linux 編譯與測試只是開發檢查。
# 聊天和關心（`SmallTalk`）

- 打字進來先看是不是聊天：打招呼、謝謝、再見、你是誰、你會什麼。這些是**寫好的固定句子**，每句都標明不是大腦想的。
- 話裡有傷害自己的意思時，最先處理，不送給任何模型或雲端，回答關心和台灣的求助電話（1925、1995、1980、119、110）。寧可多關心一次，不要漏。即興工作室的對話裡也一樣會回，但那裡的話本來就會送給接上的 AI。
- 「弹得难过一点」是音樂，不是心情；「你好，加一轨钢琴」仍然是指令。
- 其他聊天，小助手還不會：會老實說，並告訴使用者可以問「你会什么」。

# M6f assistant help chat

M6f adds a scrollable assistant transcript and a free, offline help catalog in
`core/agent/HelpKnowledge`. It classifies obvious questions before plan parsing
and answers supported topics (recording, import, MIDI, mixing, effects, export,
save/recovery, MCP, and local/cloud models). Unknown questions list the topics.
Project edits continue through the existing plan preview and Apply flow.

When cloud is enabled, questions use a free-form cloud answer. Otherwise,
questions with a known offline topic use the catalog and can show a suggested
command button. Pressing it submits the text through `previewAiRequest`, so it
still requires the regular preview and Apply. Unknown questions use a cloud
model when enabled; the request is cancellable and counted by
`CloudUsageLedger`. It receives the project JSON summary and no audio or file
paths. Local-model free-form question answering remains incomplete: the local
planner currently emits validated plans only.

## MCP MIDI clip tools

`add_midi_clip` creates an empty MIDI clip on an existing instrument track. It takes `track` or `track_name`, plus `start_beat` and `length_beats` (project beats). `get_project` includes the `midi_clips` array with each clip ID so a client can address it. `add_notes` adds one note using `clip_id`, `pitch`, `start_beat`, `length_beats`, and `velocity`; note beats are relative to the clip content. `remove_notes` removes the note identified by `clip_id`, `pitch`, and `start_beat`. `get_clip_notes` returns the note pitch, relative start, length, and velocity without approval. Changes use the existing MIDI commands and go through the standard preview, approval, and CommandBus undo path.

## 核准後執行的 MCP 動作

`tools/list` 現在也包含需核准的動作工具。單一動作會先顯示在 AI Studio，等待使用者按 Apply（或開啟 `--playtest-auto-approve`），再執行；成功與拒絕原因都會回傳。它們不建立 Command，也不新增 undo transaction。

- `undo`、`redo`：使用 CommandBus；錄音或 transaction 期間拒絕，沒有對應歷史時回報原因。
- `export_wav`：需要絕對 `path` 與已存在的 `directory`；輸出必須是該資料夾的直接子檔、`.wav` 副檔名，且不能覆蓋現有檔案或寫入 Windows 系統／程式目錄。例如 `{ "path": "D:/Exports/song.wav", "directory": "D:/Exports" }`。
- `new_project`、`open_project`：目前專案有未存檔改動時拒絕。`open_project` 的 `path` 是絕對專案路徑。
- `save_project`：省略 `path` 存回目前專案；提供新絕對路徑時只接受尚不存在的位置。

桌面專案生命週期由 `AppController` 注入 `ProjectActions` 回呼，agent core 不依賴 desktop app。動作的預覽會顯示工具名與參數。`propose_change` 仍只接受可撤銷的 Command 工具。
