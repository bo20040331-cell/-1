# 音訊分析：速度（BPM）與調性（Key）

M5（MVP）的「本機 AI 分析」。程式在 `core/analysis`（CMake 目標 `aurora::analysis`），純 C++20，不依賴 JUCE、Tracktion 或任何第三方程式碼，不需要網路，也不需要模型檔。

## 介面

標頭：`core/analysis/include/aurora/analysis/AudioAnalysis.h`

| 函式 | 輸入 | 輸出 |
|---|---|---|
| `estimateTempo(samples, sampleRate, TempoOptions)` | 單聲道 float 樣本、取樣率 | `TempoEstimate { status, bpm, confidence }` |
| `estimateKey(samples, sampleRate, AnalysisOptions)` | 單聲道 float 樣本、取樣率 | `KeyEstimate { status, tonic, mode, confidence, name() }` |
| `describe(AnalysisStatus)` | 狀態 | 英文說明（給記錄與測試；UI 自行翻譯） |
| `tonicName(pitchClass, mode)` | 0–11、大小調 | 慣用拼法，例如 `Eb`、`F#`、`G#` |

- `AnalysisStatus`：`ok`、`invalidInput`（取樣率不在 8–384 kHz、樣本有 NaN／無限大、選項不合理）、`tooShort`（速度少於 5 秒、調性少於 2 秒）、`silent`（約 -100 dBFS 以下）、`noClearResult`（分析了但沒有明顯的速度或調性，例如雜訊）、`cancelled`。
- 只有 `status == ok` 時 `bpm`／`tonic`／`mode`／`name()` 才有意義；其他狀態 `bpm` 為 0、`name()` 為空字串。
- `confidence` 0–1：速度是最佳候選高出平均候選多少；調性是最佳調與第二名的相關係數差（0.25 以上視為 1）。
- `AnalysisOptions::maxSeconds`（預設 600）：只分析開頭這麼長；`AnalysisOptions::cancel`：指向 `std::atomic<bool>`，設為 true 後盡快回傳 `cancelled`（輸入檢查時每約 100 萬個樣本、分析時每幾百格檢查一次）。
- `TempoOptions::minBpm`／`maxBpm`（預設 70–180）：答案一定落在這個範圍。範圍寬度至少要 1.9 倍，否則拒絕（`invalidInput`），因為太窄可能連速度的一半或兩倍都不在範圍內。

## 執行緒與即時安全

這些函式是純計算：會配置記憶體，一首 5 分鐘的歌約需數百毫秒。**只能在背景執行緒呼叫，絕不可在音訊回呼中呼叫。** 函式之間沒有共用狀態，可同時在多個執行緒使用。解碼音檔、混成單聲道由呼叫端負責（M5b 由 `core/engine` 在背景執行緒讀片段的聲音檔）。

## 演算法

**速度**
1. 每約 5.8 ms 一格，取 Hann 視窗頻譜，對數壓縮後計算「頻譜通量」（每格新出現多少能量）＝起音強度。
2. 減去約 0.4 秒的局部平均、只留正值，得到起音包絡。
3. 包絡的自相關：穩定的拍子每隔 T 格重複一次。
4. 在範圍內每 0.05 BPM 為一個候選，以 1–4 倍拍長處的自相關平均打分，再乘上以 120 BPM 為中心、寬一個八度的偏好（用來決定一半／兩倍的歧義）。
5. 以最長可用的拍長倍數處的自相關峰做拋物線內插，得到小數點後的 BPM。

已知限制：任何節拍偵測都可能報出實際速度的一半或兩倍（例如 172 BPM 的鼓組可能報 86）。範圍外的速度會報成範圍內的兩倍或一半（60 BPM 在預設範圍報 120）。介面（M5b）會提供「×2」「÷2」。

**調性**
1. Hann 視窗、50% 重疊的頻譜；視窗長度是不小於 186 ms 的最小 2 的次方個樣本（44.1／48 kHz 時是 16384 個樣本，約 0.34–0.37 秒），低音也分得出半音。
2. 65 Hz–2.1 kHz 之間每個頻譜峰（拋物線內插求真實頻率）把強度加到最接近的音名（12 個音級）；每一格先正規化再加總，讓大聲段落不會壓過其他段落；比最大聲格小 60 dB 的格略過。
3. 與 Krumhansl–Kessler 大調、小調音級輪廓（共 24 個調）算 Pearson 相關，取最高者。

輪廓數值來自 C. L. Krumhansl & E. J. Kessler (1982), *Psychological Review* 89(4) 發表的實驗資料（事實資料，非程式碼）。

