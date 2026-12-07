# 第三方授權登記

每個新增的相依套件（含模型權重與訓練資料）都必須在此登記。不得引入與 AGPL-3.0 不相容的授權（包含非商用條款）。版本鎖定位置：`cmake/AuroraDependencies.cmake`。

「編進 AURORA.exe」依 M0a 的實際建置設定判斷（連結的 JUCE／Tracktion 模組與預設編譯旗標）；改變旗標或模組時必須重新檢查本表。

## 直接相依

| 套件 | 版本（鎖定） | 授權 | 用途 | 隨程式散布 | 與 AGPL-3.0 相容 |
|---|---|---|---|---|---|
| [JUCE](https://github.com/juce-framework/JUCE) | commit `19edd538429c93d277bf95b55aaa7e3eb545f951`（8.0.6 之後的 develop，2025-02-03） | AGPLv3（或商業授權） | 音訊、GUI、平台抽象 | 是（靜態連結） | 是 |
| [Tracktion Engine](https://github.com/Tracktion/tracktion_engine) | `v3.2.0` | GPLv3 或更新版本（或商業授權） | DAW 引擎 | 是（靜態連結） | 是（GPLv3 與 AGPLv3 可依第 13 條結合） |
| [Catch2](https://github.com/catchorg/Catch2) | `v3.16.1` | BSL-1.0 | 單元測試 | 否（只用於測試） | 是 |

## Tracktion Engine v3.2.0 內附程式碼（`modules/3rd_party`）

版本即 Tracktion Engine v3.2.0 所附的版本。

| 項目 | 版本 | 授權 | 編進 AURORA.exe | 與 AGPL-3.0 相容 |
|---|---|---|---|---|
| choc | 1.0.0（`VERSION.txt`） | ISC | 是（音訊緩衝、MIDI、FIFO 等標頭） | 是 |
| crill | 隨附版本 | BSL-1.0 | 是（`spin_mutex`、`seqlock_object`） | 是 |
| expected（Sy Brand） | 1.1.0 | CC0-1.0 | 是 | 是 |
| libsamplerate | 隨附版本（2002–2016） | BSD-2-Clause | 是（重新取樣） | 是 |
| magic_enum | 0.9.x | MIT | 是 | 是 |
| nanorange | 隨附版本 | BSL-1.0 | 是 | 是 |
| rigtorp MPMCQueue | 隨附版本 | MIT | 是 | 是 |
| rpmalloc | 隨附版本 | Public Domain | 是 | 是 |
| doctest | 隨附版本 | MIT | 否（只用於 Tracktion 自己的測試） | 是 |

ARA SDK 不隨 JUCE 附帶，M0a 未使用（`JUCE_PLUGINHOST_ARA` 未開啟）。Tracktion 的選用功能在 M0a 皆為預設關閉，未編入：SoundTouch／Rubber Band 時間伸縮、ARA、REX、Ableton Link、FFmpeg、Airwindows 效果器（`TRACKTION_AIR_WINDOWS=0`）。開啟任一項前必須先在此登記其授權（例如 Rubber Band 為 GPL、SoundTouch 為 LGPL）。

## JUCE 內附程式碼

來源：JUCE `LICENSE.md` 的「The JUCE Framework Dependencies」。M0a 連結的 JUCE 模組：core、events、data_structures、graphics、gui_basics、gui_extra、audio_basics、audio_devices、audio_formats、audio_processors、audio_utils、dsp、osc。

| 項目 | 授權 | 編進 AURORA.exe | 與 AGPL-3.0 相容 |
|---|---|---|---|
| zlib（juce_core） | zlib | 是 | 是 |
| FLAC（juce_audio_formats） | BSD | 是（JUCE 預設開啟） | 是 |
| Ogg Vorbis（juce_audio_formats） | BSD | 是（JUCE 預設開啟） | 是 |
| jpeglib（juce_graphics） | Independent JPEG Group License | 是 | 是 |
| pnglib（juce_graphics） | zlib | 是 | 是 |
| HarfBuzz（juce_graphics） | Old MIT | 是 | 是 |
| SheenBidi（juce_graphics） | Apache-2.0 | 是 | 是（Apache-2.0 與 GPLv3/AGPLv3 相容） |
| LV2 SDK 與相關函式庫（juce_audio_processors） | ISC | 原始檔會編譯，但 `JUCE_PLUGINHOST_LV2` 未開啟，無實際功能 | 是 |
| VST3 SDK | Steinberg VST3 License 或 GPLv3 | 否（`JUCE_PLUGINHOST_VST3` 未開啟；M4 開啟時採 GPLv3 選項並重新登記） | 是（採 GPLv3 選項） |
| Oboe、AudioUnitSDK、AAX、GLEW/Mesa、CHOC＋QuickJS（juce_javascript）、Box2D、pslextensions | 各自授權 | 否（所屬模組或平台未使用） | 不適用（未散布） |

## 版本選擇說明

- **JUCE 為何鎖 commit 而非正式版標籤**：Tracktion Engine v3.2.0 以 git submodule 鎖定這個 JUCE commit，並以它測試。使用同一個 commit 可避免兩者 API 不相符。升級 Tracktion Engine 時，JUCE 一併改成新版 Tracktion 所鎖定的 commit。
- 「隨附版本」表示上游未標示版本號，以 Tracktion Engine `v3.2.0` 標籤內的檔案為準。
