# 樂理核心（core/theory）

`aurora_theory` 是 AURORA 的符號樂理模組：音符與片段以「拍」為單位，處理拼寫、級數、調性判斷與片段驗證。純 C++20，只用標準函式庫與 nlohmann/json；不用 JUCE、Tracktion、網路或模型，結果可重現。會配置記憶體，**不可在音訊執行緒呼叫**。

功能範圍參考 Google Creative Lab GemJam 的 symbolic-midi-and-theory skill（Apache-2.0），程式是 AURORA 獨立寫的，沒有複製它的程式碼或文字（見 THIRD_PARTY_LICENSES.md）。

## 約定

- 中央 C＝C4＝MIDI 60；音高類別 0..11，C＝0。
- 拍＝四分音符拍。`beatsPerBar({6,8})` 是 3.0。
- 速度範圍 20–999 BPM，與身體端（BODY_LINK.md）一致。

## 介面（`aurora/theory/Theory.h`）

| 函式 | 做什麼 |
|---|---|
| `beatsPerBar`、`beatsToSeconds`、`secondsToBeats` | 拍、秒換算 |
| `beatsToBarPosition`、`barPositionToBeats` | 拍 ↔ 第幾小節第幾拍（都從 1 起算） |
| `clipLengthBeats` | 片段長度：有設 `lengthBeats` 就用它，否則到最後一個音結束 |
| `keySignatureFifths`、`keyName` | 調號升降數（-6..6）與調名；F# 大調用 F#，Eb 小調用 Eb |
| `spellPitch`、`spellPitchClass` | 依調性拼寫音名：Eb 大調 63→`Eb4`，F# 大調 65→`E#4`，A 和聲小調 68→`G#4` |
| `scaleDegree` | 級數，大調對大調音階、各種小調對自然小調：A 小調 G#→`#7` |
| `degreeFromMajor` | 級數，一律對同主音大調（樂譜／爵士習慣）：A 小調 C→`b3` |
| `detectKey` | 從音符判斷調性，回傳大調或自然小調、分數與信心（0–1） |
| `refineMinorForm` | 小調細分：出現升 7 為和聲小調，升 6、升 7 都有為旋律小調 |
| `validateClip` | 列出片段違反的每一條規則（空＝合格） |
| `parseClipJson` | 從 JSON 讀片段，先把關再建立：小數音高 60.5、字串速度都擋下 |
| `toCompactString`、`parseCompactClip` | 緊湊文字 `bpm=120 ts=4/4 len=4 \| 60@0+1v100`，可來回轉換且數值完全一致 |

### 拼寫規則

1. 在調內的音：用該級數的字母（F# 大調第 7 級是 E#，不是 F）。
2. 小調的升 6、升 7：同字母升高（A 小調 G#，不是 Ab）。
3. 其他變化音：比較「下方級數升高」與「上方級數降低」，取升降記號少的（Ab 大調的 E 不寫 Fb）；一樣多時用常見寫法：大調 b2 b3 #4 b6 b7，小調 b2 #3 #4（C 大調：Db Eb F# Ab Bb）。
4. 八度跟著字母走：B#3＝60，Cb4＝59。

### 調性判斷

- 依音長加權的音高類別分佈，與 Krumhansl–Kessler（1982）大小調模板做相關，24 個調各算一次。
- 短旋律另加三個線索：第一個音是主音（+0.15）、最後一個音是主音（+0.25）、調外音所佔時間比例（×0.60 扣分；小調允許升 6、升 7）。
- 同分時：升降記號少的優先，再來大調優先。
- 只看音符，不看和聲進行與節拍位置；四、五個音的短句信心會比較低。

### 驗證規則

- `bpm`：有限數，20–999。
- `timeSignature`：分子 1–32，分母 1、2、4、8、16、32。
- `lengthBeats`：有限數，≥0；>0 時音符不可超出片段結尾。
- 每個音：`pitch` 0–127 整數；`startBeat` 有限且 ≥0；`durationBeats` 有限且 >0；`velocity` 1–127 整數。

## 測試

`tests/theory/TheoryTests.cpp`（Catch2，`[theory]`）：拍與小節換算、調號與調名、各調拼寫（含 E#、Cb、八度跟字母）、級數兩種寫法、24 調移調的調性判斷、音長加權、三種小調細分、壞片段與壞 JSON、緊湊文字來回轉換。

另有一份由 Muse 出題、答案封存的 20 題驗收題庫，不放進這個公開專案，由考官在本機另外跑。

## 目前還沒做

- 還沒有其他模組呼叫它：接到 AI 助手（產生或修改 MIDI 前先驗證、回報調性）與 Compose 工作區是下一個 PR。
- 不讀和聲、和弦、轉調；不處理吉他錄音（那需要耳朵先把聲音轉成音符）。