已知限制：關係大小調（C 大調／A 小調）用的音完全相同，音樂沒有明顯落在主音上時信心度較低，也可能互相誤判；調性中途改變時只報整段最主要的一個。

## 為什麼不用 Tracktion 的 `TempoDetect`

Tracktion Engine 有 `TempoDetect`（包裝 SoundTouch 的 BPMDetect），但它只能在 `core/engine` 內使用，沒有信心度、範圍選項與取消，也沒有調性偵測。分析放在不依賴 Tracktion 的 `core/analysis`，iPad 與之後的 AI 助手（M6）都能直接共用，測試也不需啟動引擎。這是刻意的取捨，不是重做 Tracktion 已提供的 DAW 功能。

## 介面接入（M5b）

- **AI Studio 工作區**的「Music Analysis」面板列出每個音訊片段（片段名、音軌、長度、速度、調性）。每列有 **Analyse**（已分析過則是 **Again**）與 **Use Tempo**；右上角 **Analyse All** 分析所有還沒分析的片段。
- **Edit > Analyse Tempo & Key**（Ctrl+Shift+A）：分析 Arrange 中選取的音訊片段；沒有選取就分析全部；並切換到 AI Studio。
- **Use Tempo** 選單提供偵測到的速度、兩倍、一半（四捨五入到 0.1 BPM，只列出 20–999 BPM 內的）。選了就以 `SetTempoCommand` 改專案速度，一個 Undo 步驟；與目前速度相同時什麼都不做。分析本身不改專案、不產生 Undo 步驟。
- 分析範圍是片段目前播放的那一段聲音檔（`offset`＋`length`，最多 600 秒），多聲道取平均。
- 結果存在 `ClipAnalysisStore`（`core/analysis`，純 C++），以片段 id＋聲音範圍為準：修剪、分割、換檔後該片段顯示為未分析；Undo 回原範圍時結果又有效。結果**不存進專案**，重開專案要重新分析。開新專案或開檔時，進行中與排隊的分析全部取消。
- 執行緒：`ClipAnalyser`（桌面程式）有一條低優先權背景執行緒。UI 執行緒只把工作放進佇列；背景執行緒以 `engine::decodeMonoAudio` 讀檔（每次自己建立 JUCE 的格式管理器，不碰 Edit），再呼叫 `estimateTempo`／`estimateKey`；完成的結果放進佇列，由 UI 計時器（每秒 30 次）呼叫 `deliverFinished()` 存進 store——只存仍在等待同一段聲音的片段。關閉程式時取消並等待執行緒結束。
- M6（AI 助手）可唯讀查詢 `ClipAnalysisStore`／`AppController::getClipAnalysis`。

## 測試

`tests/analysis/`（在 `aurora_tests` 裡，不需 JUCE）。所有測試音訊都是程式合成的（`TestSignals.h`）：
- 速度：80／100／120／128／140／160 BPM 的節拍器聲、96／135／110／150 BPM 的鼓組加貝斯（48／44.1／22.05／96 kHz），誤差 ±0.5 BPM；範圍外的 60 BPM 報 120、改範圍後報 60；只分析開頭 `maxSeconds`；靜音、太短、白雜訊、錯誤輸入、取消。
- 調性：12 個大調（I–IV–V–I）與 12 個小調（i–iv–V–i）和弦進行全部正確；音量與取樣率不影響結果；加上鼓組仍正確；靜音、太短、白雜訊、錯誤輸入、取消；調名拼法。

- 讀檔（`tests/engine/AudioDecodingTests.cpp`）：指定範圍、超過結尾、`maxSeconds` 上限、多聲道平均、中文檔名、找不到檔案、不是聲音檔、範圍不合理、取消；把節拍器＋E 小調和弦寫成 WAV 再讀回來分析，得到 128 BPM 與 E minor。
- 結果存放（`tests/analysis/ClipAnalysisStoreTests.cpp`）：範圍改變視為未分析、舊範圍的結果不再被接受、失敗訊息、移除與清除。
- 冒煙測試：匯入 10 秒 120 BPM 的節拍、Edit > Analyse Tempo & Key、等背景結果（120.0 BPM、A minor 顯示在面板上）、Use Tempo 的三個選項、設成一半是一個 Undo 步驟、修剪後變未分析、Undo 修剪後結果又有效、分析中開新專案不會把結果放進新專案、截圖。

**誠實標記：目前只用合成音訊測過，真實歌曲的準確度尚未評估；沒有在任何實機上試用。**
