# 路線圖

依藍圖 v0.2 第 9 節。一人開發、每週約 10 小時；每個任務 1 到 2 週，里程碑超過 4 週未完成就重新切分。

| 階段 | 內容 | 狀態 |
|---|---|---|
| **M0a** | CMake、JUCE＋Tracktion Engine（鎖定版本）、Windows 空視窗、Catch2、Windows CI | 完成，已合併（PR #1）；開發者已在 Windows 試用 |
| **M0b** | Transport Bar、工作區切換、CommandBus、專案格式基本測試、macOS CI 編譯檢查 | 完成，已合併（PR #2）；開發者已在 Windows 試用 |
| **M1a** | 匯入 WAV 並播放：EditSession 包裝 Edit、可 Undo 的匯入命令、播放位置、音訊設定 | 完成，已合併（PR #3）；尚未在開發者的 Windows 電腦上實機試用 |
| **M1b** | 把 Edit 與音訊存進 .aurora（格式 v2）、重新開啟、自動存檔與當機復原 | 完成，已合併（PR #4）；尚未在開發者的 Windows 電腦上實機試用 |
| **M1c** | 總音量（可 Undo、隨專案存檔）、輸出 WAV | 完成，已合併（PR #5）；尚未在開發者的 Windows 電腦上實機試用 |
| **M1d** | 錄音（輸入裝置、錄音軌、錄好的片段可 Undo） | 完成，已合併（PR #6）；尚未在開發者的 Windows 電腦上實機試用 |
| **M2a** | 多軌時間軸：新增／刪除音軌、Mute／Solo（可 Undo）、波形、縮放、播放線 | 完成，已合併（PR #7）；開發者同意合併 |
| **M2b** | 片段拖曳移動、修剪、分割、刪除；把檔案拖進時間軸 | 完成，已合併（PR #8）；開發者同意合併 |
| **M3a** | 樂器音軌（內建 4OSC 音源）、MIDI 片段、音符命令、Compose 鋼琴卷簾（加、移、改長度、刪除） | 完成，已合併（PR #9）；開發者同意合併，尚未在開發者的 Windows 電腦上實機試用 |
| **M3b** | 力度、量化、點音符試聽、框選 | 完成，已合併（PR #10）；尚未在開發者的 Windows 電腦上實機試用 |
| **M3c** | MIDI 檔匯入匯出（Tempo 變化延後） | 完成，已合併（PR #14）；尚未在開發者的 Windows 電腦上實機試用 |
| **M3d** | 對標 Logic Pro：內建樂器音色、鼓組、AI 換音色 | 本地實作完成；待 CI 編譯與測試，尚未在 Windows 實機驗證 |
| **M3e** | 鋼琴卷簾的複製、剪下、貼上；量化強度與長度 | 進行中（PR #16 審查中）；尚未在開發者的 Windows 電腦上實機試用 |
| **編輯流程 E** | 對標 Logic Pro：多選與複製貼上（片段、MIDI 音符、程式內剪貼簿、`duplicate_clip`） | 本分支已實作；等待雲端編譯、測試與審查，尚未本機編譯 |
| **M3f** | MIDI 鍵盤即時彈奏（選輸入，彈奏打開片段的樂器音軌） | 進行中（PR #17 審查中）；尚未在開發者的 Windows 電腦上實機試用 |
| **M3g** | Tempo 變化（專案格式版本 3 與遷移、時間軸尺規上新增／修改／刪除） | 與整合分支合併處理中；本次只做靜態核對，待編譯與測試；尚未在開發者的 Windows 電腦上實機試用 |
| **M4a** | Mix 工作區：每軌音量推桿、聲像、M／S、電平表、總輸出 | 完成，已合併（PR #20）；尚未在開發者的 Windows 電腦上實機試用 |
| **M4b** | 內建效果器（EQ、壓縮、殘響、延遲）插入與參數 | 完成，已合併（PR #21）；尚未在開發者的 Windows 電腦上實機試用 |
| **M4c** | Automation：音量、聲像、效果器參數的曲線編輯 | 完成，已合併（PR #22）；尚未在開發者的 Windows 電腦上實機試用 |
| **M4d** | VST3 掃描與載入（效果器） | 完成，已合併（PR #23）；尚未在開發者的 Windows 電腦上實機試用 |
| **M4e** | Bus 路由：總線、音軌輸出選擇 | 完成，已合併（PR #24）；尚未在開發者的 Windows 電腦上實機試用 |
| **M5** | AI Integration（MVP 只做本機 BPM／Key 分析）：M5a 分析核心、M5b 接進介面 | 完成，已合併（M5a PR #11、M5b PR #25，皆經 Codex 審查並修正）；尚未在開發者的 Windows 電腦上實機試用 |
| M6 | AI Agent（不在 MVP）。M6a 助手核心＋規則解析＋專案工具；M6b AI Studio 助手面板；M6c MCP 伺服器（任何 MCP 用戶端透過同一套工具操作 AURORA）；M6d 本機小模型；M6e 雲端模型（使用者自己的 key、每月上限）。詳見 docs/AI_AGENT.md | M6a 已合併（PR #12）；M6b 已合併（PR #26）；M6c 已合併（PR #27）；M6d 已合併（PR #28）；M6e 進行中（PR 審查中）；尚未在開發者的 Windows 電腦上實機試用 |
| 編輯流程 C：節拍器與循環播放 | Count-in 預備拍、Cycle 循環播放與尺規手勢 | 已實作，待 CI 編譯與測試，尚未在 Windows 實機驗證 |
| M7 | 跨平台與產品化（不在 MVP）。M7a：Windows 安裝程式（CI 自動打包並測試安裝、啟動、移除）；M7b：macOS 冒煙測試與 .dmg（只在 CI）；M7c：iPad 版可編譯並打包未簽章 .ipa（只在 CI）；M7d：修復 iPad 編譯並提供免費側載步驟 | M7a–M7d 進行中；尚未在開發者的 Windows 電腦上實機試用 |

