# 音訊引擎（M2b 現況）

AURORA 不自己寫 DAW 引擎，而是使用 Tracktion Engine（版本鎖定在 `cmake/AuroraDependencies.cmake`）。本文件說明 AURORA 如何包裝它。

## 模組：`core/engine`（`aurora_engine` 靜態函式庫）

唯一可以 include Tracktion 的 AURORA 模組，而且只在 `.cpp` 檔中 include。私有的 `src/EngineHostImpl.h` 只有前置宣告，讓 `EditSession` 取得 `EngineHost` 擁有的 Engine。公開標頭完全不出現 Tracktion 型別（不透明的 `Impl`），對外只用 AURORA、JUCE 與標準型別，所以桌面程式與測試不會直接依賴 Tracktion。JUCE 與 Tracktion 的模組只在這裡編譯一次，桌面程式與引擎測試只連結 `aurora::engine`。

| 類別 | 責任 |
|---|---|
| `EngineHost` | 建立並擁有整個程序唯一的 `tracktion::Engine`（AGENTS.md §12）。提供 `describeAudioDevice()` 給狀態列、`getAudioDeviceManager()`（JUCE 型別）給音訊設定視窗與裝置變更通知；Tracktion Engine 本身只能經由私有的 `EngineHostAccess`（`src/EngineHostImpl.h`）取得。安裝 `AuroraUIBehaviour`：Tracktion 的長時間工作（離線渲染等）在呼叫的執行緒上同步跑完，沒有進度視窗。 |
| `EditSession` | 包裝目前專案的 `tracktion::Edit`。Transport（`play`／`stop`／`isPlaying`／位置、`playFromStartIfAtEnd`、`stopIfPastEnd`）、`measureOutputPeak`（離線渲染峰值）、`applySettings`（Tempo、拍號）、片段查詢（`getAudioClips`、`getContentEndSeconds`），以及只給命令呼叫的內容變更：`insertAudioClip`、音軌（`getAudioTracks`、`insertAudioTrack`、`removeTrack`、`setTrackMute`／`setTrackSolo`）、快照（`snapshotTrack`／`restoreTrack`、`snapshotClip`／`removeClip`／`restoreClip`）。`reset()` 換成空的 Edit（新建、開啟專案時）。 |
| `SetMasterVolumeCommand` | 命令名稱 `set_master_volume`（`MixerCommands.h`）。驗證範圍 -60 到 +6 dB；`apply()` 記下原本的值再設定 Edit 的總音量；`revert()` 還原。推桿拖動時 `AppController` 開一個 CommandBus 交易，拖動中的每個值都是一個命令，放開時 commit，所以一次拖動只有一個 Undo 步驟。 |
| `ImportAudioClipCommand` | 命令名稱 `import_audio`。驗證檔案存在、是引擎讀得懂的音訊、起點 ≥ 0；`apply()` 在最後面加一條新音軌並放入整個檔案；`revert()` 移除這條新音軌；Redo 放回同一條音軌與片段（id 相同）。 |
| `MoveClipCommand`／`TrimClipCommand`／`SplitClipCommand`／`DeleteClipCommand` | 命令名稱 `move_clip`、`trim_clip`、`split_clip`、`delete_clip`（`AudioClipCommands.h`，M2b）。移動（可換音軌）、修剪（聲音留在原時間位置，範圍不得超出檔案）、在片段內部分割、刪除單一片段（音軌保留）。Undo 一律放回執行前的片段快照；分割的 Redo 放回第一次分割後的兩段，所以右半邊 id 不變。錄音中拒絕。`ImportAudioClipCommand` 可指定目標音軌（拖入檔案時），此時只加片段、Undo 只移除片段。 |
| `AddTrackCommand`／`DeleteTrackCommand`／`SetTrackFlagCommand` | 命令名稱 `add_track`、`delete_track`、`set_track_mute`、`set_track_solo`（`TrackCommands.h`）。新增空音軌（沒有自己的名稱，顯示為「Track 位置」）；刪除音軌連同片段，Undo 放回原位；靜音／獨奏記下原值以便還原。驗證音軌存在。 |

## 音訊匯入與拖放

