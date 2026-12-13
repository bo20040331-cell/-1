# macOS 建置

> **狀態：只在 CI 驗證「可以編譯、通過單元測試、能自己啟動並結束（冒煙測試）、能打包成磁碟映像（.dmg）」。** 專案目前沒有 Mac，因此從未有人在 Mac 上看過或操作過 AURORA。macOS 不是 MVP 的目標平台。

## CI

`.github/workflows/macos.yml` 在 GitHub Actions 的 `macos-latest` runner（Apple Silicon）上執行：

```bash
cmake --preset macos
cmake --build --preset macos --parallel "$(sysctl -n hw.ncpu)"   # 一定要給數字：只寫 --parallel 時 make 不限工作數，記憶體耗盡
ctest --preset macos
```

接著（M7b）：

1. 執行 `AURORA.app/Contents/MacOS/AURORA --smoke-test`（與 Windows 相同的冒煙測試，120 秒內必須自己結束且結束碼為 0）。
2. `cmake --build --preset macos --target aurora_macos_dmg` 產生 `build/macos/installer/AURORA-<版本>-macOS-arm64.dmg`（`packaging/macos/make-dmg.sh`）：裡面有 `AURORA.app`、拖曳安裝用的 Applications 捷徑、`LICENSE.txt`、`THIRD_PARTY_LICENSES.md`、`SOURCE.txt`（原始碼網址與 commit）。
3. 掛載 .dmg 檢查內容與簽章，然後作為 CI 成品上傳。

App 只做「臨時簽章」（ad-hoc，`codesign --sign -`）：Apple Silicon 不執行完全沒簽章的程式，但這不是 Apple 開發者簽章，也沒有公證，所以在 Mac 上第一次開啟時 Gatekeeper 會擋下，需要在 Finder 對 App 按右鍵 > 打開（或「系統設定 > 隱私權與安全性」允許）。只產生 Apple Silicon（arm64）版本，不支援 Intel Mac。

## 在 Mac 上自行建置（日後有 Mac 時）

需要：macOS 11 以上、Xcode（含 Command Line Tools）、CMake 3.24 以上、Git。

```bash
cmake --preset macos
cmake --build --preset macos --parallel "$(sysctl -n hw.ncpu)"   # 一定要給數字：只寫 --parallel 時 make 不限工作數，記憶體耗盡
ctest --preset macos
open build/macos/apps/desktop/AuroraDesktop_artefacts/Release/AURORA.app
```

最低支援版本由 `CMAKE_OSX_DEPLOYMENT_TARGET` 設為 macOS 11.0（`std::filesystem` 需要 10.15 以上）。

## 尚未處理

- 在 Mac 實機啟動與操作驗證。
- Audio Unit 插件宿主。
- Apple 開發者簽章與公證（notarization）：需要付費的 Apple Developer Program 帳號，由開發者決定是否申請。
- Intel Mac（x86_64／Universal）版本。
