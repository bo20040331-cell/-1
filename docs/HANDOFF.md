# Handoff

## MCP 工具擴充

新增 `add_midi_clip`、`add_notes`、`remove_notes`、`get_clip_notes`。`get_project` 現在也回傳 MIDI clip 的 ID、軌道、起點與長度，供後續工具使用。前三個修改工具皆先提議並等候核准，再透過既有 MIDI Command 與 CommandBus 執行；唯讀工具標記 `modifiesProject=false`。新增測試覆蓋工具登錄數、clip/note 新增、讀取、移除及 undo。

試用方式：先新增 instrument track，再呼叫 `add_midi_clip`；從 `get_project.midi_clips` 取得 `clip_id`，呼叫 `add_notes` 後用 `get_clip_notes` 檢查，最後以 `remove_notes` 移除。每個修改工具都會走一般提議核准流程。

已知限制：每次 `add_notes` / `remove_notes` 操作一個音符。`new_project`、`save_project`、`open_project`、`undo`、`redo`、volume/pan、匯入與匯出尚未新增。現有 Tool API 僅能將修改工具轉成可撤銷 Command；專案替換/存檔及歷史堆疊操作沒有可安全套用的 Command 抽象，未直接繞過該路徑。依任務環境說明，本機缺少 cmake/cl，未能編譯或執行測試；Windows 與 macOS 編譯結果均未驗證。