**MVP（v0.1）**：只做 Windows；多軌錄音剪輯、MIDI、基本混音、專案存讀與自動存檔、輸出 WAV、本機 BPM／Key 分析。

## 對標 Logic Pro：多選與複製貼上

- Arrange 與 Piano Roll 支援加選、框選、全選、一起拖動與刪除；複製、剪下、貼上、Ctrl+D 走 Command API，批次修改以 CommandBus 交易形成單一步驟 Undo。
- 音訊副本引用同一個來源檔，MIDI 音符副本使用現有的 `add_notes`／`delete_notes`／`change_notes` 命令。剪貼簿是單一 AURORA 專案工作階段內的程式記憶體資料，換專案時清除。
- AI 工具 `duplicate_clip` 可依片段 id 或音軌及片段序號重複音訊／MIDI 片段；內建解析器理解指定的中文與英文說法。
- 本地提交不編譯、不執行測試；雲端編譯、測試、審查及 PR 由後續流程負責。Windows 實機操作尚未驗證。

## 編輯流程 C：節拍器與循環播放交付紀錄

- 已實作：Transport 的節拍器與 Cycle 控制、Tracktion click 音量可用範圍的驗證、count-in 預備拍、尺規點擊／拖曳移動播放頭與 Shift-拖曳調整循環範圍；Cycle 透過專案命令支援 Undo／Redo，並隨 Edit 存檔。節拍器與 count-in 偏好只存在本機。
- 驗證狀態：已新增離線 click 渲染、count-in 後錄音靜音、Cycle 回跳與存檔重開、工具解析和 UI 冒煙檢查；本分支尚未編譯或執行測試。待 CI 編譯與測試，尚未在 Windows 實機驗證。

## M0a 交付紀錄

- 已完成：CMake 工程與預設（presets）、JUCE／Tracktion Engine／Catch2 版本鎖定、可啟動的 AURORA 視窗（建立 Tracktion Engine 並在狀態列顯示音訊裝置）、`--smoke-test`、`aurora_foundation` 模組與單元測試、Windows CI、AGENTS.md、本文件群。
- 驗證方式：雲端 Linux 編譯並執行測試與冒煙測試（僅開發檢查用）；Windows CI（GitHub Actions windows-latest）建置、3/3 測試與冒煙測試通過。尚未在開發者的 Windows 電腦上實機驗收。
- 尚未完成（屬於 M0b）：主選單、Transport Bar、Play／Stop、BPM 顯示、Arrange／Mixer／AI Studio 工作區、CommandBus、專案格式測試、macOS CI、docs/BUILD_MACOS.md、docs/BUILD_IPADOS.md。

## M0b 交付紀錄

- 已完成：Command API（`Command`／`CommandBus`：驗證、Undo/Redo、交易與失敗回復、歷史上限、未存檔判斷）、專案設定與三個命令（Tempo、拍號、名稱）、`.aurora/project.json` 讀寫（驗證、版本檢查、遷移入口、原子寫入、UTF-8 路徑）、主選單（File／Edit／View／Transport）、快捷鍵、Transport Bar（Play/Stop、可編輯 BPM、拍號）、四個工作區分頁、狀態列訊息、未存檔提示、macOS CI 編譯檢查、docs/PROJECT_FORMAT.md、docs/BUILD_MACOS.md、docs/BUILD_IPADOS.md。
- 驗證方式：雲端 Linux 編譯、26 個單元測試（含合併前自我審查補上的 3 個）、冒煙測試（會實際切換工作區、Play/Stop、改 Tempo 再 Undo）；Windows 與 macOS 由 CI 建置與測試。開發者已在 Windows 電腦上試用後同意合併。
- 刻意未做：Play/Stop 尚無聲音（M1 接上 Tracktion Transport）；工作區內容（M2 起）。

## M1a 交付紀錄

