# 架構（M4a 現況，M3b–M4a 尚在本機分支）

本文件描述**目前程式碼實際存在**的結構。目標架構見藍圖 v0.2 第 4 節；模組在真正開始開發時才建立。

## 模組

```
AuroraDesktop (apps/desktop)            JUCE GUI 應用程式，輸出 AURORA.exe
├── AuroraApplication (Main.cpp)        生命週期與擁有權；--smoke-test
├── AppController                       選單、快捷鍵、檔案開存、Undo/Redo、播放、匯入音訊、工作區切換
│                                       把使用者操作轉成 Command，交給 ProjectDocument 執行
├── MainComponent                       版面：TransportBar／WorkspaceTabs／狀態列（只負責顯示）
├── TransportBar                        Play/Stop、播放位置、BPM（雙擊編輯）、拍號
├── WorkspaceTabs                       Arrange（多軌時間軸）、Compose（鋼琴卷簾）、Mix（混音器）、AI Studio
├── ArrangeView                         多軌時間軸：音軌標頭（M/S/X）、小節尺規、片段與波形、播放線、縮放捲動（M2a）；
│                                       選取、拖曳移動、拖邊修剪、吸附拍子、拖入檔案（M2b，拖動中只顯示預覽，放開才送出一個命令）；
│                                       只負責顯示，使用者操作經回呼交給 AppController 轉成命令；波形用 JUCE AudioThumbnail（背景執行緒讀檔）
├── AssistantPanel                      AI 助手的狀態（M6b；對話畫面是小球上方的 AssistantPopup），以及 AI Studio 裡被點選星球的設定（名字、放哪個 AI、該 AI 的連線）
├── PianoRollView                       Compose 的鋼琴卷簾（M3a）：一個 MIDI 片段的音符，加／選／移／改長度／刪除；只負責顯示，放開滑鼠才回報一個改動
├── AIStudioView                        AI Studio 工作區（M5b）：AnalysisPanel（每個音訊片段的速度／調性、Analyse、Analyse All、Use Tempo）；上方是 AgentSky：每顆星球（PlanetButton，和大球同一種玻璃球，顏色與星環由星球 id 隨機生成）放一個 AI，名單在 PlanetList，已接上的也出現在 HomeScreen
├── VoiceChat                           用說的：麥克風 → 切句子（aurora::voice）→ 本機語音程式 → 對話 → 念出來（見 AI_AGENT.md「用說的」）
├── ClipAnalyser                        M5b 背景分析執行緒：讀片段聲音（decodeMonoAudio）→ estimateTempo／estimateKey → 交回 UI 執行緒存進 ClipAnalysisStore
├── MixView                             Mix 工作區（M4a）：每軌推桿、聲像、M／S、電平表，總輸出；拖動以交易包成一個 Undo 步驟
├── AudioSettingsDialog                 輸出裝置、取樣率、緩衝區大小
├── Theme                               深色 LookAndFeel 與色彩
└── SmokeTest                           CI 用的啟動測試計時器

aurora_engine (core/engine)             Tracktion 整合邊界：AURORA 中唯一 include Tracktion 的模組（見 AUDIO_ENGINE.md）
├── EngineHost                          擁有唯一的 tracktion::Engine；對外提供音訊裝置（JUCE AudioDeviceManager）與狀態文字；M4d：VST3 掃描（另一個行程）、已知插件清單、插件視窗
├── EditSession                         包裝目前專案的 tracktion::Edit：Transport、自動停止、片段、Tempo、離線渲染峰值；
│                                       實作 ProjectContent（edit.tracktionedit＋audio/、自動存檔快照）
├── AudioClipCommands                   Import／Move／Trim／Split／DeleteClip（可 Undo，音訊與 MIDI 片段共用）
├── MidiCommands                        CreateMidiClip、Add／Delete／ChangeNotes（可 Undo，見 MIDI_ENGINE.md）
├── TrackCommands                       Add／DeleteTrack（音訊或樂器音軌）、SetTrackFlag（靜音／獨奏），可 Undo
├── AudioFileDecoding                   decodeMonoAudio：讀聲音檔的一段並混成單聲道（M5b，只用 JUCE，可在背景執行緒呼叫）
├── MidiFileIO                          讀寫 Standard MIDI File（M3c，只用 JUCE）
└── MixerCommands                       SetMasterVolume／SetTrackVolume／SetTrackPanCommand

aurora_agent_daw (core/agent/daw)       AI 助手操作真正專案的工具（M6a）：get_project 與 8 個修改工具，
                                        每個修改工具都只是建立既有的命令（Project／Track／Mixer），只用 EditSession 的公開介面
                                        （見 AI_AGENT.md）

aurora_agent (core/agent)               純 C++20＋nlohmann/json，AI 助手核心（M6a）
├── ToolRegistry                        工具清單：名稱、說明、參數規格（可輸出 JSON Schema）、參數檢查
├── Plan                                一次請求的步驟清單（可轉成／讀自 JSON）
├── Agent                               檢查 → 使用者同意 → 在一個 CommandBus 交易中執行（一次 Undo）→ 可撤銷
├── RuleBasedIntentParser               不需要 AI 模型的離線規則解析：中文／英文一句話 → Plan
└── McpServer                           MCP（JSON-RPC）處理：工具清單、唯讀工具、修改提議交給使用者同意（M6c）

aurora_agent_llm (core/agent/llm)       本機小模型（M6d）：唯一連結 llama.cpp 的模組，把一句話變成 Plan（背景執行緒）；
                                        可用 -DAURORA_WITH_LOCAL_LLM=OFF 關閉。模型下載與檢查在 core/agent/daw 的 LocalModelStore；
                                        雲端模型（M6e）：core/agent 的 CloudModel（請求／回答／每月上限）＋ core/agent/daw 的 CloudModelClient（HTTPS）

aurora-mcp (apps/mcp-bridge)            AI 應用程式啟動的小程式：MCP stdin/stdout ⇄ 本機 socket ⇄ AURORA（McpSocketServer，在 core/agent/daw）

aurora_body (core/body)                 訊框、節拍時鐘、排程、試聽、跟拍鼓手（純 C++；大腦介面在 BeatSource.h）；aurora_body_server 是只綁 127.0.0.1 的連線，AppController 擁有它。見 docs/BODY_LINK.md。

aurora_hand (core/hand)                 手的形狀 → 游標、按、拖（純 C++）；aurora_hand_vision 在相機畫面裡認最多兩隻手（見 HAND_CONTROL.md）

aurora_jam (core/jam)                   光琴：會聽、會接話的四個樂手與聲音合成（純 C++，不綁平台；見 LIGHT_INSTRUMENT.md）

aurora_project (core/project)           純 C++20
├── ProjectSettings                     名稱、Tempo、拍號、取樣率與驗證規則
├── ProjectCommands                     SetTempo／SetTimeSignature／RenameProject
├── ProjectFile                         .aurora/project.json 讀寫（見 PROJECT_FORMAT.md）
├── ProjectContent                      介面：存在 project.json 旁邊的內容（Edit＋audio/），由 core/engine 實作
├── ProjectDocument                     目前開啟的專案：設定＋CommandBus＋檔案位置＋未存檔狀態；存檔／開檔時一併處理 ProjectContent
└── Autosave                            自動存檔槽：快照寫入、當機後還原、刪除

aurora_analysis (core/analysis)         純 C++20，不依賴其他 AURORA 模組（M5a，見 AUDIO_ANALYSIS.md）
├── estimateTempo                       速度（BPM）偵測
├── estimateKey                         調性偵測
└── ClipAnalysisStore                   每個片段的分析結果（依片段目前播放的檔案範圍；修剪後視為未分析），只在 UI 執行緒使用

aurora_theory (core/theory)             純 C++20＋nlohmann/json，不依賴其他 AURORA 模組（見 THEORY.md）
├── Note／Clip／TimeSignature            以拍為單位的音符與片段；拍、小節、秒換算
├── Key／spellPitch／scaleDegree         依調性拼寫音名（Eb 不寫 D#）、級數
├── detectKey／refineMinorForm          從音符判斷調性（Krumhansl–Kessler＋旋律線索）與小調種類
└── validateClip／parseClipJson／緊湊文字   片段驗證、JSON 讀入前把關、可來回轉換的文字格式

aurora_commands (core/commands)         純 C++20
├── Command                             validate／apply／revert 介面
└── CommandBus                          驗證、Undo/Redo、交易、變更通知

aurora_foundation (core/foundation)     純 C++20
├── BuildInfo                           版本與鎖定的相依版本
└── Result                              成功／失敗＋原因

aurora_tests (tests)                    Catch2，純 C++ 模組的測試（不需 JUCE），含 AI 助手核心與規則解析
aurora_engine_tests (tests/engine)      Catch2，用真正的 Tracktion Engine 測 EditSession 與命令（離線渲染，不需音訊裝置）
```