- File > Import Audio 與 Arrange 拖放都接受 WAV、MP3、AIFF、FLAC、Ogg。MP3 以 JUCE 的 `AudioFormatManager` 在背景執行緒解碼成 24-bit WAV；訊息執行緒收到完成通知後，才以 `ImportAudioClipCommand` 匯入 WAV，因此一次 Undo 會完整移除匯入的軌道與片段。解碼期間狀態列顯示檔名，匯入失敗會顯示原因。
- 解碼 WAV 存到目前的錄音資料夾：已儲存專案為 `<專案>/audio/`，未儲存專案為「文件/AURORA/Recordings」。保留原檔名主體，若 WAV 已存在則在檔名後加數字；解碼不會覆寫錄音或素材。
- 音訊拖到樂器軌或 Bus 時，AURORA 會改在新的音訊軌建立片段，並在狀態列說明原因。一般音訊軌仍會沿用原本的目標軌行為。

## 規則

- **只有訊息（UI）執行緒呼叫 `EditSession`。** Tracktion 在自己的音訊執行緒播放；AURORA 沒有程式在音訊執行緒中執行，也不等待它（AGENTS.md §4）。
- **內容變更只經由 Command。** `insertAudioClip`／`removeAudioClip` 只由命令呼叫，因此匯入可 Undo/Redo，之後 AI 也只能送命令。
- **Undo 只用 AURORA 的 `CommandBus`。** Edit 建立時只保留 1 層 Tracktion Undo，每次變更後清空，避免兩套 Undo 互相干擾。
- **Tempo、拍號以 `ProjectSettings` 為準。** `AppController` 在專案每次變更（含 Undo/Redo）後呼叫 `applySettings`，把值複製到 Edit。
- **Tempo 變化（M3g）。** `applySettings` 把開頭 Tempo 與 `tempoChanges` 寫成 Tracktion 的 Tempo 序列：每一段是跳變（Tracktion 的 curve = 1），不是漸變。專案 Tempo 變化的位置以拍號分母音符表示；套用時換成 Tracktion 使用的四分音符拍。只有和目前序列不同時才重建；重建前後用 Tracktion 的 `EditTimecodeRemapperSnapshot`，讓每個片段留在原本的拍上（音訊片段只移動，不變速）；Tracktion 的 remapper 只移動音量與聲像的曲線，所以 `applySettings` 自己把其他 Automation 曲線（內建效果器與 VST3 插件參數）的點也換成引擎拍、重建後換回時間，再立刻更新 Automation 串流。Undo 把 Tempo 改回去，片段也回到原來的時間。`project::TempoMap`（純 C++）同時提供分母拍與引擎四分音符拍的換算；測試會對照 Tempo map 和 EditSession 的時間。Tracktion 播放 20–300 BPM，專案中更快的 Tempo 以 300 播放（M3g 之前就是如此）。
- **開著的 Edit 一律使用絕對路徑；只有寫出去的 `edit.tracktionedit` 使用相對路徑。** 細節見 PROJECT_FORMAT.md。
- **存檔與開檔（`ProjectContent`）**：`saveContent` 在 Edit 狀態的**副本**上改寫路徑、複製聲音（相同內容沿用）、原子寫入 `edit.tracktionedit`，開著的 Edit 完全不變，所以存檔不需要經過 CommandBus；`loadContent` 先讀成新的 Edit（相對路徑轉成絕對路徑），成功才停止並換掉舊的，失敗時舊的照常播放；`writeSnapshot` 寫自動存檔用的副本（絕對路徑、不複製、不改目前的 Edit）。
- **總音量**：Tracktion Edit 的 master volume 外掛。新 Edit 從 0 dB 開始（`defaultMasterVolumedB = 0`）。值存在 `edit.tracktionedit` 裡，所以隨專案存檔、開檔。只由 `SetMasterVolumeCommand` 修改。
- **輸出 WAV（`exportWav`）**：用 `tracktion::Renderer::renderToFile` 離線渲染 0 秒到最後一個片段結尾，`useMasterPlugins = true`（包含總音量，也就是聽到的聲音）。先寫成目標旁邊的暫存檔，成功才搬到目標檔名，失敗時不留下半個檔案、也不破壞原本的檔案。空專案、取樣率或位元深度不合法時拒絕。輸出不改變專案，所以不是命令。會停止播放；在 UI 執行緒同步完成（還沒有進度視窗）。
- **錄音**：`startRecording(input)` 在 Edit 最後加一條**暫時的**音軌，把輸入（Tracktion `WaveInputDevice`）接到它並開啟錄音，然後以錄音模式啟動 Transport（既有軌道照常播放）；輸入監聽設為 off。`stopRecording()` 停止（Tracktion 寫完檔案並建立片段）、取得每個錄好的檔案與起點，再把暫時音軌刪掉，Edit 回到錄音前的樣子。`AppController` 接著在一個 CommandBus 交易（「Record」）裡為每個檔案執行 `ImportAudioClipCommand`，所以錄音和匯入一樣經過 Command API、可 Undo/Redo；Tracktion 自己的 Undo 歷史照樣清空。錄音中 `stopIfPastEnd` 不會停止，也不會自動存檔。錄音檔的位置由 Edit 的 `editFileRetriever` 決定（`setRecordingFolder`）：已存檔的專案是 `<專案>/audio/`，未存檔的是「文件/AURORA/Recordings」。
- **`resolveImportFile`**：匯入命令的 Redo 若原始檔已被刪除，改用上次存檔時複製進專案的檔案（放回快照時也一樣）。
- **快照與 id（M2a）**：Undo/Redo 不重新建立音軌或片段，而是放回 `EditItemSnapshot`（Tracktion 狀態樹的副本，包含 id），所以 id 經過 Undo/Redo 不變，之後參照它的命令仍然有效。Tracktion 在別處（例如播放圖）仍持有已刪除的音軌或片段物件時，會以 id 重用那個物件，而它仍指向自己原本的狀態樹；所以 `restoreTrack`／`restoreClip` 會放回那棵原本的樹（先套上快照的屬性），最後再確認物件與 Edit 用的是同一棵樹，否則回報失敗。片段要放回另一條音軌時，先確認那條音軌還放得下（Tracktion 每軌片段上限），放不下就直接回報失敗、什麼都不改；插入仍失敗時把片段放回原來的音軌與位置。放回已靜音或獨奏的音軌後呼叫 `Edit::updateMuteSoloStatuses()`（Tracktion 插入時不會自己更新）。
- **靜音／獨奏**：用 Tracktion 音軌本身的 mute／solo；有任何軌獨奏時，沒有獨奏的軌聽不到。存在 `edit.tracktionedit` 裡。