- 已完成：`core/engine` 模組（`EngineHost` 從 apps 移入、`EditSession` 包裝 Tracktion Edit、`ImportAudioClipCommand`）；File > Import Audio（Ctrl+I，WAV／AIFF／FLAC／Ogg，每個檔案放在新的音軌）；Play/Stop 接上 Tracktion Transport，播到最後一個片段結尾自動停止；Transport Bar 顯示播放位置；Transport > Go to Start（Home）；File > Audio Settings（Ctrl+,，輸出裝置、取樣率、緩衝區）；狀態列在裝置改變時更新；Arrange 暫時以清單顯示片段；Tempo／拍號同步到 Edit；docs/AUDIO_ENGINE.md。
- 驗證方式：雲端 Linux 編譯、37 個測試（原 26 個＋11 個引擎測試，其中一個以離線渲染確認匯入的聲音真的被播出）、冒煙測試（產生一秒的 WAV、匯入、播放、停止、播到結尾自動停止、從結尾重新播放、Undo 匯入、New／Open 專案清空 Edit）。Windows 與 macOS 的 CI 結果以 PR #3 頁面為準，本文件不預先宣稱通過。尚未在開發者的 Windows 電腦上實機試用（雲端沒有音效卡，聽得到聲音只能在實機確認）。
- 刻意未做：片段存檔（M1b）、錄音／輸出 WAV／總音量（M1c）、時間軸畫面（M2）。

## M1b 交付紀錄

- 已完成：專案格式版本 2（`edit.tracktionedit`＋`audio/`，版本 1 自動遷移）；存檔時把聲音檔複製進專案、相對路徑、同名檔編號；開檔還原片段，專案資料夾搬移後仍可開啟；遺失聲音檔的提示；損壞的軌道資料拒絕開啟且不影響目前專案；`ProjectContent` 介面讓 `core/project` 不依賴引擎；每 60 秒自動存檔、存檔或正常關閉時刪除、啟動時詢問還原；docs/PROJECT_FORMAT.md 更新。
- 驗證方式：雲端 Linux 編譯、55 個測試（M1a 的 37 個＋6 個自動存檔測試＋12 個存讀檔引擎測試，其中一個以離線渲染確認重開的片段真的有聲音）、冒煙測試（存檔、確認聲音被複製、New 後重開片段還在、開檔失敗時繼續播放、模擬當機後還原、存檔或 New 後快照立即刪除）。Codex 兩輪審查提出的問題已修正（見 PR #4 留言）。Windows 與 macOS 的 CI 結果以 PR 頁面為準。尚未在開發者的 Windows 電腦上實機試用。
- 刻意未做：定期備份資料夾、重新定位遺失的聲音檔、背景存檔（目前在 UI 執行緒同步進行）。

## M1c 交付紀錄

- 已完成：總音量推桿（Transport Bar 右側，-60 到 +6 dB，雙擊回到 0 dB）；`SetMasterVolumeCommand`（`set_master_volume`），一次拖動只算一個 Undo 步驟（CommandBus 交易）；總音量存在 Edit 裡，存檔重開後保留；新專案從 0 dB 開始（Tracktion 預設是 -3 dB）；File > Export WAV（Ctrl+E）把整個專案（0 秒到最後一個片段結尾）連同總音量離線渲染成 WAV，取樣率跟音訊裝置相同（沒有裝置時 48 kHz）、24 bit，先寫暫存檔成功才取代目標檔。
- 驗證方式：雲端 Linux 編譯、62 個測試（M1b 的 55 個＋6 個總音量與輸出測試：讀回輸出的 WAV，確認長度、格式、峰值，並確認 -6 dB 時峰值減半、輸出會停止播放；＋1 個交易中未存檔與拒絕存檔的測試）、冒煙測試（設定總音量、模擬拖動推桿只產生一個 Undo 步驟、拖動中按 Ctrl+S 會先結束拖動再存檔、輸出 WAV、存檔重開後總音量還在）。Codex 一輪審查的 3 個問題已修正（見 PR #5 留言）。Windows 與 macOS 的 CI 結果以 PR 頁面為準。尚未在開發者的 Windows 電腦上實機試用。
- 刻意未做：輸出進度視窗與取消（目前輸出時介面會停住直到完成）、選擇格式／取樣率的對話框、只輸出部分範圍、錄音（M1d）。

## M1d 交付紀錄

- 已完成：Transport Bar 的 Rec 按鈕與 Transport > Record（R 鍵）；Transport > Recording Input 選擇輸入；File > Audio Settings 可開啟輸入（最多一組立體聲）。錄音時既有的軌道照常播放（疊錄），輸入監聽關閉（避免喇叭回授）。按 R 或空白鍵停止：錄好的檔案以 `ImportAudioClipCommand` 放在新音軌的錄音起點，整次錄音是一個 Undo 步驟（「Record」）。已存檔的專案直接錄進 `<專案>/audio/`，未存檔的錄進「文件/AURORA/Recordings」，存檔時複製進專案。錄音中按 Ctrl+S、Ctrl+Z、New、Open、關閉等，會先停止錄音並保留錄好的內容。
- 驗證方式：雲端 Linux 編譯、64 個測試（M1c 的 62 個＋2 個錄音測試：用虛擬音效卡（Tracktion 的 HostedAudioDeviceInterface）輸入正弦波，確認錄出的檔案長度、能播出、能 Undo/Redo）、冒煙測試（以 UI 命令從頭到尾錄一段、錄音中不會在內容結尾自動停止、Undo/Redo、錄音中存檔會保留錄音；Codex 審查後補上：錄音中按 Ctrl+Z 會先加入這段錄音再由同一次 Undo 移除、錄音中關閉／New／Open 會先停止並保留錄音、關閉時因此會詢問是否存檔）。Windows 與 macOS 的 CI 結果以 PR 頁面為準。尚未在開發者的 Windows 電腦上實機試用（雲端沒有麥克風，能否真的錄到聲音只能實機確認）。
- 刻意未做：輸入監聽（耳機聽自己）、錄音電平表、Punch in/out、循環錄音、MIDI 錄音（M3）、選擇錄到哪一軌（M2 時間軸）。

