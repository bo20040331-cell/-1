# Handoff

## UI Logic 風外觀

- 將桌面 UI 底色調整為 Logic 風深灰，並集中整理主題色。Arrange 軌道標頭與片段依穩定 track ID 共用十色輪替；片段使用軌道色，保留 MIDI 音符條和音訊波形，鼓組 MIDI 加入細直紋。傳輸列字級縮小，自動確認提示文字恢復可讀繁體中文。
- 修改檔案：`apps/desktop/Source/Theme.h`、`apps/desktop/Source/ArrangeView.cpp`、`apps/desktop/Source/TransportBar.cpp`、`apps/desktop/Source/MainComponent.cpp`、`tests/engine/ThemeTests.cpp`、`tests/CMakeLists.txt`。
- 試用：啟動桌面應用程式，在 Arrange 檢視多條音訊、MIDI 與鼓組軌道，縮放及捲動時間軸，確認片段波形／音符、固定頂部傳輸列與自動確認提示。提示需透過 `--playtest-auto-approve` 顯示。
- 驗證限制：此環境沒有 `cmake` 或 `cl`，無法編譯、執行新增的純函式測試或啟動 UI；指定的 `界面改版方案-v1.md` 也不存在。已做原始碼和 diff 人工檢查，尚未做實機外觀驗證。
- 提交狀態：本機 `git add`／`git commit` 無法建立 worktree 管理目錄的 `index.lock`（Permission denied），因此變更尚未提交；沒有執行 push。
## MCP 工具擴充

新增 `add_midi_clip`、`add_notes`、`remove_notes`、`get_clip_notes`、`set_track_volume`、`set_track_pan`、`import_audio`。`get_project` 現在也回傳 MIDI clip 的 ID、軌道、起點與長度，供後續工具使用。所有修改工具先提議並等候核准，再透過既有 Command 與 CommandBus 執行；唯讀工具標記 `modifiesProject=false`。測試涵蓋工具登錄、音量／聲像、音檔匯入，以及 MIDI clip/note 操作與 undo。

試用方式：新增 track 後，以 `set_track_volume` 傳 `{ "track": 1, "db": -6 }`，以 `set_track_pan` 傳 `{ "track": 1, "pan": 0.5 }`；用 `import_audio` 傳 `{ "path": "C:/audio/example.wav" }`。三者都走一般提議核准流程並可用一般 Undo 還原。MIDI 試法：先新增 instrument track，再呼叫 `add_midi_clip`；從 `get_project.midi_clips` 取得 `clip_id`，呼叫 `add_notes` 後用 `get_clip_notes` 檢查，最後以 `remove_notes` 移除。

已知限制：每次 `add_notes` / `remove_notes` 操作一個音符。`undo` / `redo` 不在工具清單內：`Agent::approve()` 會先開啟 CommandBus transaction，而 `CommandBus::undo()` / `redo()` 只能安全地操作 transaction 外的歷史；把它們包成普通 command 會造成歷史遞迴或交易語意錯誤。`export_wav` 也未加入：`Tool` 只支援只讀 JSON 回覆或產生可撤銷 Command，沒有核准後執行非專案操作的回呼；此外目前沒有呼叫者授權的匯出根目錄可供路徑限制。`new_project`、`save_project`、`open_project` 未加入：MCP 的 `registerDawTools()` 只接收 `EditSession` 與 `ProjectDocument`，沒有 `AppController`；`AppController::createNewProject()`、`openProjectWithChooser()`、`saveProjectThen()` 是 private，且新建／開啟由 UI chooser 與存檔提示流程控制。現有 `Tool` / `Agent` 沒有可把此桌面操作納入核准與未存檔保護的介面。未繞過這些邊界。

依任務環境說明，本機無法編譯；新增測試已寫入但未執行。MSVC 與 Clang 編譯結果均未驗證。

## MCP 核准後執行動作

新增 `undo`、`redo`、`export_wav`、`new_project`、`open_project`、`save_project`。它們沿用提議與核准 UI（包含 playtest auto-approve），但由 `Agent` 直接執行 action 回呼，不產生 Command 或 transaction。錄音或 transaction 中拒絕 undo/redo；新建／開啟遇到未存檔變更拒絕；匯出只允許寫入呼叫者指定的既有資料夾中的新 `.wav` 檔；存檔只允許原位置或新路徑。專案流程透過 `ProjectActions` 由 AppController 注入。


## 即興合奏的身體（假大腦階段）

新增 `core/jam`、`engine::JamSession` 與 Transport > Jam with Drums (Experimental)。目前只有假大腦：數四下後照原速打鼓，不會跟著吉他變速。詳見 docs/JAM.md。尚未在開發者的 Windows 電腦上實機試用。