## 播放（AppController）

- Play/Stop（空白鍵）呼叫 `EditSession::playFromStartIfAtEnd()`／`stop()`；從結尾或結尾之後按 Play 會從頭開始。
- 每秒 30 次的 UI 計時器呼叫 `AppController::updateTransport()`：`EditSession::stopIfPastEnd()` 在播到最後一個片段結尾時自動停止，然後更新 Transport Bar 的位置。
- Go to Start（Home）把位置移回 0。
- Transport Bar 右側的 MASTER 推桿調整總音量（見上方 `SetMasterVolumeCommand`）；Undo/Redo、開檔後推桿會跟著更新。
- File > Export WAV（Ctrl+E）：選檔名後呼叫 `AppController::exportWavFile`，取樣率用目前音訊裝置的設定（沒有裝置時 48 kHz），24 bit。空專案時這個選項是灰的。
- File > Audio Settings 開啟 JUCE 的裝置選擇視窗（輸出與輸入）。開啟的每個輸入（或立體聲對）出現在 Transport > Recording Input。
- Rec 按鈕／Transport > Record（R）開始與停止錄音；錄音中按空白鍵也會停止並保留。錄音中執行其他命令（Ctrl+S、Ctrl+Z、New、Open、關閉）會先停止錄音並加入錄好的片段（一個 Undo 步驟）；所以錄音中按 Ctrl+Z 會移除剛錄的這段，錄音中關閉或 New／Open 會詢問是否存檔（`AppController::needsDiscardConfirmation`）。裝置設定由 Tracktion 的 DeviceManager 自動保存；狀態列在裝置改變時更新。

## 節拍器與循環播放（編輯流程 C）

