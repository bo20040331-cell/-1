# 路線圖

依藍圖 v0.2 第 9 節。一人開發、每週約 10 小時；每個任務 1 到 2 週，里程碑超過 4 週未完成就重新切分。

| 階段 | 內容 | 狀態 |
|---|---|---|
| **M0a** | CMake、JUCE＋Tracktion Engine（鎖定版本）、Windows 空視窗、Catch2、Windows CI | 程式完成；Windows CI 通過（建置、測試、啟動冒煙測試）；待開發者在 Windows 實機驗收 |
| M0b | Transport Bar、工作區切換、CommandBus、專案格式基本測試、macOS CI 編譯檢查 | 未開始 |
| M1 | 引擎整合：專案模型包裝 Edit、CommandBus 對應 Edit 與 Undo、.aurora 存讀檔、自動存檔 | 未開始 |
| M2 | Multitrack UI | 未開始 |
| M3 | MIDI UI、內建音源 | 未開始 |
| M4 | Mixer UI、效果器、Automation、VST3 | 未開始 |
| M5 | AI Integration（MVP 只做本機 BPM／Key 分析） | 未開始 |
| M6 | AI Agent（不在 MVP） | 未開始 |
| M7 | 跨平台與產品化（不在 MVP） | 未開始 |

**MVP（v0.1）**：只做 Windows；多軌錄音剪輯、MIDI、基本混音、專案存讀與自動存檔、輸出 WAV、本機 BPM／Key 分析。

## M0a 交付紀錄

- 已完成：CMake 工程與預設（presets）、JUCE／Tracktion Engine／Catch2 版本鎖定、可啟動的 AURORA 視窗（建立 Tracktion Engine 並在狀態列顯示音訊裝置）、`--smoke-test`、`aurora_foundation` 模組與單元測試、Windows CI、AGENTS.md、本文件群。
- 驗證方式：雲端 Linux 編譯並執行測試與冒煙測試（僅開發檢查用）；Windows CI（GitHub Actions windows-latest）建置、3/3 測試與冒煙測試通過。尚未在開發者的 Windows 電腦上實機驗收。
- 尚未完成（屬於 M0b）：主選單、Transport Bar、Play／Stop、BPM 顯示、Arrange／Mixer／AI Studio 工作區、CommandBus、專案格式測試、macOS CI、docs/BUILD_MACOS.md、docs/BUILD_IPADOS.md。