相依方向：`apps/desktop → core/engine → core/project → core/commands → core/foundation`；AI 助手：`core/agent/daw → core/engine＋core/agent → core/commands`（`core/agent` 本身不依賴 engine 與 JUCE）。

- **Tracktion**：只有 `core/engine` 的 `.cpp` 會 include。公開標頭完全不出現 Tracktion 型別：`EngineHost` 與 `EditSession` 以不透明的 `Impl` 持有 Tracktion 物件（定義在 `.cpp`；`src/EngineHostImpl.h` 只有前置宣告），對外介面只用 AURORA、JUCE 與標準型別（例如片段 id 是 `ClipId`＝`uint64_t`）。桌面程式不直接使用任何 Tracktion 型別。
- **`core/theory`** 獨立於其他模組（標準函式庫＋nlohmann/json），離線、可重現；會配置記憶體，不可在音訊執行緒呼叫。目前還沒有其他模組呼叫它，接到 AI 助手與 Compose 工作區是下一步。
- **`core/analysis`** 獨立於其他模組（只用標準函式庫），之後由 `core/engine`／桌面程式在背景執行緒呼叫；不可在音訊執行緒呼叫。
- **JUCE**：桌面程式本身是 JUCE GUI 程式，大量使用 JUCE；`core/engine` 也使用 JUCE。`core/foundation`、`core/commands`、`core/project`、`core/agent` 不依賴 JUCE，所以 `aurora_tests` 不必編譯 JUCE。
- JUCE 與 Tracktion 的模組原始碼只在 `aurora_engine` 這個靜態函式庫裡編譯一次，桌面程式與引擎測試連結它。