- Transport > Metronome 與 `set_metronome` 控制節拍器。音量以 dB 表示；Tracktion Engine v3.2.0 的 click track 線性音量範圍為 0.2–1.0，因此 AURORA 接受約 -13.98 到 0 dB。超出範圍或非有限值會在套用前拒絕。
- 節拍器開關、音量和 count-in 是本機使用者偏好，不寫入 `.aurora` 專案，也不加入專案 Undo 歷史。設定存於 AURORA 的應用程式偏好；開啟另一個專案不會改變這些偏好。
- Count-in 使用 Tracktion 的 click track range，在錄音正式開始前播放一小節預備拍；開始時間由當前 Tempo 序列把播放位置換成拍、往前一小節，再換回秒，因此會跨過中途 Tempo 變化。若使用者關閉節拍器但選擇 count-in，預備拍期間會暫時播放 click，錄音開始時即停止；正常播放不會因此啟用節拍器。
- Transport > Cycle 使用 Edit 的 loop range 與 loop 開關，範圍隨專案存檔並可 Undo／Redo。Arrange 尺規一般點擊或拖曳移動播放頭；Shift-拖曳建立、移動或調整循環範圍。
- 新增測試覆蓋 click 的音訊渲染、關閉時靜音、count-in 預備拍期間有聲且正式錄音時靜音、循環播放回跳與專案存檔重開、音量範圍、AI 工具解析及尺規／選單冒煙流程。此分支依任務要求尚未編譯或執行測試；Windows 實機操作仍待開發者驗收。

## 混音（M4a）

- 每條音軌的音量與聲像用 Tracktion 音軌自帶的 `VolumeAndPanPlugin`：`EditSession::setTrackVolumeDb`（-60 到 +6 dB）、`setTrackPan`（-1 左到 +1 右），只由 `SetTrackVolumeCommand`（`set_track_volume`）與 `SetTrackPanCommand`（`set_track_pan`）呼叫，可 Undo，隨專案存檔（屬於 Edit）。
- 推桿或旋鈕的一次拖動包在 CommandBus 交易裡，是一個 Undo 步驟（與 M1c 的總音量相同；`AppController::beginFaderDrag`）。
- 電平表：`EditSession::getMeterLevels()` 在訊息執行緒讀取 Tracktion 的 `LevelMeasurer`（每條音軌的 `LevelMeterPlugin` 與播放中的總輸出 `masterLevels`）。每個 measurer 登記一個 `LevelMeasurer::Client`，用弱參照，所以刪除音軌或重建播放圖時不會留下懸空的指標。音訊執行緒只做 Tracktion 原本就做的量測；AURORA 不在音訊執行緒加任何程式碼。注意：Tracktion 的量測本身在音訊執行緒取用短暫的自旋鎖（`LevelMeasurer` 的 `RealTimeSpinLock` 與每個 Client 的 `juce::SpinLock`），這在沒有任何人讀電平時也存在；讀取端（訊息執行緒）持鎖的時間只是複製幾個數字，不會進入系統等待，所以音訊執行緒最多自旋極短時間。若之後要完全避免，需要換成 AURORA 自己用 atomic 實作的量測插件（列為之後的工作）。UI 只在 Mix 工作區顯示時，每秒 30 次讀取。
- Mix 工作區（`MixView`）：每條音軌一條通道（名稱、聲像旋鈕、M／S、推桿、雙聲道電平表、dB 數值），右邊是總輸出（總音量推桿與電平表）。雙擊推桿回到 0 dB，雙擊旋鈕回到中央。

## 內建效果器（M4b）

- 四種效果器都用 Tracktion Engine 自帶的插件：EQ（4 段，`EqualiserPlugin`）、Compressor（`CompressorPlugin`）、Reverb（`ReverbPlugin`）、Delay（`DelayPlugin`）。沒有新增任何依賴。
- 每條音軌一條插入鏈（最多 8 個），位置在合成器（樂器音軌）之後、音軌推桿與聲像之前，所以推桿控制的是加過效果的聲音。效果器存在 Edit 裡，隨專案存檔。
- 引擎介面（`EditSession`）：`getTrackEffects`（每個效果器的 id、種類、是否啟用、每個參數的 id／名稱／數值／範圍／預設值／顯示文字）、`insertEffect`、`snapshotEffect`／`removeEffect`／`restoreEffect`（Undo 放回同一個 id、同一個位置、同樣的設定）、`setEffectParameter`、`setEffectEnabled`。參數就是 Tracktion 插件的可自動化參數（之後 M4c 的 Automation 會用同一組 id），Delay 另加「length」（毫秒）。
- 命令（`EffectCommands.h`）：`add_effect`、`remove_effect`、`set_effect_parameter`、`set_effect_enabled`，全部可 Undo，錄音中拒絕。旋鈕的一次拖動是一個 Undo 步驟（CommandBus 交易）。
- 即時安全：一般參數由 Tracktion 的參數機制傳到音訊執行緒（不分配記憶體）。Delay 的長度變長時需要更大的緩衝區，Tracktion 會在音訊執行緒裡配置；為了避免，改長度時先記下播放頭的準確位置、釋放播放圖（音訊執行緒不再使用該插件）、改值、再重建並從記下的位置繼續播放，所以播放中改長度會有很短的中斷。介面上 Delay 長度旋鈕放開時才送出。
- Mix 工作區：每條通道在推桿上方列出效果器，「+ FX」新增；點效果器在下方面板顯示它的設定（每個參數一個旋鈕，雙擊回到預設值）、On／Bypassed、Remove；右鍵選單有 Bypass 與 Remove。