## M2a 交付紀錄

- 已完成：Arrange 工作區換成真正的多軌時間軸（`ArrangeView`）：左側每條音軌的名稱、M（靜音）、S（獨奏）、X（刪除，右鍵選單也有）；上方以小節編號的尺規（依 Tempo 與拍號），點尺規或軌道移動播放位置；片段畫出名稱與波形（JUCE `AudioThumbnail`，在背景執行緒讀檔）；靜音或因別軌獨奏而聽不到的軌道片段變暗；播放時畫面跟著播放線翻頁；縮放（View > Zoom In／Out／Zoom to Fit，Ctrl+= ／Ctrl+- ／Ctrl+0、Ctrl+滾輪）、水平與垂直捲動。新命令 `add_track`（Edit > Add Track，Ctrl+T）、`delete_track`、`set_track_mute`、`set_track_solo`，都可 Undo/Redo，靜音與獨奏隨專案存檔。Undo／Redo 改為放回存下的音軌／片段副本（`EditItemSnapshot`），所以 id 不變，之後參照它們的命令在多次 Undo/Redo 後仍然有效（匯入也改成這樣）。AGENTS.md §15 改為每個 PR 由 Codex 在 GitHub 審查一輪，並加上「Review guidelines」。
- 驗證方式：雲端 Linux 編譯、72 個測試（M1d 的 64 個＋8 個音軌測試（含 Codex 審查後補上的：錄音中經由 CommandBus 執行音軌命令也會被拒絕）：新增與插入位置、刪除後 Undo 放回原位且保留片段與靜音、靜音與獨奏以離線渲染確認聲音真的消失或只剩獨奏軌、匯入→靜音→兩次 Undo→兩次 Redo 後 id 不變、片段快照、靜音與獨奏存檔重開後保留）、冒煙測試（Ctrl+T 新增音軌、M／S／X 與 Undo、縮放、點時間軸移動位置、畫出時間軸）。Windows 與 macOS 的 CI 結果以 PR 頁面為準。尚未在開發者的 Windows 電腦上實機試用。
- 刻意未做（M2b）：拖曳移動片段、修剪、分割、刪除單一片段、從檔案總管拖入檔案、選擇片段。也還沒做：音軌改名、調整軌道高度、對齊格線。

## M2b 交付紀錄

- 已完成：時間軸上點片段即選取（白框）；拖動片段本體移動位置，也可以拖到別的音軌；拖動片段左右邊緣修剪（聲音留在原本的時間位置，修剪左邊會一起移動檔案內的起點）；片段邊緣在 8 像素內會吸附到拍子，按住 Alt 拖動不吸附；拖動中只顯示預覽，放開滑鼠才執行一個命令，所以一次拖動是一個 Undo 步驟。Edit > Split at Playhead（S）：選取的片段在播放位置之下就切開它，否則切開播放位置下的所有片段（一個 Undo 步驟）；Edit > Delete Clip（Delete／Backspace）刪除選取的片段，音軌保留。從檔案總管把 WAV／AIFF／FLAC／Ogg 拖進時間軸：放在某條音軌上就從放開的位置起一個接一個放在那條音軌，放在最後一條音軌下方就各自放在新音軌；整次拖入是一個 Undo 步驟。新命令 `move_clip`、`trim_clip`、`split_clip`、`delete_clip`，`import_audio` 可指定目標音軌；分割的 Redo 讓右半邊保持同一個 id。錄音中這些命令與 `import_audio` 一律拒絕（命令驗證本身就檢查；錄好的內容在停止錄音後才匯入）。
- 驗證方式：雲端 Linux 編譯、81 個測試（M2a 的 72 個＋9 個片段編輯測試：移動後以離線渲染確認聲音跟著移動、移到別的音軌後靜音原音軌不影響它、修剪後被剪掉的部分無聲且其餘不變、超出檔案範圍的修剪被拒絕、分割後兩段接起來聲音不缺、分割→移動右半邊→Undo 兩次→Redo 兩次仍有效、刪除後 Undo 回到同一個 id、拖入到指定音軌、分割與修剪後存檔重開位置不變、把片段放回已滿的音軌會失敗且不改任何東西、一批匯入中有一個檔案失敗時整批撤回且 Undo 步數不變；並擴充錄音測試：錄音中片段命令與匯入（新音軌、指定音軌）也被拒絕）、冒煙測試（移到另一條音軌、修剪、按 S 分割、Delete 刪除、拖入兩個檔案到同一條音軌、拖到下方新增音軌，每個動作一個 Undo 步驟，拖入的檔案中有一個不是音訊時什麼都不加，全部 Undo 後回到原狀）。尚未在開發者的 Windows 電腦上實機試用（滑鼠拖曳的手感只能實機確認）。
- 刻意未做：多選片段、複製貼上、片段淡入淡出、片段音量、音軌改名、調整軌道高度、格線吸附開關選單、重疊片段的自動裁切（目前同一條音軌上重疊的片段會一起發聲）。

