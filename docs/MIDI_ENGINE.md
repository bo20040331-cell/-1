# MIDI 引擎（M3d＋M3e＋M3f＋M3g 現況）

MIDI 由 Tracktion Engine 處理（`MidiClip`、`MidiList`、外掛鏈）。AURORA 只在 `core/engine` 包一層，介面不出現 Tracktion 型別（AGENTS.md §12）。

## 樂器音軌與內建音源

- 樂器音軌＝Tracktion 的 `AudioTrack`。一般音色使用 Tracktion 內建 **4OSC**（Piano、Electric Piano、Bass、Pad、Lead、Pluck）；每個預設會設定振盪器波形、包絡、低通濾波器與效果器。濾波頻率由 Hz 換算成 4OSC 使用的 MIDI 音高刻度。`SetInstrumentCommand`（`set_instrument`）透過 `AutomatableParameter::setParameter(..., juce::sendNotificationSync)` 更新連續參數。
- **Drum Kit** 使用 Tracktion 內建 `SamplerPlugin`，GM 音符 36（Kick）、38（Snare）、42（Closed Hat）、46（Open Hat）、49（Crash）各自觸發獨立的程式合成 WAV。樣本在暫存目錄產生；存專案時複製到 `.aurora/audio/` 並存相對路徑，讀檔時依專案位置解析。缺少的鼓聲樣本會列入 `getMissingAudioFiles()`。沒有加入第三方取樣素材。
- `AddTrackCommand (session, index, TrackKind::instrument)`（命令名 `add_instrument_track`）新增預設 **Piano** 的樂器音軌；Undo／Redo 保留同一個 id，刪除再 Undo 會連同樂器與音符一起放回。`AudioTrackInfo::instrumentPreset` 回報目前音色。
- `SetInstrumentCommand` 的 Undo 還原原來整條音軌快照，因此插件種類、參數、MIDI 片段與音符都會回復。
- Arrange 樂器軌標頭有音色選單，可選 Piano、Electric Piano、Bass、Pad、Lead、Pluck 或 Drum Kit。MIDI 匯入會保留來源通道；第 10 通道的軌自動改用 Drum Kit，匯入與音色命令仍合併為同一個「Import MIDI」Undo 步驟。
- `EditSession::isInstrumentTrack()` 與 `AudioTrackInfo::instrumentPreset` 分辨樂器音軌並回報其音色；M4 會再提供外掛 UI。

## MIDI 片段

- 只能放在樂器音軌上：`CreateMidiClipCommand`（`create_midi_clip`），位置與長度以**專案拍子**表示（0 = 專案開頭，一拍 = 四分音符）。
- 片段的移動、修剪、分割、刪除沿用 `AudioClipCommands.h` 的命令（`move_clip`、`trim_clip`、`split_clip`、`delete_clip`），音訊片段與 MIDI 片段共用。MIDI 片段不能移到音訊音軌；修剪沒有來源長度限制，但不能把開頭拉到內容開始之前。
- `EditSession::getMidiClips()` 傳回 `MidiClipInfo`：位置（秒與拍）、`contentStartBeat`／`contentEndBeat`（片段實際播放的內容範圍，修剪或分割後不從 0 開始），以及排序好的音符。
- 片段結尾之後的音符保留但聽不到；修剪回來就會再出現。

## 音符

- `MidiNoteInfo`：音高 0–127（60 = 中央 C，顯示為 C4）、開始拍、長度（拍）、力度 1–127。拍數從片段內容開頭算起，所以音符跟著 Tempo 走。
- 同一片段裡不能有兩個音高與開始位置都相同的音符，所以（音高, 開始）就能指定一個音符。命令用值而不是索引指定音符，AI 之後也能直接使用。
- 命令（`MidiCommands.h`）：
  - `AddNotesCommand`（`add_notes`）
  - `DeleteNotesCommand`（`delete_notes`）
  - `ChangeNotesCommand`（`change_notes`）：一次改多個音符的音高、位置、長度、力度；先拿掉全部舊音符再放入新的，所以音符可以互換位置。
  - `QuantizeNotesCommand`（`quantize_notes`，M3b）：把音符開頭移到最近的格線（以**專案拍子**計算，所以片段開頭不在格線上時也會對齊小節），長度與力度不變；不給音符就量化整個片段；兩個同音高的音符會落在同一位置時拒絕。
- Undo 放回改動前的整組音符；Redo 再套用同一個改動。驗證失敗（找不到音符、音高或力度超出範圍、長度短於 1/64 拍、同一片段裡兩個音符的音高與起點都相同）時什麼都不改。同音高但起點不同的音符可以重疊（和大多數 DAW 一樣），只有音高與起點都相同的才視為重複而拒絕。
- 錄音中一律拒絕（和其他內容命令一樣）。

