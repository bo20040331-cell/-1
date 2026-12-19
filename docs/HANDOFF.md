# 交接筆記（2026-12-19）

這份文件給接手的人（人或 AI）看：現在做到哪、哪些還沒做完、哪些要董事長決定。
基準是 `origin/main`（commit `e1d23e5`，M6e）。本機舊的 `main` 已過時，不要用。
版本管理與分工規則見使用者全域規則（`~/.claude/CLAUDE.md`）與 `AGENTS.md`。本文件只記「現況」，不重複規則。

> 誠實聲明（AGENTS.md §14）：以下「已完成」只代表 CI 編譯並通過測試；沒有一項是在開發者的 Windows 電腦上實機驗收過的，除非 ROADMAP 明寫「開發者已在 Windows 試用」。本文件的 PR 狀態來自 `git ls-remote` 與舊對話紀錄；本機沒有 `gh`，讀不到 PR 的開閉狀態、CI 結果與審查留言，**以 GitHub 頁面為準**。

## 0. 整合分支現況（2026-12-20，取代下面第 2、3、7 節中已過時的部分）

分支 `integration/m3-m7`（本機，從 origin/main `e1d23e5` 切出，**尚未推送、尚未合併、尚未編譯**）已把 M3 到 M7 全部併在一起。本機沒有編譯器，**這個分支從沒有被編譯過**；第一次編譯會在 CI。

### 0.1 三個「選哪一份」的決定（董事長授權 CEO 判斷）

| 功能 | 候選 | 選擇 | 理由 |
|---|---|---|---|
| 匯入音訊與 MIDI 修正 | PR #29（雲端）／`codex/fix-import-midi` | **PR #29** | 雲端已編譯、測試過、有 Codex 審查修正；本機版基底舊、沒編譯過，且 `codex/midi-keyboard` 疊在它上面所以更大（51 檔）。 |
| MIDI 鍵盤 | PR #17（雲端）／`codex/midi-keyboard` | **PR #17** | 同上：11 個檔案、已編譯測試、已隨 main 合併過一次；Codex 版帶著另一份匯入修正、且審查前有 2 個編譯錯誤。 |
| 音色選擇 | PR #15（雲端）／`codex/instruments` | **`codex/instruments`** | 基底就是最新 main（零合併成本）；範圍較大：取樣鼓組（GM 36/38/42/46/49，樣本隨專案存進 `audio/`）、`set_instrument` 命令與 AI 工具、解析器句型、MIDI 第 10 通道匯入／匯出，也已按 Gemini 15 條審查修過。代價：沒編譯過。PR #15 只有音色選單與引擎部分，沒有鼓組與 AI。 |

PR #29 自己另有一套「第 10 通道＝噪聲 4OSC 鼓」，與 `codex/instruments` 的取樣鼓組互相衝突，**整合時拿掉 #29 的鼓、留取樣鼓組**，其餘 #29 修正都保留。
互補、全部保留：PR #16（鋼琴卷簾音符複製貼上、量化強度）＋ `codex/copy-paste`（片段複製貼上、`duplicate_clip`；Ctrl+C/X/V 依工作區分流：Compose＝音符、Arrange＝片段）、`codex/metronome-loop`（已由 Codex 補完，見下）、PR #18（Tempo 變化）、PR #13（M7）。`codex/m7d-ipad-sideload` 是 #13 的子集（重複），沒另外處理。

### 0.2 整合順序與誰做的

PR29 → `codex/instruments`（衝突由 Codex 解）→ PR16 → `codex/copy-paste`（Codex 解）→ PR17 → `codex/metronome-loop`（Codex 解並補完：節拍音量改成 Tracktion 實際範圍約 -13.98～0 dB、預備拍只在預備小節發聲、尺規一般拖曳＝移動播放位置而 Shift 拖曳＝循環區間、補測試與文件）→ PR18（Codex 解；**專案格式版本統一為單一版本 3**，同時含 `tempo_changes` 與 Cycle 欄位，舊版 1、2 檔都遷移到 3）→ PR13（M7，我自己解）→ `claude/ci-rules-handoff`。另外 OpenCode 加了 2 個 MIDI 通道測試。
Codex 在 PR18 之後額度用完（到 2027-01-13），其餘工作由 Claude Code 完成。agy 額度也用完（約 2026-12-21 下午重置）。

