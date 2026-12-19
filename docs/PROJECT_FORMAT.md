# AURORA 專案格式（.aurora）

實作：`core/project`（`ProjectFile`、`ProjectSettings`）。測試：`tests/project/ProjectFileTests.cpp`。

## 結構（格式版本 3，M3g 起；資料夾結構自 M1b 的版本 2 起沒變）

專案是一個以 `.aurora` 結尾的資料夾：

```
MySong.aurora/
├── project.json          專案設定（AURORA 自己的 JSON，見下）
├── edit.tracktionedit    軌道與片段（Tracktion Edit 的 XML）
└── audio/                專案用到的聲音檔（存檔時複製進來）
    ├── drums.wav
    └── take 2.wav
```

- `project.json` 由 `core/project` 的 `ProjectFile` 讀寫；`edit.tracktionedit` 與 `audio/` 由 `core/engine` 的 `EditSession` 透過 `ProjectContent` 介面讀寫。`ProjectDocument` 先寫 Edit 再寫 `project.json`；開檔時兩者都讀取成功才取代目前的專案。
- Tempo、Tempo 變化與拍號以 `project.json` 為準，開檔後複製到 Edit（Edit 裡的 Tempo 只是副本）。
- 總音量（M1c）存在 `edit.tracktionedit` 裡（Tracktion 的 master volume），不在 `project.json`；不需要改格式版本。M1c 之前存的專案保留當時的總音量（Tracktion 預設 -3 dB），新專案從 0 dB 開始。
- Cycle 的啟用狀態與循環範圍由 `ProjectSettings` 存在 `project.json`，開檔時套用到 Tracktion Transport，並透過 CommandBus Undo／Redo。節拍器的開關、音量與 count-in 屬於本機應用程式偏好，不寫入專案，也不隨專案切換。
- 輸出的 WAV 檔由使用者選擇位置，不放進專案資料夾。
- 藍圖第 8 節中的 `midi/`、`plugins/`、`cache/`、`exports/` 等資料夾，在對應功能第一次需要時才建立，不預先建立空資料夾。

## 聲音檔與相對路徑

- **存檔時複製**：片段用到的聲音檔若不在 `<專案>/audio/` 裡，就複製進去；同一個來源檔只複製一次，`audio/` 裡已有內容相同的檔案就直接沿用（重複存檔不會產生 `x 2.wav`）。不同內容但同名的檔案會編號（`take.wav`、`take 2.wav`）。
- 寫出的 `edit.tracktionedit` 以**相對於專案資料夾的路徑**記錄片段（`audio/drums.wav`，一律用 `/`），所以整個 `.aurora` 資料夾可以搬移、複製到另一台電腦（Windows ↔ macOS）後照常開啟。
- **存檔不會改動正在使用的 Edit**：路徑只在寫出去的副本中改寫，開著的 Edit 仍指向原來的檔案，所以存檔不是一個繞過 CommandBus 的內容變更。開檔時相對路徑會轉成該專案資料夾內的絕對路徑。
- 匯入的原始檔在存檔後被刪除時，之後的存檔、自動存檔快照，以及 Undo 再 Redo 匯入，都會改用專案 `audio/` 裡的副本；「另存新檔」後連第一個專案也刪除時，Redo 會沿著每次存檔的副本找到新專案裡的那份。
- 「另存新檔」到另一個資料夾時，聲音檔會再複製一份到新專案的 `audio/`。
- **遺失的聲音檔**：開檔時找不到的檔案，片段保留（播放時是靜音），狀態列與對話框列出遺失的檔案。重新定位遺失檔案屬於之後的里程碑。
- `edit.tracktionedit` 損壞、不是 Edit，或版本 2 專案缺少它時拒絕開啟，目前的專案不變。

## project.json

```json
{
  "format": "aurora-project",
  "version": 3,
  "project": {
    "name": "MySong",
    "sample_rate": 48000,
    "tempo": 120.0,
    "tempo_changes": [
      { "beat": 16.0, "bpm": 90.0 },
      { "beat": 48.0, "bpm": 140.0 }
    ],
    "time_signature": [4, 4],
    "loop_enabled": true,
    "loop_range": { "start_beat": 16.0, "end_beat": 32.0 }
  }
}
```

| 欄位 | 型別 | 規則 |
|---|---|---|
| `format` | 字串 | 必須是 `"aurora-project"` |
| `version` | 整數 | 1 以上；比程式支援的版本新時拒絕開啟並提示更新 AURORA |
| `project.name` | 字串（UTF-8） | 不可空白、最多 200 字元、不可含控制字元 |
| `project.sample_rate` | 整數 | 8000 到 384000 |
| `project.tempo` | 數字 | 開頭的 Tempo，20 到 999 BPM（引擎最快播放 300 BPM，更快的值以 300 播放） |
| `project.tempo_changes` | 陣列（版本 3 必有，可為空） | 之後的 Tempo 變化，每項 `{"beat": 拍, "bpm": Tempo}`：從那一拍起是那個 Tempo，直到下一個變化（跳變，不是漸變）。拍從專案開頭算起，單位是拍號分母的音符（4/4 是四分音符、6/8 是八分音符）；Tempo 一律是每分鐘四分音符數。引擎以四分音符拍記錄 MIDI 音符與 Cycle，會在套用 Tempo map 時轉換這兩種拍值。拍數大於 0、小於 1,000,000、嚴格遞增；每個 Tempo 20 到 999；最多 1000 個。 |
| `project.time_signature` | `[分子, 分母]` | 分子 1 到 32；分母 1、2、4、8、16、32 |
| `project.loop_enabled` | 布林值 | 循環播放開關；寫檔時總是輸出；讀檔時可省略（預設 `false`），啟用時必須有循環範圍 |
| `project.loop_range` | `{ "start_beat", "end_beat" }` | 選填；起點不可小於 0，結束拍必須大於起點；使用引擎的四分音符拍，和 MIDI 片段位置一致 |