## M3a 交付紀錄

- 已完成：樂器音軌（`add_instrument_track`，外掛鏈第一個是 Tracktion 內建的 4OSC 合成器）；MIDI 片段（`create_midi_clip`，只能在樂器音軌，位置以拍表示）；音符命令 `add_notes`、`delete_notes`、`change_notes`（以音高＋開始位置指定音符，Undo 精確還原）；片段的移動、修剪、分割、刪除命令同時支援 MIDI 片段；專案結尾、輸出 WAV、分割都算進 MIDI 片段。Arrange：「+ Synth」按鈕與 Ctrl+Shift+T、雙擊建立一小節的片段、雙擊片段開啟鋼琴卷簾、MIDI 片段顯示音符縮圖；Compose：鋼琴卷簾（鍵盤、尺規、格線選擇、加／選／移／改長度／刪除音符、Delete 刪除選取的音符、縮放捲動）。詳見 docs/MIDI_ENGINE.md。
- 驗證方式：雲端 Linux 編譯、89 個測試（M2b 的 81 個＋8 個 MIDI 測試，以離線渲染確認音符有聲音、音高正確（440／880 Hz）、只在音符時間內發聲，以及存檔重開、輸出 WAV、刪除音軌再 Undo）、冒烟測試（在 UI 上建立樂器音軌、片段、音符並移動與刪除，每步一個 Undo）。Windows 與 macOS 的 CI 結果以 PR 頁面為準。尚未在開發者的 Windows 電腦上實機試用（聽得到聲音與滑鼠手感只能實機確認）。
- 刻意未做（M3b／M3c）：力度編輯、量化、試聽、框選、複製貼上、MIDI 鍵盤輸入與錄音、MIDI 檔匯入匯出、Tempo 變化、內建音色編輯器與第三方樂器外掛。

## M3b 交付紀錄

- 已完成：`quantize_notes`（以專案拍子對齊格線，只量化開頭）；試聽（`startNotePreview`／`stopNotePreview`，不是命令）；鋼琴卷簾的框選、Ctrl+A 全選、力度條（拖動改力度，選取中的一起改）、Quantize 按鈕與 Q 鍵、按住音符時聽到聲音。
- 驗證方式：雲端 Linux 編譯、91 個測試（M3a 的 89 個＋量化測試＋用虛擬音效卡確認試聽發聲的測試）、冒烟測試（改力度、量化與 Undo、全選）。尚未在開發者的 Windows 電腦上實機試用（試聽聲音與拖動手感只能實機確認）。
- 刻意未做：複製貼上、量化長度與強度、MIDI 鍵盤輸入。

## M3c 交付紀錄

- 已完成：`MidiFileIO`（讀 type 0／1 MIDI 檔、輸出 type 1）；File > Import MIDI（Ctrl+Shift+I）與拖入 .mid：每軌一條新的樂器音軌與片段，整次一個 Undo 步驟；File > Export MIDI。
- 驗證方式：雲端 Linux 編譯、93 個測試（M3b 的 91 個＋2 個 MIDI 檔測試）、冒烟測試（輸出 MIDI、再匯入成新音軌、一次 Undo 移除）。尚未在開發者的 Windows 電腦上實機試用。
- 刻意未做：Tempo 變化（專案目前只有一個 Tempo，改成 Tempo 曲線會牽動專案格式與所有以秒計的片段，另開一個任務）、控制器（踏板等）。MIDI 匯入會讀取檔案 Tempo 與中途變速，並按原曲時間放置音符。

## M3d 交付紀錄

- 本地實作：六種 4OSC 音色預設（含振盪器波形、調音、包絡、低通濾波與效果器）；可 Undo 的音色切換；程式合成的五種 GM 鼓聲與 Drum Kit；MIDI channel 10 自動選鼓組及匯出時保留 channel 10；鼓聲 WAV 隨專案存檔並使用相對路徑；缺失鼓聲列入音訊缺失清單。詳見 docs/MIDI_ENGINE.md。
- 驗證狀態：已新增 4OSC 頻譜差異與存檔重開渲染、五種 GM 鼓聲、鼓聲專案可攜性、缺失素材、MIDI channel 10 匯入／匯出的測試；本分支尚待編譯與執行測試，未在開發者 Windows 電腦實機驗證。
- 刻意未做：4OSC 音色編輯器、使用者自訂音色與第三方樂器插件。

## M3e 交付紀錄

