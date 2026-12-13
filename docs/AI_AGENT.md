# AI 助手（M6）

AURORA 的 AI 助手讓使用者用一句話操作 DAW，例如「把第二軌靜音，然後把速度設為 90」。
它遵守 AGENTS.md §3／§6：AI 不直接改音訊、不執行任意程式碼；**每個修改都是既有的 Command**，
經 CommandBus 驗證與執行，使用者**同意後才執行**，整組修改是**一個 Undo 步驟**。

## 分塊

| 塊 | 內容 | 狀態 |
|---|---|---|
| M6a | 助手核心（`core/agent`）、離線規則解析、操作專案的工具（`core/agent/daw`） | 完成，已合併（PR #12） |
| M6b | AI Studio 的助手面板（`AssistantPanel`，放在 M5 的 AIStudioView 分析面板下方）：輸入一句話 → 看步驟 → Apply／Cancel → Undo AI change | 進行中（PR 審查中） |
| M6c | MCP 伺服器（標準 MCP，stdio）：任何支援 MCP 的用戶端（Claude Desktop、OpenCode 等，可接免費模型）都能用同一套工具操作 AURORA；修改仍需使用者在 AURORA 裡按 Apply | 未開始 |
| M6d | 本機小模型：規則聽不懂時，交給本機的小型語言模型產生 Plan（離線、免費；模型授權須與 AGPLv3 相容） | 未開始 |
| M6e | 雲端模型：仍然太複雜時，用使用者自己的 API key 送到雲端（只送指令與必要的軌道資訊，不送音訊），可設每月上限 | 未開始 |
| 之後 | M4（混音器、效果器）合併後註冊 `set_track_volume`、`add_effect` 等工具；M5 合併後註冊唯讀的 BPM／Key 分析工具 | 未開始 |

**三層理解（省錢）**：一句話先給免費的內建規則（M6a）；聽不懂才交給本機小模型（M6d）；還是不行才用雲端（M6e）。
三層產生的都是同一種 `Plan`，之後的檢查、預覽、同意、Undo 完全相同。

AI 模型（本機或雲端 LLM）不在 M6a：規則解析器先讓助手離線可用；之後的模型或 MCP 用戶端只要產生同樣的 `Plan`（JSON）即可。
Model Manager、ONNX、背景工作佇列屬於 M5（`core/analysis`），M6 不重複實作。

## 模組

```
aurora_agent (core/agent)          純 C++20＋nlohmann/json，不依賴 JUCE／Tracktion
├── ToolRegistry.h                 Tool／ToolSpec／ToolParameter、ToolRegistry
├── Plan.h                         PlanStep、Plan（toJson／fromJson）
├── Agent.h                        PendingChange、ExecutionReport、Agent
└── RuleBasedIntentParser.h        一句話 → Plan（中文／英文）

aurora_agent_daw (core/agent/daw)  連結 aurora::engine；只用 EditSession／ProjectDocument 的公開介面，不 include Tracktion
└── DawTools.h                     registerDawTools()、resolveTrack()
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
| `get_project`（唯讀） | 無 | 回傳名稱、tempo、拍號、總音量、長度、軌道清單（編號、名稱、種類、靜音、獨奏、片段數） |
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
| 給第二軌加混響／延遲／壓縮／EQ | `add_effect`（M4 合併後才有此工具） |
| 把專案改名為「夏天」、rename the project to Summer | `rename_project` |

- 軌道：「第二軌」「第 2 條軌」「軌道 2」「track 2」，或引號中的名稱（「"Vocal" 軌」、`track "Vocal"`）。中文數字一到九百九十九、「兩」、「負」都可以；「一點」「一些」「一下」不當成數字 1。
- 「去掉／刪除 … 混響」這類**移除效果器**的說法一律拒絕，絕不會被當成刪除音軌。
- **刪除整條音軌**只在句子明確只說這件事時才做（「刪除第二軌」「請把第二軌刪掉」「delete track 2」）。有否定（別、不要、don't）或提到軌上的其他東西（「把第二軌上的人聲去掉」）一律拒絕並說明。
- 數字大到超出範圍時不會溢位：工具參數的整數必須在 int 範圍內，解析器把過大的數字限制成一定會被檢查拒絕的值。
- 聽不懂、沒說是哪一軌、或需要的工具還沒註冊時，回傳清楚的訊息（中文請求用中文，否則英文），不產生任何步驟。

## 助手面板（M6b）

AI Studio 分頁是 `AssistantPanel`（獨立的 Component；M5 的 AIStudioView 完成後會放在其中一區）。

- 輸入一句話，按 Enter 或 **Preview**：`AppController::previewAiRequest` 用規則解析並 `Agent::prepare`，面板列出步驟（要靠前面步驟的會註明「執行時再檢查」）。**專案不會改變。**
- **Apply**：`applyAiChange` 先結束推桿拖動，錄音中則拒絕；再 `Agent::approve`。成功後顯示「Done」，整組是一個 Undo 步驟；失敗則顯示原因，專案不變。
- **Cancel**：丟掉預覽。
- **Undo AI change**：只有最後一步仍是 AI 的修改時可按（一般的 Ctrl+Z 也可以）。
- 預覽之後只要專案有任何改變（手動修改、Undo、開新專案），預覽自動清除並提示重新 Preview。
- 冒煙測試會實際走一遍：預覽不改專案、Apply 是一個 Undo 步驟、Undo AI change、聽不懂的句子、過期的預覽不能套用；設定 `AURORA_SMOKE_SCREENSHOT` 時另存 `-ai.png` 截圖。

## 執行緒

全部在訊息（UI）執行緒執行，和 CommandBus 一樣。助手不碰音訊執行緒；工具只建立命令，命令由 CommandBus 執行。

## 測試

- `tests/agent/AgentTests.cpp`（`aurora_tests`）：參數檢查、JSON Schema、計畫 JSON 往返、prepare／approve／回復／撤銷、預覽過期、交易中拒絕、唯讀工具。
- `tests/agent/IntentParserTests.cpp`（`aurora_tests`）：中英文說法、中文數字、多段與沿用軌道、拒絕情況。
- `tests/engine/AgentDawToolsTests.cpp`（`aurora_engine_tests`）：在真正的 EditSession／ProjectDocument 上，一句話 → 一個 Undo 步驟、`get_project`、相對變化與範圍、軌道名稱、錯誤訊息、執行中失敗整組回復。

## 目前的限制

- 只懂固定說法；不支援「所有軌」「最後一軌」、一次指定多條軌（「第二軌和第三軌」）。
- 尚無 MCP（M6c）與語言模型（M6d／M6e）。
- 尚未在開發者的 Windows 電腦上實機試用；雲端 Linux 編譯與測試只是開發檢查。
