# AURORA AI DAW

AI-native Digital Audio Workstation，以 C++20、JUCE 與 Tracktion Engine 打造，採 **AGPL-3.0** 開源授權。

> **目前狀態：M5 速度與調性分析。** 可以匯入與錄製聲音、存檔與自動存檔、匯出 WAV；多軌時間軸可新增／刪除軌道、靜音／獨奏，片段可移動、修剪、分割、刪除；按「+ Synth」新增內建合成器軌，雙擊建立 MIDI 片段，在 Compose 分頁的鋼琴卷帘裡加入、移動、刪除音符。AI Studio 分頁可在本機分析音訊片段的速度（BPM）與調性，並一鍵套用為專案速度（M5）。每一步都可 Undo。各里程碑進度見 [docs/ROADMAP.md](docs/ROADMAP.md)，MIDI 說明見 [docs/MIDI_ENGINE.md](docs/MIDI_ENGINE.md)。

## 平台

| 平台 | 狀態 |
|---|---|
| Windows x64 | 主要目標。CI 在 Windows runner 上建置、跑測試與啟動冒煙測試；實機驗收由開發者在自己的 Windows 電腦進行。 |
| macOS | 只在 CI 確認可編譯、通過單元測試、能啟動並自動結束，並打包成 .dmg（未簽章、未公證）；從未有人在 Mac 上看過或操作過（專案沒有 Mac）。 |
| iPadOS | 只在 CI 確認可編譯成 iPad 版並打包成未簽章 .ipa；從未在 iPad 上安裝或執行過，介面仍是桌面版（見 [docs/BUILD_IPADOS.md](docs/BUILD_IPADOS.md)）。 |

## 快速建置（Windows）

需要 Visual Studio 2022 以上（含「使用 C++ 的桌面開發」）、CMake 3.24 以上、Git。

```powershell
cmake --preset windows-msvc
cmake --build --preset windows-release
ctest --preset windows-release
.\build\windows-msvc\apps\desktop\AuroraDesktop_artefacts\Release\AURORA.exe
```

詳見 [docs/BUILD_WINDOWS.md](docs/BUILD_WINDOWS.md)。Windows 安裝程式（M7a）由 CI 自動產生，也可以用 `cmake --build --preset windows-release --target aurora_installer` 自己建（需要 Inno Setup 6）。

## 文件

- [AGENTS.md](AGENTS.md)：工程規範（所有 AI 程式助理的唯一規範來源；`CLAUDE.md` 只引用它）
- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)：架構
- [docs/ROADMAP.md](docs/ROADMAP.md)：里程碑
- [docs/PROJECT_FORMAT.md](docs/PROJECT_FORMAT.md)：.aurora 專案格式
- [docs/BUILD_MACOS.md](docs/BUILD_MACOS.md)、[docs/BUILD_IPADOS.md](docs/BUILD_IPADOS.md)：其他平台狀態
- [docs/INSTALL_IPAD.md](docs/INSTALL_IPAD.md)：免費側載 AURORA 到 iPad
- [docs/THIRD_PARTY_LICENSES.md](docs/THIRD_PARTY_LICENSES.md)：第三方授權

## 授權

AURORA 以 [GNU Affero General Public License v3.0](LICENSE)（AGPL-3.0-only）發行。所使用的 JUCE 採 AGPLv3、Tracktion Engine 採 GPLv3 或更新版本，詳見第三方授權文件。