## Automation（M4c）

- 可自動化的參數：每條音軌的音量、聲像，以及它每個效果器的參數（Delay 的長度除外，因為改它要重建播放圖）。`EditSession::getAutomatableParameters` 列出它們，key 是「效果器 id：參數 id」，音軌本身的音量與聲像用效果器 id 0。
- 曲線用 Tracktion 參數自帶的 `AutomationCurve`，存在 Edit 裡，隨專案存檔。音量曲線內部存的是推桿位置，介面與命令一律用 dB。
- 引擎介面：`getAutomation`（時間由小到大的點：秒、數值）、`setAutomation`（整條曲線一次換掉；檢查參數存在、數值在範圍內、時間不為負且由小到大、最多 4096 點）。換掉後立刻呼叫 `updateStream()`，不等 Tracktion 每 10 ms 的計時器，所以下一次播放或渲染就用新曲線；開專案、Undo 刪除的音軌或效果器時也會刷新。
- 命令：`SetAutomationCommand`（`set_automation`）記住原本的整條曲線，Undo 放回去。
- 即時安全：音訊執行緒只讀 Tracktion 事先算好的參數串流，AURORA 不在音訊執行緒加任何程式碼。
- 介面：Arrange 每條音軌標頭的「A」按鈕在時間軸下方開啟 Automation 編輯器（與上面的音軌同一條時間軸，捲動與縮放一起動）。左邊選參數、Clear、關閉；右邊點空白處新增一點、拖動一點改時間與數值（不會越過左右相鄰的點）、雙擊或右鍵刪除一點。每個手勢放開時送出一次命令，是一個 Undo 步驟。

## 外部插件 VST3（M4d）