- 已完成：Edit > Cut／Copy／Paste Notes（Ctrl+X／C／V），貼在播放位置（片段外時貼在複製的音符後面或片段開頭），剪下與貼上各一個 Undo 步驟；量化強度（100／75／50／25%）與「Lengths」（結尾也對齊格線）。引擎：`QuantizeOptions`、`NoteClipboard`。詳見 docs/MIDI_ENGINE.md。
- 驗證方式：合併 M4a–M5b 後，雲端 Linux 編譯、136 個測試全部通過（main 的 133 個＋新增 3 個測試：量化強度、量化長度、複製貼上含離線渲染確認貼上的音符有聲音）、冒烟測試 PASS（Ctrl+C／V／X 與 Undo、50% 加長度量化）。剪下失敗時（例如錄音中）保留原本複製的音符。Windows 與 macOS 的 CI 結果以 PR 頁面為準。尚未在開發者的 Windows 電腦上實機試用。
- 刻意未做：系統剪貼簿（跟別的程式交換音符）、複製整個片段、Swing 量化。

## M3f 交付紀錄

- 已完成：`EditSession::getMidiInputs`、`setLiveMidiInput`、`setLiveMidiTrack`（Tracktion 的 MIDI 輸入路徑，監聽一直開；不是命令，不存進專案）；Transport > MIDI Keyboard 選單（預設 All MIDI Ins）；彈奏打開片段的樂器音軌，沒有就第一條樂器音軌；`testing::HostedAudio::process (buffer, midi)` 讓測試從虛擬 MIDI 輸入彈奏。
- 驗證方式：合併 M4a–M5b 後，雲端 Linux 編譯、136 個測試全部通過（main 的 133 個＋3 個：2 個用虛擬音效卡與虛擬 MIDI 輸入確認發聲、停止、換音軌、刪除音軌、存檔不含路由的測試，1 個確認停止時改 Delay 長度（會重建播放圖）後鍵盤仍有聲音）、冒烟測試 PASS（預設輸入、彈奏的音軌、選單選 Off 與選輸入不改專案）。沒有接實體 MIDI 鍵盤試過；尚未在開發者的 Windows 電腦上實機試用（實際延遲與手感只能實機確認）。
- 刻意未做：MIDI 錄音、記住選的輸入、在 Arrange 點音軌決定誰發聲。

## M3g 交付紀錄

- 已完成項目（PR18 原始提交）：`ProjectSettings::tempoChanges`、`validateTempoChanges`、可復原的 `SetTempoChangesCommand`、`project::TempoMap`、格式 v3 與舊版遷移；Arrange 尺規依 Tempo map 繪圖並可新增／修改／刪除變化；Tracktion Tempo 序列、MIDI 匯出與 Automation 隨拍更新。整合後也保留 Cycle 欄位與 Shift 拖曳，Tempo map 位置與引擎之間明確換算分母拍和四分音符拍。
- 驗證狀態：PR18 原始分支的雲端建置、測試與冒煙結果記錄在該 PR；本次合併處理因任務環境沒有編譯器，只完成原始碼與文件的靜態核對，尚未編譯或執行測試，也沒有在開發者的 Windows 電腦上實機試用。
- 刻意未做：漸變（Ramp）、拖動 Tempo 標記、拍號變化、匯入 MIDI 檔時採用檔案裡的 Tempo 變化。

## M4a 交付紀錄

- 已完成：`set_track_volume`、`set_track_pan`（可 Undo、存檔）；`EditSession::getMeterLevels()`；Mix 工作區（每軌通道：聲像、M／S、推桿、電平表；總輸出推桿與電平表），一次拖動一個 Undo 步驟。詳見 docs/AUDIO_ENGINE.md。
- 驗證方式：雲端 Linux 編譯、96 個測試（M3c 的 93 個＋3 個混音測試：輸出 WAV 確認 -6 dB 時音量減半、完全向左時右聲道無聲、Undo 還原；存檔重開保留；用虛擬音效卡播放，確認播放中的音軌與總輸出電平表有數值、空音軌與靜音後沒有、刪除音軌後安全）、冒烟測試（Mix 工作區拖動推桿與旋鈕各為一個 Undo 步驟、靜音、截圖）。尚未在開發者的 Windows 電腦上實機試用（電平表的動態只能實機看）。
- 刻意未做：效果器（M4b）、Automation（M4c）、VST3（M4d）、Bus（M4e）、通道改名與顏色。

## M4b 交付紀錄

- 已完成：每條音軌的效果器插入鏈（EQ、Compressor、Reverb、Delay，Tracktion 自帶插件）；`add_effect`、`remove_effect`、`set_effect_parameter`、`set_effect_enabled`（可 Undo、存檔）；Mix 工作區的「+ FX」、效果器按鈕與設定面板。詳見 docs/AUDIO_ENGINE.md。
- 驗證方式：雲端 Linux 編譯、102 個測試（含 5 個效果器測試：離線渲染確認 Reverb 與 Bypass、Delay 長度真的改變延遲時間；播放中改 Delay 長度；存檔重開；刪除音軌再 Undo）、冒烟測試（Mix 工作區新增 EQ 與 Reverb、用滑鼠轉 Room Size 旋鈕是一個 Undo 步驟、Bypass、Remove 與 Undo、截圖）。尚未在開發者的 Windows 電腦上實機試用（聲音好不好聽只能實機聽）。
- 刻意未做：拖曳調整效果器順序、預設集（presets）、效果器的圖形介面（EQ 曲線等）、總輸出上的效果器、外部插件（M4d）。

