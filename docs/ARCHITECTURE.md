# 架構（M0a 現況）

本文件描述**目前程式碼實際存在**的結構。目標架構見藍圖 v0.2 第 4 節；模組在真正開始開發時才建立。

## 目前的模組

```
AuroraDesktop (apps/desktop)          JUCE GUI 應用程式，輸出 AURORA.exe
├── AuroraApplication (Main.cpp)      生命週期：建立 EngineHost → 建立視窗；關閉時反向釋放
├── EngineHost                        擁有唯一的 tracktion::Engine；回報音訊裝置狀態
├── MainWindow / MainComponent        深色空白工作區＋狀態列
└── SmokeTest                         --smoke-test：啟動 2 秒後以結束碼 0 離開（CI 用）

aurora_foundation (core/foundation)   純 C++20，不依賴 JUCE，可快速測試
└── BuildInfo                         產品名稱、版本、鎖定的 JUCE／Tracktion 版本（CMake 產生）

aurora_tests (tests)                  Catch2 單元測試
```

相依方向：`apps/desktop → core/* → （標準函式庫）`。`core/` 底下的模組不得依賴 `apps/`。

## 設計決定

- **Tracktion Engine 只透過包裝層使用。** 目前唯一的入口是 `EngineHost`。M1 起，AURORA 的專案模型與 CommandBus 會包裝 Tracktion 的 `Edit`，UI 與 AI 不直接操作 Tracktion 物件。
- **能不依賴 JUCE 的程式放在 `core/`，且盡量保持純 C++。** 這樣測試不用編譯整個 JUCE／Tracktion，CI 與本機都快。
- **相依套件以 CMake FetchContent 下載並鎖定版本**（`cmake/AuroraDependencies.cmake`），不使用 git submodule。
- **MSVC 使用靜態執行階段（/MT）**，與 Tracktion Engine 官方範例一致，散布時不需另附 VC++ Redistributable。

## 執行緒

M0a 只有訊息（UI）執行緒，以及 Tracktion／JUCE 音訊裝置自行建立的音訊執行緒。AURORA 目前沒有任何程式在音訊執行緒上執行。