- 在 Windows／macOS 開啟 JUCE 的 VST3 主機功能（`JUCE_PLUGINHOST_VST3=1`）；iOS 設為 `0`，因為 iPad 不支援 VST3。VST3 SDK 隨 JUCE 附帶，採 GPLv3 授權選項（與 AGPLv3 相容，見 docs/THIRD_PARTY_LICENSES.md）。桌面版目前只支援 VST3 效果器；樂器插件、macOS 的 Audio Unit 之後再做。
- 掃描（`EngineHost::scanForPlugins`）：在指定資料夾（預設是系統的標準 VST3 資料夾，`getDefaultPluginFolders`）與子資料夾裡找 VST3，加入 Tracktion 的已知插件清單；清單存在設定檔裡，下次啟動還在。檔案已不存在的插件會從清單移除。桌面程式在背景執行緒掃描，並讓 Tracktion 在**另一個行程**裡載入每個插件（AURORA.exe 以特殊命令列再啟動一次，`EngineHost::runPluginScanProcess`），所以掃描時當掉的插件不會讓 AURORA 當掉，只會列為「無法載入」。可以取消（關閉 AURORA 時會取消）。掃描前先試著啟動一次這個掃描行程；啟動不了（例如被防毒軟體擋住）就不掃描並顯示原因，不會退回在 AURORA 裡面掃描（Tracktion 預設會退回）。限制：掃描中途掃描行程當掉後若無法重新啟動，Tracktion 仍可能在 AURORA 裡掃描下一個插件。
- 測試與冒煙測試各用自己的設定資料夾（`EngineHost::Options::applicationName`），不會把測試插件加進使用者的清單。
- 載入（`EditSession::insertPluginEffect`，命令 `AddEffectCommand` 的插件版本，名稱仍是 `add_effect`）：放在效果器鏈裡，和內建效果器一樣可以移除、Bypass、改參數、Automation、Undo／Redo。參數是插件自己公開的參數（數值 0～1，顯示文字由插件提供），Tracktion 另加 Dry／Wet 兩個音量。
- 存檔：插件的完整狀態（包括參數以外的內部設定）由 Tracktion 存在 Edit 裡。開專案時插件沒有安裝：效果器仍在清單上，標示為不可用，聲音直接通過，狀態原封不動保存，回到有安裝的電腦就恢復。
- 插件視窗：`EditSession::showEffectWindow` 開啟插件自己的編輯畫面（Tracktion 的 `UIBehaviour::createPluginWindow`，由 EngineHost 提供）。移除效果器或關閉專案時視窗自動關閉。在插件視窗裡改的設定不經過 AURORA 的命令：AppController 約每秒、以及在任何其他改動／Undo／存檔／關閉之前，比較開著視窗的插件狀態（`EditSession::getPluginState`），有變就記成一個 `SetPluginStateCommand`（`set_plugin_state`，「Change Plug-in Settings」），所以專案會顯示未存檔，Undo／Redo 會還原／恢復這些設定。
- 即時安全：插件在音訊執行緒裡做什麼由插件決定（AURORA 管不到）；AURORA 自己不在音訊執行緒加任何程式碼。建立插件在訊息執行緒。
- Mix 工作區：「+ FX」選單多了「Plug-ins」（依廠商分組，列出掃描到的效果器插件）與「Scan for Plug-ins...」。插件的設定面板顯示前 12 個參數的旋鈕與「Open Window」；更多參數在插件自己的視窗裡。

## 總線（Bus）路由（M4e）

- 總線是一種沒有片段的音軌（Edit 裡的音軌加上 `auroraBus` 屬性，隨專案存檔），名稱「Bus 1」、「Bus 2」……。其他音軌（或其他總線）可以把聲音送到總線而不是總輸出；總線自己的推桿、聲像、效果器、M／S、Automation 作用在這些聲音的總和上，再送到總輸出（或另一條總線）。
- 用 Tracktion 自帶的音軌輸出路由（`TrackOutput::setOutputToTrack`），沒有新增任何依賴，音訊執行緒上沒有 AURORA 的程式碼。
- 引擎介面（`EditSession`）：`insertBusTrack`、`isBusTrack`、`getTrackOutput`（0 = 總輸出）、`setTrackOutput`、`getTracksRoutedTo`；`AudioTrackInfo` 多了 `bus` 與 `output`。
- 命令：`AddTrackCommand`（種類 bus，命令名稱 `add_bus`）、`SetTrackOutputCommand`（`set_track_output`），可 Undo，錄音中拒絕。拒絕：送到不是總線的音軌、送到自己、形成迴圈（A→B 之後 B→A，或經過多條總線繞回來）。總線不能放片段（匯入到它、拖片段到它都會被拒絕）。
- 刪除總線：先把送到它的音軌改送總輸出，再刪除；Undo 放回總線（同一個 id、推桿與效果器）並把那些音軌送回去。刪除被送到總線的音軌再 Undo，也會回到原本的總線。
- 注意：Tracktion 用「第幾條音軌」記錄輸出目的地，而且只有文字改變時才重新讀取；AURORA 在改路由與 Undo 放回音軌時都會強制重新讀取，存檔時 Tracktion 會依目前的順序重寫，所以插入或刪除上方的音軌不會讓路由跑掉（有測試）。改路由後也會重新計算「因總線靜音而靜音」的狀態。
- Mix 工作區：總線的通道標示 BUS，顏色稍亮；每條通道最下面有輸出選單（Master 或其他總線，不列出自己）；最後一條通道右邊有「+ Bus」。

## 測試

`tests/engine/`（`aurora_engine_tests`，自己的 `main()` 先建立 JUCE 與唯一的 EngineHost，測試結束後依序關閉）：

