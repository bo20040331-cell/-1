# Handoff

## MCP 工具擴充

新增 `add_midi_clip`、`add_notes`、`remove_notes`、`get_clip_notes`、`set_track_volume`、`set_track_pan`、`import_audio`。`get_project` 現在也回傳 MIDI clip 的 ID、軌道、起點與長度，供後續工具使用。所有修改工具先提議並等候核准，再透過既有 Command 與 CommandBus 執行；唯讀工具標記 `modifiesProject=false`。測試涵蓋工具登錄、音量／聲像、音檔匯入，以及 MIDI clip/note 操作與 undo。

試用方式：新增 track 後，以 `set_track_volume` 傳 `{ "track": 1, "db": -6 }`，以 `set_track_pan` 傳 `{ "track": 1, "pan": 0.5 }`；用 `import_audio` 傳 `{ "path": "C:/audio/example.wav" }`。三者都走一般提議核准流程並可用一般 Undo 還原。MIDI 試法：先新增 instrument track，再呼叫 `add_midi_clip`；從 `get_project.midi_clips` 取得 `clip_id`，呼叫 `add_notes` 後用 `get_clip_notes` 檢查，最後以 `remove_notes` 移除。

已知限制：每次 `add_notes` / `remove_notes` 操作一個音符。`undo` / `redo` 不在工具清單內：`Agent::approve()` 會先開啟 CommandBus transaction，而 `CommandBus::undo()` / `redo()` 只能安全地操作 transaction 外的歷史；把它們包成普通 command 會造成歷史遞迴或交易語意錯誤。`export_wav` 也未加入：`Tool` 只支援只讀 JSON 回覆或產生可撤銷 Command，沒有核准後執行非專案操作的回呼；此外目前沒有呼叫者授權的匯出根目錄可供路徑限制。`new_project`、`save_project`、`open_project` 未加入：MCP 的 `registerDawTools()` 只接收 `EditSession` 與 `ProjectDocument`，沒有 `AppController`；`AppController::createNewProject()`、`openProjectWithChooser()`、`saveProjectThen()` 是 private，且新建／開啟由 UI chooser 與存檔提示流程控制。現有 `Tool` / `Agent` 沒有可把此桌面操作納入核准與未存檔保護的介面。未繞過這些邊界。

依任務環境說明，本機無法編譯；新增測試已寫入但未執行。MSVC 與 Clang 編譯結果均未驗證。

## MCP 核准後執行動作

新增 `undo`、`redo`、`export_wav`、`new_project`、`open_project`、`save_project`。它們沿用提議與核准 UI（包含 playtest auto-approve），但由 `Agent` 直接執行 action 回呼，不產生 Command 或 transaction。錄音或 transaction 中拒絕 undo/redo；新建／開啟遇到未存檔變更拒絕；匯出只允許寫入呼叫者指定的既有資料夾中的新 `.wav` 檔；存檔只允許原位置或新路徑。專案流程透過 `ProjectActions` 由 AppController 注入。
