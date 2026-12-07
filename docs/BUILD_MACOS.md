# macOS 建置

> **狀態：只在 CI 驗證「可以編譯並通過單元測試」。** 專案目前沒有 Mac，因此從未在 Mac 上啟動或操作過 AURORA。macOS 不是 MVP 的目標平台。

## CI

`.github/workflows/macos.yml` 在 GitHub Actions 的 `macos-latest` runner（Apple Silicon）上執行：

```bash
cmake --preset macos
cmake --build --preset macos --parallel
ctest --preset macos
```

不會啟動 App（沒有冒煙測試），也不會簽署或公證。

## 在 Mac 上自行建置（日後有 Mac 時）

需要：macOS 11 以上、Xcode（含 Command Line Tools）、CMake 3.24 以上、Git。

```bash
cmake --preset macos
cmake --build --preset macos --parallel
ctest --preset macos
open build/macos/apps/desktop/AuroraDesktop_artefacts/Release/AURORA.app
```

最低支援版本由 `CMAKE_OSX_DEPLOYMENT_TARGET` 設為 macOS 11.0（`std::filesystem` 需要 10.15 以上）。

## 尚未處理

- 在 Mac 實機啟動與操作驗證。
- Audio Unit 插件宿主、程式碼簽署、公證（notarization）、安裝包。以上列在 M7。