- 空 Edit、匯入、Undo/Redo、每次匯入一條新音軌、拒絕不存在／非音訊檔／負起點、Tempo 與拍號同步（M3g：`tests/engine/TempoTests.cpp` 另外對照 Tempo map 的分母拍／四分音符拍換算與 EditSession；確認 Tempo 變化時 MIDI 與音訊片段留在原本的引擎拍並在新時間發聲、存檔重開後 Tempo 變化還在、版本 2 專案開啟後沒有 Tempo 變化、MIDI 匯出依拍號把 Tempo 變化換成四分音符 tick、音量與效果器的 Automation 點跟著拍移動並可 Undo）、`reset()`、移動播放位置、播到結尾自動停止、從結尾按 Play 從頭開始。
- **總音量與輸出**（`ExportAndVolumeTests.cpp`）：新專案 0 dB、Undo/Redo、超出範圍拒絕、交易中多次設定只算一步、存檔重開後保留；輸出 WAV 後讀回檔案，確認長度（0 到片段結尾）、取樣率、位元深度、峰值，總音量 -6 dB 時峰值減半；空專案與錯誤設定拒絕且不動到原本的檔案。
- **片段編輯**（`ClipEditTests.cpp`，M2b）：移動（含換音軌）後以離線渲染確認聲音跟著走、修剪後剪掉的部分無聲、超出檔案範圍被拒絕、分割後聲音不缺且 Redo 保持 id、刪除與 Undo、拖入到指定音軌、存檔重開後位置與檔案內起點不變、放回已滿的音軌失敗且不改任何東西。
- **音軌**（`TrackTests.cpp`，M2a）：新增與插入位置、刪除後 Undo 回到原位並保留片段與靜音、靜音以離線渲染確認變成無聲、獨奏只聽到獨奏的軌、匯入→靜音→Undo 兩次→Redo 兩次後 id 不變、片段快照放回同一個 id、靜音與獨奏存檔重開後保留。
- **錄音**（`RecordingTests.cpp`）：用 `aurora::engine::testing::HostedAudio`（只給測試用，包裝 Tracktion 的 `HostedAudioDeviceInterface`）取代音效卡，一塊一塊送入正弦波：確認錄出一個檔案、長度正確、在錄音資料夾裡、加入後真的有聲音、Undo/Redo；不存在的輸入會被拒絕且不改任何東西。冒煙測試也用它經由 UI 命令從頭到尾錄一段。
- **效果器**（`EffectTests.cpp`，M4b）：新增、插入位置、改過設定再移除，Undo 後 id、順序與改過的設定都回來、每個參數都在範圍內、拒絕不存在的效果器／參數／超出範圍／第 9 個；離線渲染確認 Reverb 乾濕都為 0 時無聲、Bypass 後恢復原聲、Undo；Delay 全濕、無回授時聲音延後正好一個長度（150 ms 與 500 ms），Undo 還原；Compressor 的輸出增益 -6 dB 時音量減半、低門檻高壓縮比時聲音被壓低、Undo 後恢復；用虛擬音效卡播放「聲音—靜音—聲音」的檔案，在靜音段改 Delay 長度，之後仍是靜音、接著聽到第二段聲音（證明從原位置繼續播放，沒有跳回開頭）；存檔重開後效果器、參數、Bypass 都保留，合成器仍在；刪除音軌再 Undo，效果器以同樣 id 與設定回來。
- **Automation**（`AutomationTests.cpp`，M4c）：離線渲染確認音量曲線讓聲音隨時間變大變小、Undo 後恢復固定音量；聲像曲線（輸出 WAV 分左右聲道量）前一秒只有左聲道、之後只有右聲道；效果器參數跟著曲線走；拒絕不存在的參數、超出範圍、時間倒序；4096 點可以、4097 點被拒絕且不改原曲線；存檔重開與刪除音軌再 Undo 後，曲線還在而且聲音（左右聲道、前後兩段）和存檔前一樣。
- **外部插件**（`PluginEffectTests.cpp`，M4d）：用跟測試一起編譯的真 VST3「AURORA Test Gain」（`tests/plugins/TestGain`，只有一個 Gain 參數）：掃描找到它（名稱、廠商、格式），再掃描沒有新的、可取消、刪掉檔案後下次掃描移除；放到音軌上，離線渲染確認 Gain -6 dB 時音量減半、Bypass 恢復、移除再 Undo 後同一個 id 與設定、Undo／Redo；不認識的插件被拒絕；存檔重開後設定還在（-12 dB 時音量變四分之一）；清單裡沒有這個插件時開專案：效果器標示不可用、聲音直接通過、再存檔，重新掃描後再開，設定恢復；在插件視窗改設定（測試裡直接改插件）後記成一步：Undo 回到原聲、Redo 再變小聲，Undo 到插件被移除再 Redo 兩次，插件與改過的設定都回來。
- **總線**（`BusTests.cpp`，M4e）：兩條音軌送到總線後聲音相同、總線推桿 -6 dB 時總和減半、總線靜音時兩條都無聲、其中一條改回總輸出時只聽到那一條、獨奏送到總線的音軌仍經由總線聽到、獨奏總線本身時只聽到送進它的音軌、Undo／Redo；總線到總線可以、迴圈與送到自己被拒絕（包括經過三條總線的迴圈）、送到普通音軌或不存在的音軌被拒絕、總線不能放片段；刪除總線後音軌改送總輸出（音量恢復）、Undo 後送回總線；存檔重開保留總線與路由；在總線上方插入或刪除音軌後存檔重開，路由仍正確；刪掉 Bus 1 後新加的總線叫 Bus 1，不會有兩條 Bus 2。
- **離線渲染**：`measureOutputPeak`（內部用 `tracktion::Renderer::measureStatistics`）渲染 Edit，確認空專案是靜音、匯入 0.5 振幅的正弦波後峰值在 0.3～0.8 之間。這證明聲音確實經過引擎播放路徑，而且不需要音效卡，CI 也能跑。