### 0.3 審查狀況（誠實說明）

- 這是大改動（遠超 3 個檔案、改專案格式、動到公開介面）。規則要求 agy 第一輪、Codex 最後一輪。**兩者額度都用完，所以這個整合分支還沒有經過 agy 與 Codex 的審查。** 只做了：規則檢查（`tools/check_rules.py` 通過）、機械式一致性檢查（沒有重複的測試名稱、命令 ID、選單索引一致）、Claude Code 對衝突解法的抽查。
- 各來源分支本來的審查：PR #15–#18、#29、#13 在雲端各經過一輪 Codex；`codex/instruments` 經過 Gemini 初審並已修；其餘（copy-paste、metronome-loop 補完部分）**沒有獨立審查**。
- 額度恢復後的建議：先請 agy 看整合 diff（`git diff origin/main integration/m3-m7`，很大，建議分模組），Codex 做最後一輪。

### 0.4 音色功能的 6 個測試（董事長指定為 M3d 合併前條件）

原清單第 1、3、4、5、6、7、8、9 項在整合分支上的狀況：
- 已有測試：#1 鼓組樣本隨專案存進 `audio/` 且重開後還在（`MidiTests.cpp`「Drum Kit maps all built-in GM keys…」，含取樣檔搬走後 `getMissingAudioFiles` 變 1，#9 也涵蓋）、#4 鼓組 36/38/42/46/49 都有聲且音色不同、#5 非預設音色存檔重開不變（「Built-in instruments sound different…」）、#6 軌名叫 Bass/Piano/Drums 仍能以名稱找到（防護測試）、#3／#8 第 10 通道匯入保留通道與匯出寫成第 10 通道（OpenCode 新增）。
- **仍缺：#7 播放中撤銷換音色**（`restoreTrack` 沒有重綁既有外掛）。這項不穩定、難靜態寫，**列為合併前條件**：CI 綠燈後，要補這個測試或實機確認。
- 以上測試**全部沒有編譯過**；它們是否通過，以 CI 為準。

### 0.5 試用版

CI 推上去後會產出：`windows.yml` 的 Actions 執行頁最下方「Artifacts」有 **`AURORA-Setup-windows-x64-<commit>`**（安裝程式，CI 已自動測過安裝／啟動／移除）與 **`AURORA-windows-x64-<commit>`**（單獨的 `AURORA.exe`＋`aurora-mcp.exe`），保留 14 天。macOS 有 `.dmg`、iPad 有未簽章 `.ipa`（只在 CI，沒有實機驗證）。
本分支已把四個 workflow 的 push 觸發加上 `integration/**` 與 `claude/ci-rules-handoff`，所以**直接推送這兩條分支就會跑 CI**，不必先開 PR。

### 0.6 CI 現況（2026-12-20，推送 commit `1a55a98` 後的第一輪）

分支已推送到 `origin/integration/m3-m7`（2026-12-20，用 Git Credential Manager 登入；注意環境預設 `GIT_TERMINAL_PROMPT=0`、`GCM_INTERACTIVE=never`，要推送時要先清掉這兩個環境變數，登入視窗才會出現）。四個 workflow 都有自動啟動：

| Workflow | 結果 | 失敗步驟 | 錯誤摘要 |
|---|---|---|---|
| Rules check | 成功 | — | — |
| Windows build（run 50515700157） | **失敗** | `Build` | 結束碼 1；因此沒有 `AURORA.exe`，**沒有試用版產出** |
| macOS build check（run 50515700122） | **失敗** | `Build` | 結束碼 2 |
| iPadOS build check（run 50515700146） | **失敗** | `Build` | 結束碼 65（xcodebuild 失敗） |

