# MIDI 引擎（M3d 現況）

MIDI 由 Tracktion Engine 處理（`MidiClip`、`MidiList`、外掛鏈）。AURORA 只在 `core/engine` 包一層，介面不出現 Tracktion 型別（AGENTS.md §12）。

## 樂器音軌與內建音源

- 樂器音軌＝Tracktion 的 `AudioTrack`。一般音色使用 Tracktion 內建 **4OSC**（Piano、Electric Piano、Bass、Pad、Lead、Pluck）；每個預設會設定振盪器波形、包絡、低通濾波器與效果器。濾波頻率由 Hz 換算成 4OSC 使用的 MIDI 音高刻度。`SetInstrumentCommand`（`set_instrument`）透過 `AutomatableParameter::setParameter(..., juce::sendNotificationSync)` 更新連續參數。
- **Drum Kit** 使用 Tracktion 內建 `SamplerPlugin`，GM 音符 36（Kick）、38（Snare）、42（Closed Hat）、46（Open Hat）、49（Crash）各自觸發獨立的程式合成 WAV。樣本在暫存目錄產生；存專案時複製到 `.aurora/audio/` 並存相對路徑，讀檔時依專案位置解析。缺少的鼓聲樣本會列入 `getMissingAudioFiles()`。沒有加入第三方取樣素材。
- `AddTrackCommand (session, index, TrackKind::instrument)`（命令名 `add_instrument_track`）新增預設 **Piano** 的樂器音軌；`AudioTrackInfo::instrumentPreset` 回報目前音色。`SetInstrumentCommand` 的 Undo 還原原來整條音軌快照，因此插件種類、參數、MIDI 片段與音符都會回復。
- Arrange 樂器軌標頭有音色選單。MIDI 匯入會保留來源通道；第 10 通道的軌自動改用 Drum Kit，匯入與音色命令仍合併為同一個「Import MIDI」Undo 步驟。
- `AddTrackCommand (session, index, TrackKind::instrument)`（命令名 `add_instrument_track`）新增樂器音軌；Undo／Redo 保留同一個 id，刪除再 Undo 會連同合成器與音符一起放回。
- `EditSession::isInstrumentTrack()`、`AudioTrackInfo::instrument` 分辨音訊音軌與樂器音軌。M3d 的七種內建音色可以從 Arrange 標頭選單切換；M4 會再提供外掛 UI。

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

## 試聽（M3b）

`EditSession::startNotePreview (trackId, pitch, velocity)`／`stopNotePreview()`：透過 Tracktion 的 `AudioTrack::injectLiveMidiMessage` 把 note-on／note-off 送進樂器音軌的合成器，不論是否在播放都聽得到。不是命令，專案不會改變。訊息由 Tracktion 的即時 MIDI 節點交給音訊執行緒，AURORA 不在音訊執行緒做任何事。

## MIDI 檔（M3c）

`MidiFileIO.h`（只用 JUCE，不改專案）：
- `readMidiFile`：讀 Standard MIDI File（type 0／1）。每個有音符的軌（type 0 的檔案則每個 MIDI 通道）變成一個 `MidiFileTrack`；tick 依檔案解析度換成拍，所以不論專案 Tempo，音符都留在小節中的同一位置。檔案裡的 Tempo 變化與控制器目前忽略；SMPTE 時間格式、type 2（各軌是獨立的樂句，不是同時播放）、不是 MIDI 的檔案、沒有音符的檔案都會被拒絕。音符開與關由 AURORA 自己配對：同一通道同一音高的 note-off 結束最早還開著的那個音（先進先出），所以同音高重疊的音符各自保有長度；力度 0 的 note-on 當作 note-off；沒有 note-off 的音符延續到該軌結尾。限制：檔案某一軌中途損壞時，JUCE 會保留損壞前讀到的事件，AURORA 會匯入那一部分（沒有辦法分辨）。
- `writeMidiFile`：輸出 type 1 檔：第一軌是 Tempo 與拍號，之後每個有音符的樂器音軌一軌（軌名＝音軌名），Drum Kit 寫入 MIDI channel 10，其餘音色寫入 channel 1。只輸出片段實際播放的部分（在片段內容起點之前開始、延伸進來的音符從片段起點開始輸出，跟播放一致；超過片段結尾的部分被裁掉），位置是專案拍子。同一 tick 上 note-off 排在 note-on 前面，所以首尾相接的同音高音符不會互相截斷。先寫暫存檔；取代既有檔案時先把舊檔移到旁邊，新檔放不進去就把舊檔放回（`SafeFileReplace.h`，WAV 輸出與專案存檔也用它）。
- 匯入走一般命令：File > Import MIDI（Ctrl+Shift+I）或把一個 .mid 拖進時間軸，每一軌變成新的樂器音軌加一個 MIDI 片段（從放開的小節開始，長度取整到小節）；第 10 通道改用 Drum Kit。整次匯入是一個 Undo 步驟「Import MIDI」；中途失敗時只撤回這次匯入自己開的交易，什麼都不留下。File > Export MIDI 輸出。