桌面程式的 `--smoke-test` 另外產生一秒 WAV，經由 UI 命令匯入、播放、停止、播到結尾自動停止、從結尾重新播放、Undo；並檢查 New 與 Open 專案會停止播放、清空 Edit，Open 會套用專案的 Tempo。

## 片段多選與複製貼上

- Arrange 用 Shift／Ctrl 點擊加選，也可以在空白處拖曳框選；Ctrl+A 全選，Esc 清除選取。拖動一組片段時，時間差與音軌差保持一致，起點吸附到拍；Delete、剪下、貼上與 Ctrl+D 都透過命令執行。
- 複製剪貼簿保存 `EditItemSnapshot` 與原音軌 id、位置、長度。貼上時片段組以播放頭為基準保留相對位置，仍放回原音軌；原音軌不存在或類型不合時，整個 CommandBus 交易回復並在狀態列說明。
- `EditSession::duplicateClip` 從快照建立新的 Tracktion 片段。音訊副本沿用來源檔案路徑與片段內的起點／長度，不複製 WAV；MIDI 副本保留音符、內容起點與長度。`DuplicateClipCommand` 的 Undo 移除副本，Redo 放回同一個 id；`RepeatClipCommand` 把片段連續重複指定次數，整組是一個命令。
- 一次移動、刪除、剪下或貼上多個片段，都由 `AppController` 在 `CommandBus` 交易內逐個送入已驗證的命令，因此一次 Undo 還原整組；失敗時不留部分變更。片段剪貼簿只存在程式記憶體，New、Open 或復原另一個專案時清空。
- `ClipEditTests.cpp` 覆蓋來源範圍與離線聲音相同、檔案路徑共用、錯誤音軌無副作用、批次移動／刪除的一步 Undo 與 id 還原；`AURORA --smoke-test` 覆蓋框選兩段、複製、貼上與 Undo。

## 限制

- 外部插件只在雲端 Linux 與 CI 上用測試插件驗證過；真實的商業插件（各家實作差異很大）只能由開發者在 Windows 實機確認。
- 雲端與 CI 都沒有音效卡：能否從喇叭聽到聲音，只能由開發者在 Windows 實機確認。
- 錄音沒有輸入監聽（耳機聽自己）、電平表、Punch、循環錄音；錄音一律放在新音軌。錄音中不能新增／刪除音軌或改靜音獨奏：音軌命令的驗證本身就會拒絕（不只是介面），介面會提示先停止。
- 已 Undo 的錄音檔不會自動刪除（Redo 需要它）。
- `measureOutputPeak` 量的是各軌混合後、套用總音量**之前**的聲音；要確認最後聽到的聲音請用 `exportWav`。
- 輸出 WAV 沒有進度視窗也不能取消，長的專案輸出時介面會停住直到完成。
- 存檔時複製大型聲音檔是在 UI 執行緒同步進行，介面會短暫停頓。
