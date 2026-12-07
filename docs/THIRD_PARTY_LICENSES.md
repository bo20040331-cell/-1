# 第三方授權登記

每個新增的相依套件（含模型權重與訓練資料）都必須在此登記。不得引入與 AGPL-3.0 不相容的授權（包含非商用條款）。版本鎖定位置：`cmake/AuroraDependencies.cmake`。

| 套件 | 版本（鎖定） | 授權 | 用途 | 隨程式散布 | 與 AGPL-3.0 相容 |
|---|---|---|---|---|---|
| [JUCE](https://github.com/juce-framework/JUCE) | commit `19edd538429c93d277bf95b55aaa7e3eb545f951`（8.0.6 之後的 develop，2025-02-03） | AGPLv3（或商業授權） | 音訊、GUI、平台抽象 | 是（靜態連結） | 是 |
| [Tracktion Engine](https://github.com/Tracktion/tracktion_engine) | `v3.2.0` | GPLv3 或更新版本（或商業授權） | DAW 引擎 | 是（靜態連結） | 是 |
| [Catch2](https://github.com/catchorg/Catch2) | `v3.16.1` | BSL-1.0 | 單元測試 | 否（只用於測試） | 是 |

## 版本選擇說明

- **JUCE 為何鎖 commit 而非正式版標籤**：Tracktion Engine v3.2.0 以 git submodule 鎖定這個 JUCE commit，並以它測試。使用同一個 commit 可避免兩者 API 不相符。升級 Tracktion Engine 時，JUCE 一併改成新版 Tracktion 所鎖定的 commit。
- Tracktion Engine 原始碼中另附有第三方程式碼（`modules/3rd_party`：choc、crill、doctest、expected、libsamplerate、magic_enum、nanorange、rigtorp、rpmalloc），其授權以該目錄內的檔案為準；在發佈版本（M7）前須逐一列入本表。