三個 build 都在**編譯步驟**就失敗，所以單元測試與冒煙測試都還沒跑到。三個平台同時在 Build 失敗，通常代表有一個跨平台的編譯錯誤（很可能來自整合衝突，見 0.3：整合分支從沒編譯過），不是平台特有問題。
**真正的編譯器錯誤訊息還沒讀到**：未登入的 GitHub API 只給 annotation（「Process completed with exit code N」），不給 log 內容；本機沒有 `gh`。取得方式（擇一）：(1) 請董事長在 Actions 執行頁點進失敗的 job、展開 `Build` 步驟，把 `error C`／`error:` 開頭的行貼出來；(2) 請董事長提供 GitHub 登入後的下載（Actions 頁右上角「⋯ → Download log archive」）；(3) 在 job 頁面用瀏覽器工具讀（內建瀏覽器要先請董事長登入 GitHub）。

- **已經修了什麼**：只有整合本身（8 個合併與衝突解法）。**CI 失敗後還沒有做任何修改。**
- **還沒提交的變更**：無（`git status` 乾淨；本地 HEAD 與 `origin/integration/m3-m7` 相同，都是 `1a55a98`）。
- **下一步**：
  1. 取得 Windows Build 步驟的編譯錯誤（上面三種方式之一）。
  2. 依錯誤逐一修。最可能出問題的地方（衝突由 Codex 解、沒編譯過）：`AppController.cpp/.h`（Ctrl+C/X/V 分流、`NoteClipboard` 合併、選單與命令 ID）、`EditSession.cpp/.h`（音色、tempo 變化、節拍器／Cycle／count-in、MIDI 鍵盤同時動到播放與時間換算）、`ArrangeView.cpp/.h`（尺規：tempo-aware 換算＋Shift 拖曳 Cycle）、`ProjectFile.cpp`／`ProjectSettings.*`（格式版本 3 統一）、`MidiFileIO.*`、`Main.cpp` 冒煙測試、各測試檔。macOS 與 iPad 若 Windows 修好後仍失敗，再單獨處理。
  3. Windows Build 過了之後，再依序看 Unit tests（`ctest`）與冒煙測試的失敗，修到全綠；然後 `Artifacts` 就會有 `AURORA-Setup-windows-x64-<commit>` 與 `AURORA-windows-x64-<commit>`（保留 14 天）。
  4. 修改要小步、每次推送後看 CI；每次修改前先在本機跑 `python tools/check_rules.py`。
  5. **Codex 使用方式（董事長指示）**：董事長會換一個 Codex 帳號登入，之後 Codex 可用；呼叫時不要開最高推理等級，用 `codex exec -c model_reasoning_effort="medium"`，省額度。agy 約 2026-12-21 下午恢復。額度恢復後，整合 diff 仍需 agy 第一輪、Codex 最後一輪審查（0.3）。
  6. 不要合併到 main；M5–M7 的 PR 先不合併；合併前先給董事長看。
- **其他不變的限制**：本機沒有編譯器；推送需要董事長登入（已登入，之後可直接推）；不要安裝新軟體。

## 1. 已合併到 origin/main 的里程碑

M0a、M0b、M1a–M1d、M2a、M2b、M3a、M3b、M3c、M4a–M4e、M5a、M5b、M6a–M6e。
M6e 的 PR 編號是 #30，已在 main 上。ROADMAP 的 M6 列仍寫「M6e 進行中」，是過時文字，合併 M6e 後沒有更新。

## 2. 還沒合併的工作（M3 收尾）

M3 在 main 上只有 a、b、c。其餘 M3d–M3g 與周邊功能分成兩條線在做，**兩條線有重疊**：

### 線 A：雲端 Claude 開的 PR（都落後 main 約 5 個提交，要先合併 main）

