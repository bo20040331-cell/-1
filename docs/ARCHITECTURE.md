# 架構（M0b 現況）

本文件描述**目前程式碼實際存在**的結構。目標架構見藍圖 v0.2 第 4 節；模組在真正開始開發時才建立。

## 模組

```
AuroraDesktop (apps/desktop)            JUCE GUI 應用程式，輸出 AURORA.exe
├── AuroraApplication (Main.cpp)        生命週期與擁有權；--smoke-test
├── AppController                       選單、快捷鍵、檔案開存、Undo/Redo、Transport 狀態、工作區切換
│                                       把使用者操作轉成 Command，交給 ProjectDocument 執行
├── MainComponent                       版面：TransportBar／WorkspaceTabs／狀態列（只負責顯示）
├── TransportBar                        Play/Stop、BPM（雙擊編輯）、拍號
├── WorkspaceTabs                       Arrange、Compose、Mix、AI Studio
├── EngineHost                          擁有唯一的 tracktion::Engine
├── Theme                               深色 LookAndFeel 與色彩
└── SmokeTest                           CI 用的啟動測試計時器

aurora_project (core/project)           純 C++20
├── ProjectSettings                     名稱、Tempo、拍號、取樣率與驗證規則
├── ProjectCommands                     SetTempo／SetTimeSignature／RenameProject
├── ProjectFile                         .aurora/project.json 讀寫（見 PROJECT_FORMAT.md）
└── ProjectDocument                     目前開啟的專案：設定＋CommandBus＋檔案位置＋未存檔狀態

aurora_commands (core/commands)         純 C++20
├── Command                             validate／apply／revert 介面
└── CommandBus                          驗證、Undo/Redo、交易、變更通知

aurora_foundation (core/foundation)     純 C++20
├── BuildInfo                           版本與鎖定的相依版本
└── Result                              成功／失敗＋原因

aurora_tests (tests)                    Catch2，對應 core/ 的每個模組
```

相依方向：`apps/desktop → core/project → core/commands → core/foundation`。`core/` 不依賴 JUCE、Tracktion 或 `apps/`，所以測試不必編譯 JUCE。

## Command API

專案的**唯一修改入口**是 `Command`，經由 `CommandBus` 執行：

1. `validate()`：檢查參數，不改任何東西。失敗就整個拒絕。
2. `apply()`：套用；要嘛完整成功，要嘛回報失敗且不留下變更。
3. `revert()`：還原到 apply 之前，用於 Undo 與交易回復。

- 每個成功的命令是一個 Undo 步驟；`beginTransaction`／`commitTransaction` 之間的命令合併成一個步驟。
- 交易中任何命令失敗，已套用的命令會依反向順序全部還原（藍圖 14 節「AI Agent 的交易式修改」）。
- 新命令會清空 Redo；Undo 歷史上限 200 步。
- `getHistoryPosition()` 讓 `ProjectDocument` 判斷是否有未存檔變更：Undo 回到存檔時的狀態即視為未修改。
- 只能在訊息（UI）執行緒使用，**不可在音訊執行緒呼叫**。

UI 不直接改 `ProjectSettings`；之後的 AI Agent 也只能送出 Command。M1 起命令會改為操作 Tracktion `Edit`，介面不變。

## 設計決定

- **Tracktion Engine 只透過包裝層使用。** 目前唯一入口是 `EngineHost`。
- **能不依賴 JUCE 的程式放在 `core/`，保持純 C++。** 測試快，也方便日後給 iPad 共用。
- **JSON 使用 nlohmann/json**（MIT），只在 `core/project` 內部使用，不出現在公開標頭。
- **路徑一律以 UTF-8 轉換**（`ProjectFile::pathFromUtf8`），避免 Windows 上中文路徑變成亂碼。
- **相依套件以 CMake FetchContent 下載並鎖定版本**（`cmake/AuroraDependencies.cmake`）。
- **MSVC 使用靜態執行階段（/MT）**，與 Tracktion Engine 官方範例一致。

## 執行緒

目前只有訊息（UI）執行緒會執行 AURORA 的程式碼。Tracktion／JUCE 的音訊裝置會自行建立音訊執行緒，但 AURORA 尚未在其中執行任何程式。

## 目前的限制（誠實標記）

- **Play/Stop 只切換介面狀態，還沒有聲音。** 播放在 M1 接上 Tracktion Edit 的 Transport。
- 四個工作區目前是說明頁，內容在 M2–M5 加入。
