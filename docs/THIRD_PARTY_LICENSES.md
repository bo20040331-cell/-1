# 第三方授權登記

每個新增的相依套件（含模型權重與訓練資料）都必須在此登記。不得引入與 AGPL-3.0 不相容的授權（包含非商用條款）。版本鎖定位置：`cmake/AuroraDependencies.cmake`。

「編進 AURORA.exe」依 M0a 的實際建置設定判斷（連結的 JUCE／Tracktion 模組與預設編譯旗標）；改變旗標或模組時必須重新檢查本表。

## 直接相依

| 套件 | 版本（鎖定） | 授權 | 用途 | 隨程式散布 | 與 AGPL-3.0 相容 |
|---|---|---|---|---|---|
| [JUCE](https://github.com/juce-framework/JUCE) | commit `19edd538429c93d277bf95b55aaa7e3eb545f951`（8.0.6 之後的 develop，2025-02-03） | AGPLv3（或商業授權） | 音訊、GUI、平台抽象 | 是（靜態連結） | 是 |
| [Tracktion Engine](https://github.com/Tracktion/tracktion_engine) | `v3.2.0` | GPLv3 或更新版本（或商業授權） | DAW 引擎；內建 4OSC 與 SamplerPlugin 提供樂器音源。Drum Kit WAV 由 AURORA 執行時程式合成，存入專案 `.aurora/audio/`；沒有新增第三方音訊素材 | 是（靜態連結） | 是（GPLv3 與 AGPLv3 可依第 13 條結合） |
| [nlohmann/json](https://github.com/nlohmann/json) | `v3.12.0` | MIT | 讀寫 project.json（core/project）；樂理片段的 JSON 讀入（core/theory）；AI 助手的工具參數、計畫與 MCP 訊息（core/agent、aurora-mcp） | 是（只有標頭檔，編譯進程式） | 是 |
| [llama.cpp](https://github.com/ggml-org/llama.cpp)（含 ggml） | `b13154`（commit `648018d44f316df00e5f3287ef29b25b9bd21491`） | MIT | AI 助手的本機小模型（M6d，`core/agent/llm`）：載入 GGUF 模型、以文法限制輸出成計畫 JSON。只連結 `llama`／`ggml` 函式庫，不含 llama.cpp 的工具程式、伺服器與 OpenSSL | 是（靜態連結；可用 `-DAURORA_WITH_LOCAL_LLM=OFF` 關閉） | 是 |
| [Catch2](https://github.com/catchorg/Catch2) | `v3.16.1` | BSL-1.0 | 單元測試 | 否（只用於測試） | 是 |

nlohmann/json 單一標頭內含 Hedley 巨集（CC0-1.0）與 Grisu2 浮點數輸出演算法（MIT，Florian Loitsch），授權皆與 AGPL-3.0 相容。

## Tracktion Engine v3.2.0 內附程式碼

版本即 Tracktion Engine v3.2.0 所附的版本。Tracktion 在三個位置放了第三方程式碼，以下分開列出。

### `modules/3rd_party`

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

### `modules/tracktion_engine/3rd_party`

| 項目 | 版本 | 授權 | 編進 AURORA.exe | 與 AGPL-3.0 相容 |
|---|---|---|---|---|
| SoundTouch：`BPMDetect.cpp`、`PeakFinder.cpp`、`FIFOSampleBuffer.cpp` | 2.1pre（`SOUNDTOUCH_VERSION`） | LGPL-2.1-or-later | 是。`tracktion_engine_timestretch.cpp` 不論旗標都會編譯這三個檔案，供 Tracktion 的 tempo 偵測（`TempoDetect`）使用 | 是（LGPL-2.1-or-later 可依其第 3 條改以 GPLv3 適用，再與 AGPLv3 結合；AURORA 整體以 AGPL 提供完整原始碼，也滿足 LGPL 的重新連結要求） |
| SoundTouch：其餘時間伸縮檔案（`SoundTouch.cpp`、`TDStretch.cpp` 等） | 2.1pre | LGPL-2.1-or-later | 否（`TRACKTION_ENABLE_TIMESTRETCH_SOUNDTOUCH=0`） | 是 |
| Airwindows 效果器 | 隨附版本 | MIT | 否（`TRACKTION_AIR_WINDOWS=0`，相關 .cpp 編譯後為空） | 是 |

### `modules/tracktion_graph/3rd_party`

| 項目 | 版本 | 授權 | 編進 AURORA.exe | 與 AGPL-3.0 相容 |
|---|---|---|---|---|
| moodycamel ConcurrentQueue（`concurrentqueue.h`） | 隨附版本（2013–2020） | BSD-2-Clause（或 BSL-1.0） | 部分：`tracktion_Semaphore.cpp` include 此檔頭，但只用到其中的 `moodycamel::details::Semaphore`（作業系統號誌包裝）；佇列（`ConcurrentQueue`／`BlockingConcurrentQueue`）未被實例化，沒有佇列程式碼編入 | 是 |
| LightweightSemaphore（`lightweightsemaphore.h`） | 隨附版本 | zlib（Jeff Preshing 原作）＋ BSD／BSL（Cameron Desrochers 改寫） | 是（`tracktion_Semaphore.cpp`） | 是 |
| farbot FIFO | 隨附版本 | MIT | 是（`tracktion_AudioBufferPool.h`） | 是 |

ARA SDK 不隨 JUCE 附帶，M0a 未使用（`JUCE_PLUGINHOST_ARA` 未開啟）。Tracktion 的其他選用功能在 M0a 皆為預設關閉，未編入：SoundTouch 時間伸縮、Rubber Band、ARA、REX、Ableton Link、FFmpeg、Airwindows。開啟任一項前必須先在此登記或更新其授權（例如 Rubber Band 為 GPL）。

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
| VST3 SDK（juce_audio_processors） | Steinberg VST3 License 或 GPLv3 | 是（M4d 起 `JUCE_PLUGINHOST_VST3=1`，用來載入 VST3 插件） | 是（採 GPLv3 選項；GPLv3 與 AGPLv3 可合併，見 AGPLv3 第 13 條） |
| Oboe、AudioUnitSDK、AAX、GLEW/Mesa、CHOC＋QuickJS（juce_javascript）、Box2D、pslextensions | 各自授權 | 否（所屬模組或平台未使用） | 不適用（未散布） |

## 版本選擇說明

- **JUCE 為何鎖 commit 而非正式版標籤**：Tracktion Engine v3.2.0 以 git submodule 鎖定這個 JUCE commit，並以它測試。使用同一個 commit 可避免兩者 API 不相符。升級 Tracktion Engine 時，JUCE 一併改成新版 Tracktion 所鎖定的 commit。
- 「隨附版本」表示上游未標示版本號，以 Tracktion Engine `v3.2.0` 標籤內的檔案為準。

## 手勢操作（Windows 版隨程式散布）

| 項目 | 版本 | 授權 | 用途 | 與 AGPL-3.0 相容 |
|---|---|---|---|---|
| [ONNX Runtime](https://github.com/microsoft/onnxruntime)（`onnxruntime.dll`，預編譯） | v1.20.1，SHA-256 見 `cmake/AuroraHandVision.cmake` | MIT（所含第三方見 `licenses/onnxruntime-ThirdPartyNotices.txt`） | 在本機執行認手模型；執行時才載入，沒有它 AURORA 仍可啟動 | 是 |
| [MediaPipe Palm Detection、Handpose 的 ONNX 版](https://github.com/opencv/opencv_zoo)（OpenCV Zoo，`2023feb`） | commit `48b10fa505aeb51fbd127fc60a5c660040e823b7`，SHA-256 同上 | Apache-2.0 | 從相機畫面找出手的 21 個點；內建在 AURORA.exe | 是（Apache-2.0 與 GPLv3／AGPLv3 相容） |

## 使用者自行下載的模型（不隨程式散布）

| 模型 | 版本 | 授權 | 用途 | 隨程式散布 | 與 AGPL-3.0 相容 |
|---|---|---|---|---|---|
| [Qwen2.5-1.5B-Instruct GGUF](https://huggingface.co/Qwen/Qwen2.5-1.5B-Instruct-GGUF)（`qwen2.5-1.5b-instruct-q4_k_m.gguf`，約 1.1 GB） | 檔案 SHA-256 `6a1a2eb6d15622bf3c96857206351ba97e1af16c30d7a74ee38970e434e9407e`（下載後檢查，不符就刪除） | Apache-2.0 | AI 助手規則聽不懂時，在本機產生計畫（M6d） | 否：使用者在 AI Studio 按「Download」才從 Hugging Face 下載到 `<AppData>/AURORA/Models` | 是（Apache-2.0 與 GPLv3／AGPLv3 相容） |

## 參考過、沒有複製的專案

| 專案 | 授權 | 用在哪裡 | 是否複製程式碼或文字 |
|---|---|---|---|
| [GemJam](https://github.com/googlecreativelab/agent-skills/tree/main/gemjam)（Google Creative Lab，作者 Alvin Ghouas、Aaron Wade；非 Google 官方產品） | Apache-2.0 | `core/theory` 參考它 symbolic-midi-and-theory 的功能範圍（以拍為單位的片段、依調性拼寫、調性偵測、片段驗證） | 否。AURORA 是獨立的 C++ 實作；日後若複製它的程式碼或文件，須保留原作者與 Apache-2.0 聲明並在此改列為「內附程式碼」 |

`core/theory` 的調性模板數值出自 C. L. Krumhansl 與 E. J. Kessler（1982）的論文（研究數據，非程式碼），`core/analysis` 也使用同一組數值。

## 只用於測試、不隨 AURORA 散布

- `tests/plugins/TestGain`（「AURORA Test Gain」）：AURORA 自己寫的 VST3 測試插件（AGPLv3），用 JUCE 的插件包裝（juce_audio_plugin_client，含 VST3 SDK 的 GPLv3 選項）編譯，只給引擎測試與冒煙測試使用，不放進 AURORA.exe 也不散布。