| PR | 分支 | 內容 | 與 main 的關係 |
|---|---|---|---|
| #15 | `claude/pensive-albattani-sdp9rv`（M3d） | 音色選擇（instruments），Codex 審查後修過（匯出 WAV 保留最後片段後的聲音、播放中換音色、未知音色顯示） | 領先 4、落後 5 |
| #16 | `claude/m3e-copy-paste-quantize` | 音符複製／剪下／貼上、量化強度與長度 | 領先 3、落後 5 |
| #17 | `claude/m3f-midi-keyboard` | 用 MIDI 鍵盤即時彈奏樂器音軌 | 領先 3、落後 5 |
| #18 | `claude/m3g-tempo-changes` | Tempo 變化、專案格式 v3（改格式，屬大改動） | 領先 3、落後 5 |
| #19 | `claude/ci-macos-build-jobs` | macOS CI 的 make 平行數限制為 CPU 數 | 領先 2、落後 4 |
| #29 | `claude/project-thread-k0q8n6` | 修匯入音訊與 MIDI（含審查修正）＋ macOS 平行數 | 領先 5 |
| #13 | `claude/project-thread-notmd4` | M7a–M7c：macOS 煙霧測試與 dmg、iPadOS 無簽署 .ipa、iPad 免費側載文件 | 領先 10 |

### 線 B：本機 Codex 做的分支（都沒 push、都沒編譯過；本機沒有編譯器，要靠 CI）

| 分支（worktree） | 內容 | 狀態 |
|---|---|---|
| `codex/fix-import-midi`（主資料夾 `aurora`） | 修匯入音訊與 MIDI | **與 PR #29 重複**（同題目、不同實作）；基底較舊（落後 main 3） |
| `codex/midi-keyboard`（`aurora-midi-keyboard`） | MIDI 鍵盤輸入、電腦鍵盤當琴鍵、專案調性；Codex 兩輪審查已改 | **與 PR #17 重複**；疊在 `codex/fix-import-midi` 上，所以也帶著它的改動（相對 main 51 個檔案） |
| `codex/instruments`（`aurora-instruments`） | 內建 4OSC 音色集、合成鼓組、`set_instrument` 命令；Gemini 初審 15 條已按條修（commit 320bbef） | **與 PR #15 重複**；基底是最新 main，乾淨。Gemini 修正後**尚未編譯**，也沒有 Codex 最後一輪審查 |
| `codex/copy-paste`（`aurora-copy-paste`） | 複製貼上與複製片段（Ctrl+C/V/D）、`duplicate_clip` AI 工具 | 與 PR #16 **題目不同**（#16 是音符，這個是片段），不算重複；基底是最新 main |
| `codex/metronome-loop`（`aurora-metronome-loop`） | 節拍器與循環播放 | **沒做完**：Codex 額度用完中斷；已知三個未解問題（見下）。Codex 額度 2027-01-11 01:51 回來 |
| `codex/m7d-ipad-sideload` | 與 #13 相同系列（M7） | 與 #13 重複，不要另外處理 |

`codex/metronome-loop` 已知未解：
1. Tracktion 把節拍音量限制在約 -14 到 0 dB，所以 -60 dB 的設定不可能生效。
2. 節拍器關閉且預備拍開啟時，節拍聲會響過整段錄音，而不是只響預備那一小節。
3. 尺規上拖曳現在會畫循環區間，用拖曳移動播放位置的功能壞了。
還沒做：文件、煙霧測試、兩個引擎測試（每拍都有節拍聲、循環結尾跳回）。

## 3. 待董事長決定

