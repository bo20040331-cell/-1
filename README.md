# AURORA AI DAW

AI-native Digital Audio Workstation，以 C++20、JUCE 與 Tracktion Engine 打造，採 **AGPL-3.0** 開源授權。

> **目前狀態：M0a 工程骨架。** 只有一個可啟動的空視窗、單元測試與 Windows CI。還不能錄音、播放或編輯。

## 平台

| 平台 | 狀態 |
|---|---|
| Windows x64 | 主要目標。CI 在 Windows runner 上建置、跑測試與啟動冒煙測試；實機驗收由開發者在自己的 Windows 電腦進行。 |
| macOS | 尚未開始（M0b 加入 CI 編譯檢查）。 |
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
- [docs/THIRD_PARTY_LICENSES.md](docs/THIRD_PARTY_LICENSES.md)：第三方授權

## 授權

AURORA 以 [GNU Affero General Public License v3.0](LICENSE)（AGPL-3.0-only）發行。所使用的 JUCE 採 AGPLv3、Tracktion Engine 採 GPLv3 或更新版本，詳見第三方授權文件。