## M4c 交付紀錄

- 已完成：音軌音量、聲像與效果器參數的 Automation 曲線；`set_automation`（可 Undo、存檔）；Arrange 下方的 Automation 編輯器（點擊新增、拖動、雙擊刪除）。詳見 docs/AUDIO_ENGINE.md。
- 驗證方式：雲端 Linux 編譯、108 個測試（含 3 個 Automation 測試：離線渲染確認音量曲線改變不同時間的音量、聲像曲線讓左右聲道依時間改變、效果器參數跟著曲線；4096 點可以、4097 點被拒絕；存檔重開與刪除音軌再 Undo 後聲音和存檔前一樣）、冒烟測試（用合成的滑鼠事件直接送給曲線元件：新增兩點、拖動一點、拖過相鄰點時停在相鄰點、雙擊刪除，每個都是一個 Undo 步驟，Undo／Redo、換參數、截圖；這不經過作業系統的滑鼠輸入與 JUCE 的事件分派，真實操作要在 Windows 實機確認）。尚未在開發者的 Windows 電腦上實機試用。
- 刻意未做：曲線形狀（只有直線連接）、多選與複製貼上點、隨片段移動的 Automation、錄製 Automation（播放中轉推桿寫入）、總輸出的 Automation。

## M4d 交付紀錄

- 已完成：VST3 效果器插件的掃描（另一個行程，可取消，清單保存）、加到音軌（`add_effect` 的插件版本，可 Undo、存檔）、插件參數旋鈕與插件自己的視窗、沒安裝時保留設定並讓聲音通過；Mix 工作區「+ FX」的 Plug-ins 與 Scan。詳見 docs/AUDIO_ENGINE.md。
- 驗證方式：雲端 Linux 編譯、112 個測試（含 4 個插件測試，用跟測試一起編譯的真 VST3「AURORA Test Gain」：掃描、離線渲染確認音量真的改變、Undo、存檔重開、沒安裝時）、冒烟測試（設定 `AURORA_SMOKE_VST3_FOLDER` 時：在另一個行程掃描、從 + FX 加入、用滑鼠轉插件的 Gain 旋鈕是一個 Undo 步驟、開插件視窗、移除時視窗關閉、Undo、截圖；Windows CI 也設定了這個資料夾）。尚未在開發者的 Windows 電腦上實機試用，也還沒用真實的商業插件試過。
- 刻意未做：樂器插件（VST3 Instrument）、macOS Audio Unit、插件延遲補償的顯示、插件預設集、自訂掃描資料夾的介面（目前只掃系統標準資料夾）、插件黑名單管理介面。

## M4e 交付紀錄

- 已完成：總線（`add_bus`）、音軌輸出到總線或總輸出（`set_track_output`，可 Undo、存檔），拒絕迴圈；刪除總線時音軌改送總輸出、Undo 送回；Mix 工作區的 BUS 通道、輸出選單與「+ Bus」。詳見 docs/AUDIO_ENGINE.md。
- 驗證方式：雲端 Linux 編譯、115 個測試（含 3 個總線測試：離線渲染確認總線推桿與靜音作用在總和上、獨奏、迴圈與不合法的目的地被拒絕、刪除總線與 Undo、存檔重開、上方插入音軌後路由不變）、冒烟測試（Mix 按「+ Bus」、用輸出選單把音軌送到總線是一個 Undo 步驟、總線的選單不列出自己、Undo／Redo、截圖）。尚未在開發者的 Windows 電腦上實機試用。
- 刻意未做：Aux Send（一條音軌同時送一部分到總線）、側鏈、總線資料夾（把音軌收合在總線下）、拖曳排序通道。

## M5a 交付紀錄

- 已完成：新模組 `core/analysis`（純 C++20，無第三方程式碼）：`estimateTempo`（頻譜通量起音包絡＋自相關，70–180 BPM 可調範圍、信心度、取消、只分析開頭 N 秒）與 `estimateKey`（頻譜峰色度＋Krumhansl–Kessler 24 調輪廓）。詳見 docs/AUDIO_ANALYSIS.md。
- 驗證方式：雲端 Linux 編譯、129 個 ctest 測試（合併 M4e 後的 main 加上 14 個分析測試，測試音訊全部是程式合成的節拍器、鼓組、和弦進行）。Windows 與 macOS 的 CI 結果以 PR 頁面為準。真實歌曲的準確度尚未評估。
- 刻意未做（M5b）：介面上分析選取的片段、把偵測到的速度設為專案速度、背景工作與進度、結果存進專案。

## M5b 交付紀錄