1. **M3 收尾走哪一條線？** 同一功能有雲端版（A）與 Codex 版（B）兩份實作：匯入修正（#29 vs `fix-import-midi`）、MIDI 鍵盤（#17 vs `midi-keyboard`）、音色（#15 vs `instruments`）。建議每個功能只留一份，另一份關掉。拿不準誰比較好時，可以請 agy 與 Codex 各讀兩份的 diff 與測試，比較後再選。
2. 交接時說的順序是「先把 M3 收尾，再 M4、M5、M6」，並且「M5–M7 的 PR 先不要合併」。但核對後，M4a–M4e、M5a、M5b、M6a–M6e **都已經合併進 origin/main**（M5b 是 #25、M6e 是 #30）。所以「M3 收尾之後」實際上沒有 M4–M6 要做；只剩 M7（#13 與 `codex/m7d-ipad-sideload`）還沒合併。這裡照辦：M7 相關 PR 不動、不合併。請確認這樣理解對不對，還是你說的是別的東西。
3. #18（Tempo 變化、格式 v3）會改專案格式，且與 #15–#17 會在 `EditSession.cpp` 等檔案衝突。要不要放最後做？
4. macOS 目前只編譯加 ctest，沒有煙霧測試（#13 的 M7b 會補）。是否等 M7 合併後再談？
5. GitHub 上「CI 沒過不能合併」的分支保護有沒有設，本機查不到。請在 GitHub 設定頁確認。
6. 本機沒有 `gh`、沒有編譯器、git 沒有存 GitHub 登入資料：推送要你先登入一次；編譯與測試只能靠 CI。

## 4. CI 現況與缺口

- **Windows**（`.github/workflows/windows.yml`）：編譯、`ctest`（約 200 個 Catch2 `TEST_CASE`，分單元測試與引擎測試兩個執行檔）、`--smoke-test` 冒煙測試（真實視窗走完 M1a–M6e 的流程）、上傳 `AURORA.exe`。
- **macOS**（`.github/workflows/macos.yml`）：只編譯加 `ctest`，沒有冒煙測試。
- **規則檢查**（本分支新增 `.github/workflows/rules.yml`，見第 5 節）。
- 仍然沒有：clang-tidy／clang-format、ASan／TSan、覆蓋率數字、iPad 的 CI（只在 #13）、UI 單元測試（`apps/desktop` 只靠冒煙測試）、`apps/mcp-bridge` 的專屬單元測試（只有端對端間接覆蓋）。
- AGENTS.md「即時音訊執行緒不得配置記憶體或加鎖」目前**無法**自動檢查，仍靠人工審查。

## 5. 本分支（`claude/ci-rules-handoff`）做了什麼

新規則第 7 條：舊專案先補 CI。所以這個分支只做 CI 規則檢查、補測試與這份交接筆記，**不碰 M3 功能程式碼**。

- `tools/check_rules.py`＋`tools/test_check_rules.py`＋`.github/workflows/rules.yml`：三條規則的機械檢查（只用 Python 標準庫，不新增任何相依）：
  1. `TRACKTION`：Tracktion 型別不得出現在 `core/engine/src` 以外的標頭（AGENTS.md §12、審查準則）。
  2. `DEPS`：`cmake/AuroraDependencies.cmake` 的每個依賴都鎖定到版本標籤或完整 hash（不得是分支），且版本與名稱都登記在 `docs/THIRD_PARTY_LICENSES.md`（AGENTS.md §1、§12）。
  3. `HONESTY`：文件不得宣稱「已在 Windows／macOS／iPad 實機驗證」而沒有否定或限定詞（AGENTS.md §14）。
  檢查程式本身也有單元測試，證明違規時真的會失敗。
- 補測試：見第 6 節。
- 審查紀錄：這個分支算大改動（7 個檔案）。第一輪：agy 額度用完（約 32 小時後重置），依規則退回由 Claude Code 審；寫的是 OpenCode（檢查程式、測試）與 Claude Code（本文件、AGENTS.md、審查後修正），所以第一輪審查者與其中一部分作者重疊，請董事長知悉。最後一輪：Codex（唯讀沙箱）。Codex 提出 1 個 P1（HONESTY 的否定詞應只放過同一子句，已修並補 3 個測試）、2 個 P2（Tracktion 掃描補 `.cc/.cxx/.hh` 與 `using namespace te`，已修；DEPS 以「整份授權文件有出現名稱與版本」判定登記，較寬鬆，**未修**，屬已知限制：新依賴若只在說明文字提到也會過關）。Codex 的沙箱跑不了 Python，檢查程式與其單元測試由 Claude Code 在本機跑過（23 個測試通過、對現況 repo 印 `rules OK`）；兩個 C++ 測試**沒有編譯過**（本機沒有編譯器），只經過 Codex 與 Claude Code 對照原始碼的靜態核對，要靠 CI。