## Command API

專案的**唯一修改入口**是 `Command`，經由 `CommandBus` 執行：

1. `validate()`：檢查參數，不改任何東西。失敗就整個拒絕。
2. `apply()`：套用；要嘛完整成功，要嘛回報失敗且不留下變更。
3. `revert()`：還原到 apply 之前，用於 Undo 與交易回復。

- 每個成功的命令是一個 Undo 步驟；`beginTransaction`／`commitTransaction` 之間的命令合併成一個步驟。
- 交易進行中（例如拖動推桿）已套用的變更也算「未存檔」；交易進行中 `ProjectDocument` 拒絕存檔、另存、開檔，New 會丟棄交易。UI 在執行任何選單命令、快捷鍵、關閉詢問、自動存檔前，先把推桿的交易提交（`AppController::finishPendingEdit`）。
- 交易中任何命令失敗，已套用的命令會依反向順序全部還原（藍圖 14 節「AI Agent 的交易式修改」）。
- 新命令會清空 Redo；Undo 歷史上限 200 步。
- `getHistoryPosition()` 讓 `ProjectDocument` 判斷是否有未存檔變更：Undo 回到存檔時的狀態即視為未修改。
- 只能在訊息（UI）執行緒使用，**不可在音訊執行緒呼叫**。

UI 不直接改 `ProjectSettings`；之後的 AI Agent 也只能送出 Command。從 M1a 起，`ImportAudioClipCommand` 透過 `EditSession` 修改 Tracktion `Edit`，同樣走 `CommandBus`，所以匯入也能 Undo/Redo。M1c 的 `SetMasterVolumeCommand` 也一樣；推桿拖動用交易包起來，一次拖動是一個 Undo 步驟。M1d 的錄音也一樣：Tracktion 先錄到暫時音軌，停止後移除暫時音軌，再以 `ImportAudioClipCommand` 加入（交易「Record」）。Tracktion 自己的 Undo 歷史不使用，每次變更後清空。

## 設計決定

- **Tracktion Engine 只透過包裝層使用。** `EngineHost` 建立引擎，`EditSession` 包裝 Edit；UI 只呼叫這兩個類別。
- **能不依賴 JUCE 的程式放在 `core/`，保持純 C++。** 測試快，也方便日後給 iPad 共用。
- **JSON 使用 nlohmann/json**（MIT）。`core/project` 只在內部使用；`core/agent` 的公開標頭用它表示工具參數與計畫（AI 用戶端與 MCP 都以 JSON 溝通，見 AI_AGENT.md）。
- **路徑一律以 UTF-8 轉換**（`ProjectFile::pathFromUtf8`），避免 Windows 上中文路徑變成亂碼。
- **相依套件以 CMake FetchContent 下載並鎖定版本**（`cmake/AuroraDependencies.cmake`）。
- **MSVC 使用靜態執行階段（/MT）**，與 Tracktion Engine 官方範例一致。

## 執行緒

AURORA 的程式碼只在訊息（UI）執行緒執行。播放時 Tracktion 在自己的音訊執行緒處理聲音；AURORA 沒有任何程式在音訊執行緒中執行，也不等待它。播放位置由 UI 執行緒的計時器（每秒 30 次）讀取 Transport 顯示；同一個計時器每 60 秒檢查是否需要自動存檔。速度／調性分析（M5b）在 `ClipAnalyser` 自己的背景執行緒進行（讀檔與計算），結果放進有鎖保護的佇列，UI 計時器取出後存進 `ClipAnalysisStore`；分析期間不碰 Edit，也不碰音訊執行緒，開新專案或開檔時取消。存檔、開檔、自動存檔都在 UI 執行緒同步完成（大型聲音檔複製時介面會短暫停頓，之後改為背景工作）。

## 目前的限制（誠實標記）

- 時間軸只能一次選一個片段；沒有複製貼上、淡入淡出、片段音量。
- 錄音只能錄到新音軌，沒有輸入監聽與電平表。
- 離線渲染（輸出 WAV 與測試）在 UI 執行緒上同步完成，沒有進度視窗，也不能取消。
