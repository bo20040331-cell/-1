# AURORA AI DAW

AI-native Digital Audio Workstation，以 C++20、JUCE 與 Tracktion Engine 打造，採 **AGPL-3.0** 開源授權。

> **目前狀態：M1c 總音量與輸出 WAV。** 可以匯入 WAV／AIFF／FLAC／Ogg 並播放（可 Undo），在 Audio Settings 選擇輸出裝置；存檔時聲音檔會複製進 `.aurora` 專案，重開後片段還在；每分鐘自動存檔，當機後可還原；Transport Bar 的 MASTER 推桿調整總音量（可 Undo、隨專案存檔）；File > Export WAV 把整首輸出成 WAV。**還不能錄音（M1d）。**

## 平台

| 平台 | 狀態 |
|---|---|
| Windows x64 | 主要目標。CI 在 Windows runner 上建置、跑測試與啟動冒煙測試；實機驗收由開發者在自己的 Windows 電腦進行。 |
| macOS | 只在 CI 確認可編譯並通過單元測試，從未在 Mac 上執行（專案沒有 Mac）。 |
| iPadOS | 尚未開始（需要 Mac，列為 M7 前置條件）。 |

## 快速建置（Windows）

需要 Visual Studio 2022 以上（含「使用 C++ 的桌面開發」）、CMake 3.24 以上、Git。

```powershell
cmake --preset windows-msvc
cmake --build --preset windows-release
ctest --preset windows-release
.\build\windows-msvc\apps\desktop\AuroraDesktop_artefacts\Release\AURORA.exe
```

詳見 [docs/BUILD_WINDOWS.md](docs/BUILD_WINDOWS.md)。

## 文件

- [AGENTS.md](AGENTS.md)：工程規範（所有 AI 程式助理的唯一規範來源；`CLAUDE.md` 只引用它）
- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)：架構
- [docs/ROADMAP.md](docs/ROADMAP.md)：里程碑
- [docs/PROJECT_FORMAT.md](docs/PROJECT_FORMAT.md)：.aurora 專案格式
- [docs/BUILD_MACOS.md](docs/BUILD_MACOS.md)、[docs/BUILD_IPADOS.md](docs/BUILD_IPADOS.md)：其他平台狀態
- [docs/THIRD_PARTY_LICENSES.md](docs/THIRD_PARTY_LICENSES.md)：第三方授權

## 授權

AURORA 以 [GNU Affero General Public License v3.0](LICENSE)（AGPL-3.0-only）發行。所使用的 JUCE 採 AGPLv3、Tracktion Engine 採 GPLv3 或更新版本，詳見第三方授權文件。
