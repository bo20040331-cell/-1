# iPadOS 建置

免費側載到 iPad 的步驟請見[《在 iPad 上安裝 AURORA》](INSTALL_IPAD.md)。

> **狀態（M7d）：iPad 版只以 GitHub Actions 編譯並打包未簽章的 .ipa；本分支的建置結果以 iPadOS build check 執行紀錄為準。** 沒有人在 iPad 上安裝或執行過 AURORA；介面仍是桌面版的介面（滑鼠與鍵盤操作），觸控介面尚未開始。iPad 不支援 VST3，插件選單會顯示為不可用。

## CI

`.github/workflows/ios.yml` 在 GitHub Actions 的 `macos-latest` runner 上：

```bash
cmake --preset ios                   # Xcode generator, CMAKE_SYSTEM_NAME=iOS, iPadOS 16.0 以上, arm64
cmake --build --preset ios --parallel  # -sdk iphoneos CODE_SIGNING_ALLOWED=NO, 只建 AuroraDesktop
packaging/ios/make-ipa.sh <AURORA.app> <版本> build/ios/installer
```

產生 `AURORA-<版本>-iPadOS-unsigned.ipa` 作為 CI 成品上傳。單元測試不在 iOS 上跑（`AURORA_BUILD_TESTS=OFF`；同樣的程式碼由 Windows／macOS／Linux 的測試覆蓋）。CI 不會啟動 App。

## App 設定（apps/desktop/CMakeLists.txt）

只在 `CMAKE_SYSTEM_NAME=iOS` 時加上：只支援 iPad（`TARGETED_DEVICE_FAMILY 2`）、橫向、全螢幕、隱藏狀態列、麥克風權限說明、「檔案」App 可存取 AURORA 的文件資料夾（`FILE_SHARING_ENABLED`、`DOCUMENT_BROWSER_ENABLED`）。Windows 與 macOS 版不受影響。

## 要裝到 iPad 上需要什麼

未簽章的 .ipa **不能直接安裝**。Apple 只允許安裝有簽章的 App，可行的方式（由開發者決定）：

1. **免費 Apple ID ＋ Windows 上的側載工具**（例如 Sideloadly 或 AltStore 的 AltServer）：在 Windows 電腦上用自己的 Apple ID 為 .ipa 簽章並裝到 iPad。不用 Mac、不用付費，但每 7 天要重新簽一次，且同時最多 3 個這類 App。
2. **Apple Developer Program（每年 99 美元）**：簽章一年有效，可用 TestFlight 給別人測試。正式簽章與上傳通常仍需要 Mac 或雲端 Mac。
3. **App Store 上架**：App Store 條款與 AGPL／GPL 授權有已知衝突（見藍圖 3.1a），目前不考慮。

## 已知限制與後續工作

- 從未在 iPad 上執行過，不知道能否正常啟動、出聲。
- 介面是桌面版：選單列在視窗裡、控制項小，不適合手指操作。觸控優先介面是之後的工作。
- 音訊生命週期（AVAudioSession 中斷、切到背景）尚未處理；沒有開啟背景播放。
- iPad 上沒有 VST3；AUv3 插件宿主尚未做。
- 檔案開啟／存檔對話框在 iPad 上的行為（沙盒、「檔案」App）未驗證。
