# AURORA 專案格式（.aurora）

實作：`core/project`（`ProjectFile`、`ProjectSettings`）。測試：`tests/project/ProjectFileTests.cpp`。

## 結構（格式版本 1）

專案是一個以 `.aurora` 結尾的資料夾：

```
MySong.aurora/
└── project.json
```

版本 1 只有 `project.json`。藍圖第 8 節中的 `audio/`、`midi/`、`plugins/`、`cache/`、`exports/`、`backups/` 等資料夾，會在對應功能（M1 起）第一次需要時才建立，不預先建立空資料夾。

## project.json

```json
{
  "format": "aurora-project",
  "version": 1,
  "project": {
    "name": "MySong",
    "sample_rate": 48000,
    "tempo": 120.0,
    "time_signature": [4, 4]
  }
}
```

| 欄位 | 型別 | 規則 |
|---|---|---|
| `format` | 字串 | 必須是 `"aurora-project"` |
| `version` | 整數 | 1 以上；比程式支援的版本新時拒絕開啟並提示更新 AURORA |
| `project.name` | 字串（UTF-8） | 不可空白、最多 200 字元、不可含控制字元 |
| `project.sample_rate` | 整數 | 8000 到 384000 |
| `project.tempo` | 數字 | 20 到 999 BPM |
| `project.time_signature` | `[分子, 分母]` | 分子 1 到 32；分母 1、2、4、8、16、32 |

不認得的欄位（例如藍圖範例中的 `tracks`）在版本 1 會被忽略。軌道資料從 M1 起由 Tracktion Edit 保存，屆時格式升為版本 2 並加入遷移。

## 讀取規則

- 可以開啟 `.aurora` 資料夾，或直接指定其中的 `project.json`。
- 整數欄位超出範圍（例如超過 32 位元）一律拒絕，不會被截斷成看似合法的值。
- 任何錯誤（不是 JSON、不是 AURORA 專案、版本太新、欄位缺少或超出範圍）都會回報明確原因，且不會改動目前已開啟的專案。

## 寫入規則

- 先驗證所有欄位，不合法就不寫入。
- **原子寫入**：先寫到 `project.json.tmp`，完成後再取代 `project.json`。存檔中途當機或斷電，舊的 `project.json` 仍然完整。
- 「另存新檔」若名稱沒有 `.aurora` 會自動補上（大小寫不拘，`Song.AURORA` 不會變成 `Song.AURORA.aurora`）。
- 「另存新檔」會把專案名稱改成資料夾名稱（`我的歌.aurora` → `我的歌`）。改名透過 `RenameProjectCommand` 執行，所以可以復原。
- 「另存新檔」的目標若已是另一個 AURORA 專案資料夾，會先詢問是否取代。
- 路徑以 UTF-8 處理，中文等非 ASCII 專案名稱在 Windows 上也能正確存取。

## 版本遷移

`ProjectFile.cpp` 的 `migrateToCurrent()` 是遷移入口。新增格式版本時：

1. `currentVersion` 加 1。
2. 在 `migrateToCurrent()` 加上「舊版本 → 新版本」的轉換。
3. 在測試加入舊版本的範例檔，確認可以讀取。

## 尚未包含（後續里程碑）

自動存檔、備份與當機復原（M1）、媒體相對路徑與遺失媒體定位（M1）、軌道／Clip／Automation／插件狀態（M1–M4）。