## 介面（apps/desktop）

- Arrange：「+ Synth」按鈕或 Edit > Add Instrument Track（Ctrl+Shift+T）。樂器音軌標頭的選單可選 Piano、Electric Piano、Bass、Pad、Lead、Pluck 或 Drum Kit。在樂器音軌的空白處雙擊，在該小節建立一小節長的 MIDI 片段；雙擊 MIDI 片段在 Compose 打開。MIDI 片段以紫色顯示，裡面畫出音符縮圖。
- Compose：`PianoRollView`。點空白處加音符（長度同上一次拉的長度，預設一拍），點音符選取（Shift／Ctrl 加選或取消），拖動移動、拖右邊緣改長度，對齊格線（1/4–1/32，按住 Alt 不對齊），雙擊或右鍵刪除，Delete 刪除選取的音符，Ctrl+滾輪縮放。拖動中只顯示預覽，放開才送出一個命令（一個 Undo 步驟）。
- M3b：在空白處拖曳框選（Shift／Ctrl 保留既有選取），Edit > Select All Notes（Ctrl+A）；下方力度條，拖動長條改力度（選取中的音符一起改，一個 Undo 步驟「Change Velocity」）；Quantize 按鈕或 Q 鍵把選取的音符（沒選就是全部）對齊目前格線；按住音符或點空白處加音符時會聽到那個音，拖到別的音高時跟著變。

## 音符多選與複製貼上

- Ctrl+C／Ctrl+X 將選取音符存進 AURORA 程式內剪貼簿；Ctrl+V 在目前 MIDI 片段建立音符副本，最早的音符對齊播放頭在片段內的位置，其餘音符保留相對時間與音高。貼到已有相同音高與起點的地方會整筆拒絕，不改片段。
- Ctrl+D 把選取音符複製到選取範圍尾端。新增音符用一個 `AddNotesCommand`，剪下／Delete 用一個 `DeleteNotesCommand`，拖動多個音符用一個 `ChangeNotesCommand`，所以各操作都只需一步 Undo。
- `PianoRollView` 保持選取值而非音符索引；CommandBus 更新後，視圖只留下仍存在的音符。New、Open 或復原另一個專案時，應用程式剪貼簿與音符選取一併清空。
- `MidiTests.cpp` 覆蓋複製片段後的音符與離線聲音、Undo／Redo id；`AgentDawToolsTests.cpp` 與 `IntentParserTests.cpp` 覆蓋 AI 片段重複工具的呼叫與中英文解析。

## 測試

`tests/engine/MidiTests.cpp`：新增樂器音軌與 Undo/Redo、MIDI 片段只能放在樂器音軌、音符命令與驗證、Undo/Redo 精確還原；以離線渲染確認音符真的有聲音、只在音符時間內有聲音，並用過零次數確認 A4 是 440 Hz、移高八度變 880 Hz；靜音後無聲；片段移動、修剪、分割、刪除後聲音跟著變；刪除樂器音軌再 Undo 仍有聲音；存檔重開後音符完全相同；只有 MIDI 的專案能輸出有聲音的 WAV。M3c 加上：MIDI 檔讀寫與邊界條件。M3d 加上：六種 4OSC 音色以同一音符離線渲染並比較包絡與頻譜重心；切換音色後 Undo/Redo 還原；GM 36、38、42、46、49 五種鼓聲逐一渲染；專案存檔會將五個 WAV 放進 `audio/` 並用相對路徑，將暫存樣本目錄移開後仍能重開發聲；缺少的樣本會回報；MIDI channel 10 匯入與 Drum Kit 匯出都受單元測試覆蓋。

## 尚未做

MIDI 鍵盤輸入與錄音、Tempo 變化（目前整個專案一個 Tempo）、匯入時採用檔案的 Tempo、內建音色編輯器與 VST3/AU 樂器、量化音符長度與「強度」。
