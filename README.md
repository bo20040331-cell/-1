# AURORA AI DAW

AI-native Digital Audio Workstation，以 C++20、JUCE 與 Tracktion Engine 打造，採 **AGPL-3.0** 開源授權。

> **目前狀態：M0b 基礎模組與 UI。** 有主選單、Transport Bar、四個工作區分頁、可 Undo 的 Command API，以及 `.aurora` 專案存讀檔。**還不能錄音或播放聲音**（Play/Stop 只切換狀態，M1 接上音訊）。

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