- 已完成：AI Studio 工作區的「Music Analysis」面板（每個音訊片段的速度與調性、Analyse／Again、Analyse All、Use Tempo 提供偵測值、兩倍、一半）；Edit > Analyse Tempo & Key（Ctrl+Shift+A）；背景分析執行緒 `ClipAnalyser`；`engine::decodeMonoAudio`；`analysis::ClipAnalysisStore`。改專案速度走 `SetTempoCommand`，一個 Undo 步驟。詳見 docs/AUDIO_ANALYSIS.md。
- 驗證方式：雲端 Linux 編譯、133 個測試（M4e 的 115 個＋14 個分析＋1 個結果存放＋3 個讀檔與讀檔後分析）、冒煙測試（見 AUDIO_ANALYSIS.md）。Windows 與 macOS 的 CI 結果以 PR 頁面為準。尚未在開發者的 Windows 電腦上實機試用；真實歌曲的準確度尚未評估。
- 刻意未做：把結果存進專案、分析 MIDI 片段、調性中途改變、依分析結果自動對齊片段（拉伸）、進度百分比。

## M7a 交付紀錄

- 已完成：Windows 安裝程式（Inno Setup 6.7.1，腳本 `packaging/windows/AURORA.iss`），以 CMake 目標 `aurora_installer` 產生 `build/windows-msvc/installer/AURORA-Setup-<版本>-x64.exe`。預設只裝給目前使用者、不需要管理員權限（安裝第一頁可改成所有使用者）；開始選單捷徑、可選的桌面捷徑、完成後可直接啟動；安裝 `LICENSE.txt`、`THIRD_PARTY_LICENSES.md` 與 `SOURCE.txt`（這個版本對應的原始碼網址與 commit，AGPL-3.0 第 6 條）；可從「設定 > 應用程式」移除，移除時不動使用者資料（`%APPDATA%\AURORA`、文件裡的專案與錄音）。新版本以相同 AppId 直接覆蓋舊版。Windows CI 每次都會產生安裝程式，並以 `packaging/windows/test-installer.ps1` 靜默安裝到暫存資料夾、執行安裝後的 `AURORA.exe --smoke-test`、靜默移除並確認檔案與捷徑都被刪掉；安裝程式作為 CI 成品上傳。
- 驗證方式：雲端 Linux 確認設定不受影響（安裝程式只在 Windows 建立）；安裝、啟動、移除的實際結果以 PR 頁面的 Windows CI 為準。尚未在開發者的 Windows 電腦上實機試用。
- 刻意未做：程式碼簽章（沒有憑證，Windows SmartScreen 會顯示「未知的發行者」）、程式圖示、自動更新、.aurora 檔案關聯（.aurora 是資料夾，不是單一檔案）、安裝程式中文介面。

## M7b 交付紀錄

- 已完成：macOS CI 加上冒煙測試（啟動 `AURORA.app`、跑完與 Windows 相同的自動操作後自己結束）與磁碟映像：CMake 目標 `aurora_macos_dmg`（`packaging/macos/make-dmg.sh`）產生 `AURORA-<版本>-macOS-arm64.dmg`，內含臨時簽章（ad-hoc）的 `AURORA.app`、Applications 捷徑、授權文件與 `SOURCE.txt`；CI 掛載後檢查內容與簽章並上傳。
- 驗證方式：只在 GitHub Actions 的 macOS runner 上，結果以 PR 頁面的 macOS CI 為準。專案沒有 Mac，**沒有人在 Mac 上看過或操作過 AURORA**；冒煙測試只證明能啟動與結束，不能證明畫面或聲音正確。
- 刻意未做：Apple 開發者簽章與公證（需要付費帳號）、Intel Mac 版本、Audio Unit 插件宿主。

## M7c 交付紀錄

- 已完成：CMake 預設 `ios`（Xcode、iPadOS 16.0 以上、arm64 實機、未簽章、不建測試）；同一個 App 在 iOS 上只支援 iPad、橫向全螢幕、麥克風權限說明、「檔案」App 可存取文件資料夾；`packaging/ios/make-ipa.sh` 打包未簽章的 `AURORA-<版本>-iPadOS-unsigned.ipa`；新的 CI `.github/workflows/ios.yml` 編譯、檢查 Info.plist（實機版本、只限 iPad）後上傳 .ipa。沒有改任何 C++ 程式碼。
- 驗證方式：只在 GitHub Actions 的 macOS runner 上編譯，結果以 PR 頁面的 iPadOS CI 為準。**沒有人在 iPad 上安裝或執行過**；未簽章的 .ipa 需要開發者用自己的 Apple ID 簽章才能安裝（見 docs/BUILD_IPADOS.md）。
- 刻意未做：觸控介面、AVAudioSession 中斷與背景處理、AUv3 插件宿主、簽章與上架。

## M7d 交付紀錄

- 已完成：iOS 建置關閉 JUCE VST3 插件宿主；iOS 不編譯或啟動插件掃描子進程，Mix 工作區的插件選項會顯示為不可用；新增免費側載中文步驟（docs/INSTALL_IPAD.md），並從 README 與 iPadOS 建置文件連結到該指南。
- 驗證方式：iPadOS 只能由 GitHub Actions 的 iPadOS build check 編譯；這次變更的 CI 建置結果以該分支的 workflow 執行紀錄為準。**只做 CI 編譯，沒有在 iPad 上安裝或測試。**
- 刻意未做：觸控介面、AUv3 插件宿主，以及 iPad 實機測試。
- 合併 M6 後補上：Windows 安裝程式一起安裝 `aurora-mcp.exe`（M6c），CI 的安裝測試也檢查它被安裝與移除。
