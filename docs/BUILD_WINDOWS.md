# Windows 建置指南

## 需要的工具

| 工具 | 版本 | 備註 |
|---|---|---|
| Windows | 10 或 11，x64 | |
| Visual Studio | 2022 或更新 | 安裝時勾選「使用 C++ 的桌面開發」工作負載 |
| CMake | 3.24 以上 | Visual Studio 內建的版本即可；或從 cmake.org 安裝 |
| Git | 任意近期版本 | CMake 用它下載 JUCE、Tracktion Engine、Catch2 |

第一次設定（configure）會從 GitHub 下載相依套件，需要網路，約數分鐘。完整建置約 10 到 20 分鐘，視電腦而定。

## 建置與執行

在專案根目錄開啟 PowerShell（或「Developer PowerShell for VS」）：

```powershell
cmake --preset windows-msvc             # 設定，產生 build\windows-msvc\AuroraDAW.sln
cmake --build --preset windows-release  # 建置 Release
ctest --preset windows-release          # 執行單元測試
.\build\windows-msvc\apps\desktop\AuroraDesktop_artefacts\Release\AURORA.exe
```

Debug 版本：把 `windows-release` 換成 `windows-debug`。

也可以直接用 Visual Studio 開啟 `build\windows-msvc\AuroraDAW.sln`，把 `AuroraDesktop` 設為啟動專案後按 F5。

## 冒煙測試

```powershell
.\build\windows-msvc\apps\desktop\AuroraDesktop_artefacts\Release\AURORA.exe --smoke-test
echo $LASTEXITCODE   # 0 表示成功
```

程式會正常啟動、開啟視窗並建立 Tracktion Engine，約 2 秒後自動關閉。CI 每次都會跑這一步。它只證明程式能啟動與正常結束，**不能證明畫面正確**，畫面需要人眼確認。

## M0a 驗收步驟（開發者在自己的 Windows 上做）

1. 依上方指令建置成功，沒有錯誤。
2. `ctest` 顯示 `100% tests passed`。
3. 直接執行 `AURORA.exe`（不加參數），應看到：
   - 視窗標題 `AURORA 0.0.1`；
   - 深色背景，中央有「AURORA」字樣；
   - 底部狀態列顯示版本、JUCE 與 Tracktion Engine 版本，以及目前的音訊裝置（例如 `Audio: 喇叭 (Realtek) @ 48000 Hz / 480`）。
4. 視窗可以縮放、最小化、關閉，關閉後程式結束。

## 常見問題

- **找不到編譯器 / generator**：確認已安裝 Visual Studio 的 C++ 工作負載。
- **下載相依套件失敗**：檢查網路或公司防火牆是否擋 GitHub。
- **狀態列顯示 `No audio device`**：表示沒有可用的輸出裝置，不影響 M0a 驗收，但請在回報中註明。