## 量化選項、複製與貼上（M3e）

- `QuantizeNotesCommand` 多了 `QuantizeOptions`：`strength`（0–1，開頭往最近格線移動的比例，1 = 對齊、0.5 = 移一半、0 = 不動）與 `lengths`（結尾也往最近格線移動，同樣的強度；音符至少一格長）。預設值（1、false）等於 M3b 的行為。強度超出 0–1 或不是數字時拒絕。
- `NoteClipboard`（不是命令，不依賴 Tracktion）：`copy (clipId, notes)` 記下音符的相對位置（最早的音符從 0 開始）、來源片段、來源的開頭與結尾；`placedAt (beat)` 把最早的音符放到指定的內容拍位置（不會小於 0）。剪下＝一個 `DeleteNotesCommand`，貼上＝一個 `AddNotesCommand`，各是一個 Undo 步驟；貼到已有相同音高與開頭的音符上時整個拒絕，什麼都不改。

## 試聽（M3b）

`EditSession::startNotePreview (trackId, pitch, velocity)`／`stopNotePreview()`：透過 Tracktion 的 `AudioTrack::injectLiveMidiMessage` 把 note-on／note-off 送進樂器音軌的合成器，不論是否在播放都聽得到。不是命令，專案不會改變。訊息由 Tracktion 的即時 MIDI 節點交給音訊執行緒，AURORA 不在音訊執行緒做任何事。

## MIDI 檔（M3c）

`MidiFileIO.h`（只用 JUCE，不改專案）：
- `readMidiFile`：讀 Standard MIDI File（type 0／1）。每個有音符的軌（type 0 的檔案則每個 MIDI 通道）變成一個 `MidiFileTrack`，並保留 `channel`；從所有軌收集 Tempo 事件，按 tick 建立速度表，再把音符起止位置先換成秒，再依檔案第一個 Tempo 換成四分音符拍。沒有 Tempo 事件時使用 MIDI 預設 120 BPM；沒有拍號時使用 4/4。支援不同 PPQ（例如 96、480、960）及中途變速。SMPTE 時間格式、type 2、不是 MIDI 的檔案、沒有音符的檔案都會被拒絕。音符開與關由 AURORA 自己配對：同一通道同一音高的 note-off 結束最早還開著的那個音（先進先出）；力度 0 的 note-on 當作 note-off；沒有 note-off 的音符延續到該軌結尾。檔案某一軌中途損壞時，JUCE 可能保留損壞前讀到的事件，AURORA 會匯入那一部分。
- `writeMidiFile`：輸出 type 1 檔。第一軌是起始 Tempo、拍號與每個 Tempo 變化；專案 Tempo 變化的分母拍位置會換成 MIDI 四分音符 tick。之後每個有音符的樂器音軌一軌；Drum Kit 寫入 MIDI channel 10，其餘音色使用 channel 1。只輸出片段實際播放的部分，位置是 MIDI 四分音符拍。同一 tick 上 note-off 排在 note-on 前面。先寫暫存檔；取代既有檔案時先把舊檔移到旁邊，新檔放不進去就把舊檔放回（`SafeFileReplace.h`）。
- 匯入走一般命令：File > Import MIDI（Ctrl+Shift+I）或把一個 .mid 拖進時間軸，每一軌變成新的樂器音軌加一個 MIDI 片段（從放開的小節開始，長度取整到小節）。第 10 通道透過 `SetInstrumentCommand` 改用 Drum Kit。整次匯入是一個 Undo 步驟「Import MIDI」；空專案採用檔案第一個 Tempo 與拍號；已有內容時保留專案 Tempo，並按起始 Tempo 比例縮放音符拍數。若來源檔中途變速，`readMidiFile` 先按檔案 Tempo map 換算音符的實際時間，所以匯入後仍保留原有秒數；這些 Tempo 變化不會另外寫入專案 Tempo map。中途失敗時只撤回這次匯入自己開的交易。

## Tempo 變化（M3g）

- `ProjectSettings::tempoChanges` 存放逐段跳變的 Tempo；每項的位置以拍號分母音符表示（6/8 的拍位置以八分音符為單位），Tempo 數值仍是每分鐘四分音符數。MIDI 音符、Automation 與 Cycle 用引擎四分音符拍，在引擎邊界透過拍號分母換算。
- `SetTempoChangesCommand` 讓新增、修改、刪除各自成為一個可 Undo 的步驟；Tempo map 與 Cycle 都透過 ProjectSettings／CommandBus 更新。
- `project::TempoMap` 提供分母拍與秒的雙向換算，另提供引擎四分音符拍與秒的換算。Arrange 尺規、格線、拍位、Tempo 標記、MIDI 音符縮圖與 Cycle 區域使用同一張 map；尺規 Shift 拖曳以四分音符拍送到 Cycle 命令。
- `EditSession::applySettings` 把 Tempo 變化套用到 Tracktion 的 Tempo 序列；音訊片段與 MIDI 片段留在原本的引擎拍位。Automation 點在換 Tempo 後也留在原本的引擎拍位。
- MIDI 匯出會將 Tempo 變化放入第一軌；Automation（音量、聲像、效果器與插件參數）仍由 Tracktion 的 Edit 保存。

