# iPadOS 建置

> **狀態：尚未開始。** 目前沒有 iPadOS 建置目標，也沒有 CI。

## 為什麼還沒開始

- iPadOS App 必須用 macOS 上的 Xcode 建置與簽署，專案目前沒有 Mac。
- 安裝到 iPad 實機測試需要 Apple Developer Program（付費）與 TestFlight 或開發者簽署。
- AGPL／GPL 授權與 App Store 散布條款有已知衝突，散布方式須在 M7 前確認（見藍圖 3.1a）。

## 開始前需要準備

1. 一台 Mac，或雲端 Mac 服務。
2. Apple Developer Program 帳號。
3. 決定 iPadOS 版本的散布方式（授權問題）。

## 預計做法（M7）

- 在 CMake 加入 iOS 目標（JUCE 支援 `CMAKE_SYSTEM_NAME=iOS` 與 Xcode generator）。
- 觸控優先的介面、AVAudioSession 生命週期、AUv3 插件支援。
- 先在 CI 的 macOS runner 確認可編譯，再於 iPad 實機驗證。兩者分開記錄，不把「可編譯」寫成「已驗證」。
