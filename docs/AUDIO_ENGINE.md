# 音訊引擎（M1b 現況）

AURORA 不自己寫 DAW 引擎，而是使用 Tracktion Engine（版本鎖定在 `cmake/AuroraDependencies.cmake`）。本文件說明 AURORA 如何包裝它。

## 模組：`core/engine`（`aurora_engine` 靜態函式庫）

唯一可以 include Tracktion 的 AURORA 模組，而且只在 `.cpp` 檔中 include。私有的 `src/EngineHostImpl.h` 只有前置宣告，讓 `EditSession` 取得 `EngineHost` 擁有的 Engine。公開標頭完全不出現 Tracktion 型別（不透明的 `Impl`），對外只用 AURORA、JUCE 與標準型別，所以桌面程式與測試不會直接依賴 Tracktion。JUCE 與 Tracktion 的模組只在這裡編譯一次，桌面程式與引擎測試只連結 `aurora::engine`。

| 類別 | 責任 |
|---|---|
| `EngineHost` | 建立並擁有整個程序唯一的 `tracktion::Engine`（AGENTS.md §12）。提供 `describeAudioDevice()` 給狀態列、`getAudioDeviceManager()`（JUCE 型別）給音訊設定視窗與裝置變更通知；Tracktion Engine 本身只能經由私有的 `EngineHostAccess`（`src/EngineHostImpl.h`）取得。安裝 `AuroraUIBehaviour`：Tracktion 的長時間工作（離線渲染等）在呼叫的執行緒上同步跑完，沒有進度視窗。 |
| `EditSession` | 包裝目前專案的 `tracktion::Edit`。Transport（`play`／`stop`／`isPlaying`／位置、`playFromStartIfAtEnd`、`stopIfPastEnd`）、`measureOutputPeak`（離線渲染峰值）、`applySettings`（Tempo、拍號）、片段查詢（`getAudioClips`、`getContentEndSeconds`），以及只給命令呼叫的 `insertAudioClip`／`removeAudioClip`。`reset()` 換成空的 Edit（新建、開啟專案時）。 |
| `ImportAudioClipCommand` | 命令名稱 `import_audio`。驗證檔案存在、是引擎讀得懂的音訊、起點 ≥ 0；`apply()` 在最後面加一條新音軌並放入整個檔案；`revert()` 移除該片段與變空的音軌。 |

## 規則

- **只有訊息（UI）執行緒呼叫 `EditSession`。** Tracktion 在自己的音訊執行緒播放；AURORA 沒有程式在音訊執行緒中執行，也不等待它（AGENTS.md §4）。
- **內容變更只經由 Command。** `insertAudioClip`／`removeAudioClip` 只由命令呼叫，因此匯入可 Undo/Redo，之後 AI 也只能送命令。
- **Undo 只用 AURORA 的 `CommandBus`。** Edit 建立時只保留 1 層 Tracktion Undo，每次變更後清空，避免兩套 Undo 互相干擾。
- **Tempo、拍號以 `ProjectSettings` 為準。** `AppController` 在專案每次變更（含 Undo/Redo）後呼叫 `applySettings`，把值複製到 Edit。
- **開著的 Edit 一律使用絕對路徑；只有寫出去的 `edit.tracktionedit` 使用相對路徑。** 細節見 PROJECT_FORMAT.md。
- **存檔與開檔（`ProjectContent`）**：`saveContent` 在 Edit 狀態的**副本**上改寫路徑、複製聲音（相同內容沿用）、原子寫入 `edit.tracktionedit`，開著的 Edit 完全不變，所以存檔不需要經過 CommandBus；`loadContent` 先讀成新的 Edit（相對路徑轉成絕對路徑），成功才停止並換掉舊的，失敗時舊的照常播放；`writeSnapshot` 寫自動存檔用的副本（絕對路徑、不複製、不改目前的 Edit）。
- **`resolveImportFile`**：匯入命令的 Redo 若原始檔已被刪除，改用上次存檔時複製進專案的檔案。

## 播放（AppController）

- Play/Stop（空白鍵）呼叫 `EditSession::playFromStartIfAtEnd()`／`stop()`；從結尾或結尾之後按 Play 會從頭開始。
- 每秒 30 次的 UI 計時器呼叫 `AppController::updateTransport()`：`EditSession::stopIfPastEnd()` 在播到最後一個片段結尾時自動停止，然後更新 Transport Bar 的位置。
- Go to Start（Home）把位置移回 0。
- File > Audio Settings 開啟 JUCE 的裝置選擇視窗（目前只有輸出；錄音輸入在 M1c）。裝置設定由 Tracktion 的 DeviceManager 自動保存；狀態列在裝置改變時更新。

## 測試

`tests/engine/`（`aurora_engine_tests`，自己的 `main()` 先建立 JUCE 與唯一的 EngineHost，測試結束後依序關閉）：

- 空 Edit、匯入、Undo/Redo、每次匯入一條新音軌、拒絕不存在／非音訊檔／負起點、Tempo 與拍號同步、`reset()`、移動播放位置、播到結尾自動停止、從結尾按 Play 從頭開始。
- **離線渲染**：`measureOutputPeak`（內部用 `tracktion::Renderer::measureStatistics`）渲染 Edit，確認空專案是靜音、匯入 0.5 振幅的正弦波後峰值在 0.3～0.8 之間。這證明聲音確實經過引擎播放路徑，而且不需要音效卡，CI 也能跑。

桌面程式的 `--smoke-test` 另外產生一秒 WAV，經由 UI 命令匯入、播放、停止、播到結尾自動停止、從結尾重新播放、Undo；並檢查 New 與 Open 專案會停止播放、清空 Edit，Open 會套用專案的 Tempo。

## 限制

- 雲端與 CI 都沒有音效卡：能否從喇叭聽到聲音，只能由開發者在 Windows 實機確認。
- 錄音、輸出 WAV、總音量（M1c）尚未完成。
- 存檔時複製大型聲音檔是在 UI 執行緒同步進行，介面會短暫停頓。