## 6. 舊的「9 個值得補的測試」在 origin/main 上的核對結果

2026-12-19 盤點列了 9 項。逐項核對 origin/main：

| # | 項目 | 在 origin/main 上 |
|---|---|---|
| 1 | 鼓組取樣檔存檔複製進 `audio/`、相對路徑 | **不適用**：main 沒有鼓組／取樣器，屬 M3d（#15／`codex/instruments`）。該分支合併時要補。 |
| 2 | 外掛視窗改的設定可復原（M4d） | **已有**：`PluginEffectTests.cpp`「Changes made in a plug-in's own window become an undoable step」。不必再補。 |
| 3 | MIDI 第 10 通道匯入自動換鼓組 | 自動換鼓組屬 M3d，不適用。main 已有「依通道拆成多條軌」的程式（`MidiFileIO.cpp`）；它的單元測試是本分支補的項目之一。 |
| 4 | 鼓組 38／46／49 號音有聲且不同音色 | 不適用（M3d）。 |
| 5 | 非預設音色（Bass、Pad）存檔重開不變 | 不適用（M3d）。 |
| 6 | 語句解析器：軌名叫 Bass 時「設為 -6 dB」不能被誤判成換樂器 | 「換樂器」語句屬 M3d。main 上可先補「以樂器字當軌名仍能找到軌」的防護測試（本分支補）。 |
| 7 | 撤銷換音色（播放中） | 不適用（M3d）。 |
| 8 | 匯出再匯入 MIDI 保留第 10 通道 | 不適用（M3d 才有鼓組通道）。 |
| 9 | `getMissingAudioFiles` 涵蓋取樣器樣本檔 | 不適用（M3d）。 |

結論：9 項裡只有第 3、6 項在 main 上有可補之處，第 2 項已有；其餘 6 項要等 M3d 選定並合併後，隨 M3d 一起補（建議把這 6 項列進 M3d 的合併條件）。

## 7. 下一步（建議順序）

1. 董事長看過本分支（CI 規則檢查＋測試＋這份筆記）、決定是否合併。
2. 決定第 3 節第 1 點（每個功能留哪一份實作）。
3. 被選中的 M3 分支：先把 main 合併進去、編譯（靠 CI）、補第 6 節對應的測試，再走「大改動兩輪審查」（agy 第一輪、Codex 最後一輪；寫的和審的不能同一個工具）。
4. 建議順序：#29／匯入修正 → #15／音色 → #16、`copy-paste` → #17／MIDI 鍵盤 → 節拍器與循環（等 Codex 額度或改派）→ #18 Tempo 變化。
5. 另開任務評估：clang-tidy、TSan、macOS 煙霧測試（與 #13 合併）、`apps/mcp-bridge` 單元測試。這些每項要排幾小時且會拉長 CI，要先問董事長。

## 8. 工具與環境備忘

- Codex：`codex exec`（0.177.1）。Gemini CLI 已被 Google 停用，改用 `agy -p "..."`。OpenCode 不在 PATH，完整路徑見全域規則。
- 本機沒有 cmake、MSVC、ninja、`gh`；Python 3.13 有。所以 C++ 變更只能靠 GitHub Actions 驗證。
- 本機相關資料夾：repo 在 `C:\Users\admin\Documents\ChatGPT\aurura daw\aurora` 與它的 worktree（`aurora-*`）；審查紀錄與補丁在 `C:\Users\admin\Desktop\機掰\aurora-review`（`m6\review-log.md` 有 M6 的審查摘要）。
- 桌面 `AURORA` 資料夾只有 exe，不是原始碼。