## MIDI 鍵盤（M3f）

接上 MIDI 鍵盤彈奏，聲音從一條樂器音軌的音源出來，不論是否在播放。

- `EditSession::getMidiInputs()` 列出引擎看到的 MIDI 輸入（`MidiInputInfo {id, name}`，不含 Tracktion 內部的音軌裝置）。Tracktion 另有一個虛擬輸入「All MIDI Ins」，收所有已接上的鍵盤。
- `setLiveMidiInput (id)`：彈奏用的輸入（`""` = 關）。會開啟該裝置，監聽模式設為「一直開」（不必按錄音也聽得到）。不存在的 id 會拒絕，什麼都不改。
- `setLiveMidiTrack (trackId)`：發聲的樂器音軌（0 = 無）。不是樂器音軌會拒絕。換音軌時先對舊音軌送 All Notes Off，按住的音不會卡住。
- 路由走 Tracktion 自己的 MIDI 輸入路徑（`InputDeviceInstance::setTarget`，不給 UndoManager）。MIDI 訊息由 Tracktion 交給音訊執行緒，AURORA 不在音訊執行緒做任何事。路由改變後立刻用 Tracktion 的 `TransportControl::editHasChanged()` 重建播放圖（它在被禁止重建時會延後），下一個音訊區塊就聽得到。
- 不是命令，也不是專案內容：不進 Undo 歷史，不讓專案變成「未存檔」。Tracktion 把路由記在 Edit 的 `INPUTDEVICES` 裡，所以存檔、自動備份都會把它拿掉，開專案時也會拿掉（裝置是這台電腦的，不屬於專案）。
- 刪除正在彈奏的音軌：鍵盤立刻停止發聲（並重建播放圖，舊圖不再播放那條音軌）。
- App（`AppController`）：預設用「All MIDI Ins」（沒有就用第一個輸入），所以插上鍵盤就能彈；Transport > MIDI Keyboard 可改輸入或選 Off。彈奏的音軌是鋼琴卷簾打開的片段所在音軌；沒有打開片段時是第一條樂器音軌。每次內容改變（編輯、Undo、Redo、開專案）都會重新決定。

## 介面（apps/desktop）

- Arrange：「+ Synth」按鈕或 Edit > Add Instrument Track（Ctrl+Shift+T）。樂器音軌標頭顯示「SYNTH」，其選單可選 Piano、Electric Piano、Bass、Pad、Lead、Pluck 或 Drum Kit。在樂器音軌的空白處雙擊，在該小節建立一小節長的 MIDI 片段；雙擊 MIDI 片段在 Compose 打開。MIDI 片段以紫色顯示，裡面畫出音符縮圖。
- Compose：`PianoRollView`。沒有開啟片段時顯示使用提示；點或按住左側琴鍵可以試聽，拖過多個琴鍵時會切換音高，放開停止，按下的琴鍵會高亮。點空白處加音符（長度同上一次拉的長度，預設一拍），點音符選取，Shift／Ctrl 加選或取消；拖動移動、拖右邊緣改長度，對齊格線（1/4–1/32，按住 Alt 不對齊），雙擊或右鍵刪除，Delete 刪除選取的音符，Ctrl+滾輪縮放。拖動中只顯示預覽，放開才送出一個命令（一個 Undo 步驟）。
- M3g：右鍵尺規可在小節起點新增 Tempo 變化，或修改／刪除既有變化；Shift 拖曳尺規建立、移動或調整 Cycle 範圍。兩種變更都經 CommandBus，且可 Undo。
- M3b：在空白處拖曳框選（Shift／Ctrl 保留既有選取），Edit > Select All Notes（Ctrl+A）；下方力度條，拖動長條改力度（選取中的音符一起改，一個 Undo 步驟「Change Velocity」）；Quantize 按鈕或 Q 鍵把選取的音符（沒選就是全部）對齊目前格線；按住音符或點空白處加音符時會聽到那個音，拖到別的音高時跟著變。
- M3e：Edit > Cut／Copy／Paste Notes（Ctrl+X／C／V，只在 Compose）。播放位置在打開的片段內時，最早的音符放在播放位置（往前對齊格線）；否則同一個片段貼在複製的音符後面，別的片段貼在片段開頭。貼上的音符變成選取，程式剪貼簿在執行期間保留，可貼到別的片段。Quantize 按鈕旁有強度選單（100%／75%／50%／25%）與「Lengths」切換。