不認得的欄位（例如藍圖範例中的 `tracks`）會被忽略。軌道資料不在 `project.json`，而在 `edit.tracktionedit`。

## 讀取規則

- 可以開啟 `.aurora` 資料夾，或直接指定其中的 `project.json`。
- 整數欄位超出範圍（例如超過 32 位元）一律拒絕，不會被截斷成看似合法的值。
- 任何錯誤（不是 JSON、不是 AURORA 專案、版本太新、必填欄位缺少或值超出範圍）都會回報明確原因，且不會改動目前已開啟的專案。

## 寫入規則

- 先驗證所有欄位，不合法就不寫入。
- **原子寫入**：先寫到 `project.json.tmp`（`edit.tracktionedit.tmp`），完成後再取代正式檔案。存檔中途當機或斷電，舊的檔案仍然完整。
- 「另存新檔」若名稱沒有 `.aurora` 會自動補上（大小寫不拘，`Song.AURORA` 不會變成 `Song.AURORA.aurora`）。
- 「另存新檔」會把專案名稱改成資料夾名稱（`我的歌.aurora` → `我的歌`）。改名透過 `RenameProjectCommand` 執行，所以可以復原。
- 「另存新檔」的目標若已是另一個 AURORA 專案資料夾，會先詢問是否取代。
- 路徑以 UTF-8 處理，中文等非 ASCII 專案名稱在 Windows 上也能正確存取。

## 版本遷移

`ProjectFile.cpp` 的 `migrateToCurrent()` 是遷移入口。

- **1 → 2**：`project.json` 內容不變；版本 1 的資料夾沒有 `edit.tracktionedit`，開啟後沒有軌道。下次存檔即寫成版本 2。
- **2 → 3**（M3g）：加上 `project.tempo_changes`，內容是空的（舊專案只有一個 Tempo）；版本 2 檔案裡即使有這個欄位也不採用。舊檔若已有 `loop_enabled`／`loop_range` 就保留；若沒有，讀取預設為關閉／空範圍。下次存檔即寫成包含 Tempo map 與 Cycle 欄位的版本 3。舊版 AURORA（只認得版本 2）開啟版本 3 的專案會拒絕並提示更新，而不是默默丟掉 Tempo 變化。
- **版本 3 欄位相容性**：`tempo_changes` 必須存在（空陣列代表單一 Tempo）；`loop_enabled` 與 `loop_range` 可省略。這可讀取只含 Tempo map、尚未存 Cycle 欄位的 M3g 專案，Cycle 會預設關閉且沒有範圍。
- 讀檔時依 `project.json` 裡**原本寫的版本**判斷：版本 1 沒有 `edit.tracktionedit` 是正常的；版本 2 以上缺少它表示專案不完整，**拒絕開啟**（目前的專案不變），避免之後存檔用空內容蓋掉原本的軌道。

新增格式版本時：

1. `currentVersion` 加 1。
2. 在 `migrateToCurrent()` 加上「舊版本 → 新版本」的轉換。
3. 在測試加入舊版本的範例檔，確認可以讀取。

## 自動存檔與當機復原

- 有未存檔的變更時，每 60 秒把目前的專案快照寫到自動存檔位置（`project::Autosave`）：Windows 為 `%APPDATA%\AURORA\Autosave\Current.aurora`，macOS 為 `~/Library/Application Support/AURORA/Autosave/Current.aurora`（依 JUCE 的 userApplicationDataDirectory）。
- 快照包含 `project.json`、`edit.tracktionedit`（聲音檔路徑寫成**絕對路徑**，不複製聲音檔）與 `recovery.json`（快照屬於哪個專案資料夾）。快照先寫到 `Current.aurora.tmp`，再依序把舊快照改名為 `Current.aurora.old`、把 `.tmp` 改名為正式快照、刪除 `.old`。任何一步之間當機，都至少留下一份完整快照：正式快照不在時，還原使用已寫完的 `.tmp`（較新），否則使用 `.old`。下一次自動存檔開始前，會先把這份快照移回正式位置，再清理暫存資料夾，所以連續兩次當機也不會遺失最後一份完整快照。（`recovery.json` 最後寫入，有它就表示快照完整。）
- **立即刪除**：存檔成功、或 New／Open 放棄未存的變更時，專案變成「沒有未存變更」的那一刻就刪除快照（不等下一次 60 秒檢查）；正常關閉 AURORA 時也會刪除。
- 啟動時若快照還在，表示上次沒有正常關閉：詢問是否還原。還原後的內容是**未存檔**狀態；按 Save 會存回原本的專案資料夾（從未存過的專案則詢問位置）。選 No 會刪除快照。
- 同時開兩個 AURORA 時，只有第一個使用自動存檔，避免互相覆蓋。

## 尚未包含（後續里程碑）

定期備份（`backups/`）、重新定位遺失的聲音檔。

（M4 起，效果器、Automation 曲線與外部 VST3 插件的完整狀態都存在 `edit.tracktionedit` 裡，由 Tracktion 讀寫；插件沒安裝時狀態原封不動保留。M4e 的總線是帶 `auroraBus` 屬性的音軌，音軌的輸出目的地由 Tracktion 以「第幾條音軌」記在音軌的 `OUTPUTDEVICES` 裡，存檔時依當下順序重寫。）