## 音符與片段多選、複製貼上

- Ctrl+C／Ctrl+X／Ctrl+V 依工作區分流：Compose 操作選取音符，Arrange 操作選取片段。每次複製或剪下會以新選取覆蓋 AURORA 程式內剪貼簿；貼上需要在相應工作區，貼上的項目會成為選取。
- 音符貼上會把最早的音符放在片段內播放頭位置（往前對齊格線）；播放頭不在片段內時，同片段貼在已複製音符後方，其他片段貼在內容起點。Ctrl+D 將選取音符複製到選取範圍尾端；已存在相同音高與起點時整筆拒絕，不修改片段。
- Arrange 的片段貼上會把最早的片段對齊播放頭，保留片段間相對位置。音訊副本引用相同來源檔，MIDI 副本保留音符；`duplicate_clip` AI 工具依片段 id 或音軌與片段序號重複音訊／MIDI 片段。
- 新增音符用一個 `AddNotesCommand`，剪下／Delete 用一個 `DeleteNotesCommand`，拖動多個音符用一個 `ChangeNotesCommand`，片段批次修改透過 CommandBus 交易成為一步 Undo。`PianoRollView` 保持選取值而非音符索引；CommandBus 更新後只留下仍存在的音符。New、Open 或復原另一個專案時，剪貼簿與音符選取一併清空。
- `MidiTests.cpp` 覆蓋 MIDI 音符副本與離線聲音、Undo／Redo id；`AgentDawToolsTests.cpp` 與 `IntentParserTests.cpp` 覆蓋 `duplicate_clip` 工具與中英文解析。

## 測試

`tests/engine/MidiTests.cpp`：涵蓋樂器音軌與 Undo/Redo、MIDI 片段只能放在樂器音軌、音符命令驗證與精確還原；離線渲染確認音符發聲區間、A4 為 440 Hz、升八度為 880 Hz、靜音及片段移動／修剪／分割／刪除後的聲音；刪除軌道後 Undo、存檔重開及只有 MIDI 的 WAV 輸出。M3b 覆蓋量化（選取或全部、片段不在格線上、內容起點限制、碰撞拒絕、Undo/Redo）、試聽發聲與停止、不改 Undo 歷史，以及刪除軌道或錄音時停止試聽；冒煙測試涵蓋 Arrange 與 Compose 的音符編輯流程及每步 Undo。M3c 覆蓋 MIDI 讀寫：音高、力度、位置、長度、Tempo 事件、拍號、變速後拍位、PPQ 96／480／960 與 channel 10；拒絕非 MIDI 檔、type 2；匯出後讀回、片段邊界裁切、同音高重疊、力度 0 的 note-off、缺少 note-off、相鄰同音符及安全取代失敗。冒煙測試涵蓋拖入 MIDI 的單一步驟 Undo、空專案採用 Tempo／拍號、含內容專案的拍數換算與 Undo／Redo、channel 10 匯入成 Drum Kit，以及匯入音符的離線發聲。M3d 覆蓋六種 4OSC 音色的包絡與頻譜差異、音色切換的 Undo/Redo、GM 36／38／42／46／49 鼓聲的離線渲染、鼓組樣本存入 `audio/` 後以相對路徑跨存檔重開、缺少樣本回報，以及 Drum Kit 匯出時使用 channel 10。

`tests/engine/LiveMidiTests.cpp`（M3f）：用虛擬音效卡（`testing::HostedAudio`，它的 `process (buffer, midi)` 把 MIDI 從 Tracktion 的虛擬 MIDI 輸入送進來，走的是和實體鍵盤相同的輸入路徑）確認：沒有路由時無聲；選了輸入和樂器音軌後 note-on 發聲、按住持續、note-off 後停止；換音軌時舊音軌的音停止、新音軌發聲；選 Off 或沒有音軌時無聲；錯誤的輸入或音軌被拒絕；Undo 歷史不變、不會開始播放；刪除彈奏中的音軌立刻無聲，Undo 後要重新選擇才發聲；存檔與自動備份檔裡沒有路由，重開後不會發聲。冒烟測試確認預設已選輸入、彈奏的是打開片段的音軌、Transport 選單有 MIDI Keyboard，選 Off 與選輸入都不增加 Undo 步驟。

## 尚未做

MIDI 錄音、Tempo 漸變、拍號變化、MIDI 控制器（如踏板）、內建音色編輯器與 VST3/AU 樂器。專案 Tempo 跳變與 MIDI 鍵盤輸入已完成，見上。
