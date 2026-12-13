# MIDI 引擎（M3d、M3e、M3f 現況）

MIDI 由 Tracktion Engine 處理（`MidiClip`、`MidiList`、外掛鏈）。AURORA 只在 `core/engine` 包一層，介面不出現 Tracktion 型別（AGENTS.md §12）。

## 樂器音軌與內建音源

- 樂器音軌＝Tracktion 的 `AudioTrack`，外掛鏈第一個是 Tracktion 內建的 **4OSC** 合成器（`FourOscPlugin`，Tracktion Engine 的一部分，GPLv3，不需要額外的取樣檔或授權）。預設音色為正弦波，沒有濾波器。
- `AddTrackCommand (session, index, TrackKind::instrument)`（命令名 `add_instrument_track`）新增樂器音軌；Undo／Redo 保留同一個 id，刪除再 Undo 會連同合成器與音符一起放回。
- `EditSession::isInstrumentTrack()`、`AudioTrackInfo::instrument` 分辨音訊音軌與樂器音軌。

## 音色（M3d）

- `EditSession::getInstrumentPresets()`：內建音色清單（id／名稱），依選單順序：`sine` Sine（新樂器音軌的預設）、`saw-lead` Saw Lead、`square-bass` Square Bass（低八度）、`soft-pad` Soft Pad（慢起音、殘響）、`pluck` Pluck。都是 4OSC 的設定組合，不需要取樣檔。
- 每個音色只列出跟 4OSC 預設值不同的設定，以 Tracktion 的 `FourOscPlugin::restorePluginStateFromValueTree()` 套用：沒列出的設定會回到預設值，所以結果跟之前的音色無關。
- `SetInstrumentPresetCommand (session, trackId, presetId)`（命令名 `set_instrument_preset`，Undo 說明「Change Sound」）：只接受樂器音軌與清單裡的 id，錄音中拒絕。第一次套用前記下合成器的完整設定（`getInstrumentState()`，XML 文字），Undo 用 `restoreInstrumentState()` 原樣放回，Redo 再套用一次同一個音色。
- 目前的音色 id 存在合成器狀態的 `auroraPreset` 屬性，隨 Edit 存進 .aurora，專案格式不變；`getInstrumentPreset()`／`AudioTrackInfo::instrumentPreset` 讀它，M3d 之前的專案沒有這個屬性，讀成 `sine`（就是當時的預設音色）。清單裡沒有的 id（例如較新版本存的專案）原樣回傳，Arrange 顯示「Unknown sound」，選單沒有打勾的項目，仍可改選清單裡的音色。
- 4OSC 套用設定時會重建聲部與調變表，所以換音色和它的 Undo 都在音訊執行緒不使用 Edit 時進行（`changeWithPlaybackReleased`，跟改 Delay 長度共用）：播放中會先停、釋放播放圖、套用、再從原位置接著播，換的瞬間有很短的中斷。錄音中不能換音色；錄音中直接呼叫 Undo 會跳過這個保護（介面會先停止錄音，所以平常不會發生）。
- 輸出 WAV 會保留片段結束後還在響的聲音（例如 Soft Pad 1.2 秒的釋放與殘響），見 docs/AUDIO_ENGINE.md。播放時仍在最後一個片段結尾停止。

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
- `readMidiFile`：讀 Standard MIDI File（type 0／1）。每個有音符的軌（type 0 的檔案則每個 MIDI 通道）變成一個 `MidiFileTrack`；tick 依檔案解析度換成拍，所以不論專案 Tempo，音符都留在小節中的同一位置。檔案裡的 Tempo 變化與控制器目前忽略；SMPTE 時間格式、type 2（各軌是獨立的樂句，不是同時播放）、不是 MIDI 的檔案、沒有音符的檔案都會被拒絕。音符開與關由 AURORA 自己配對：同一通道同一音高的 note-off 結束最早還開著的那個音（先進先出），所以同音高重疊的音符各自保有長度；力度 0 的 note-on 當作 note-off；沒有 note-off 的音符延續到該軌結尾。限制：檔案某一軌中途損壞時，JUCE 會保留損壞前讀到的事件，AURORA 會匯入那一部分（沒有辦法分辨）。
- `writeMidiFile`：輸出 type 1 檔：第一軌是 Tempo 與拍號（M3g 起也含每個 Tempo 變化，位置和音符一樣以拍計），之後每個有音符的樂器音軌一軌（軌名＝音軌名），只輸出片段實際播放的部分（在片段內容起點之前開始、延伸進來的音符從片段起點開始輸出，跟播放一致；超過片段結尾的部分被裁掉），位置是專案拍子。同一 tick 上 note-off 排在 note-on 前面，所以首尾相接的同音高音符不會互相截斷。先寫暫存檔；取代既有檔案時先把舊檔移到旁邊，新檔放不進去就把舊檔放回（`SafeFileReplace.h`，WAV 輸出與專案存檔也用它）。
- 匯入走一般命令：File > Import MIDI（Ctrl+Shift+I）或把一個 .mid 拖進時間軸，每一軌變成新的樂器音軌加一個 MIDI 片段（從放開的小節開始，長度取整到小節），整次匯入是一個 Undo 步驟「Import MIDI」；中途失敗時只撤回這次匯入自己開的交易，什麼都不留下。File > Export MIDI 輸出。
## MIDI 鍵盤（M3f）

接上 MIDI 鍵盤彈奏，聲音從一條樂器音軌的音源出來，不論是否在播放。

- `EditSession::getMidiInputs()` 列出引擎看到的 MIDI 輸入（`MidiInputInfo {id, name}`，不含 Tracktion 內部的音軌裝置）。Tracktion 另有一個虛擬輸入「All MIDI Ins」，收所有已接上的鍵盤。
- `setLiveMidiInput (id)`：彈奏用的輸入（`""` = 關）。會開啟該裝置，監聽模式設為「一直開」（不必按錄音也聽得到）。不存在的 id 會拒絕，什麼都不改。
- `setLiveMidiTrack (trackId)`：發聲的樂器音軌（0 = 無）。不是樂器音軌會拒絕。換音軌時先對舊音軌送 All Notes Off，按住的音不會卡住。
- 路由走 Tracktion 自己的 MIDI 輸入路徑（`InputDeviceInstance::setTarget`，不給 UndoManager）。MIDI 訊息由 Tracktion 交給音訊執行緒，AURORA 不在音訊執行緒做任何事。路由改變後立刻用 Tracktion 的 `TransportControl::editHasChanged()` 重建播放圖（它在被禁止重建時會延後），下一個音訊區塊就聽得到。
- 不是命令，也不是專案內容：不進 Undo 歷史，不讓專案變成「未存檔」。Tracktion 把路由記在 Edit 的 `INPUTDEVICES` 裡，所以存檔、自動備份都會把它拿掉，開專案時也會拿掉（裝置是這台電腦的，不屬於專案）。
- 刪除正在彈奏的音軌：鍵盤立刻停止發聲（並重建播放圖，舊圖不再播放那條音軌）。
- App（`AppController`）：預設用「All MIDI Ins」（沒有就用第一個輸入），所以插上鍵盤就能彈；Transport > MIDI Keyboard 可改輸入或選 Off。這個選擇目前不會記住，下次開 App 又是預設值。彈奏的音軌是鋼琴卷簾打開的片段所在的音軌；沒有打開的片段時是第一條樂器音軌。每次內容改變（編輯、Undo、Redo、開專案）都會重新決定。

## 介面（apps/desktop）

- Arrange：「+ Synth」按鈕或 Edit > Add Instrument Track（Ctrl+Shift+T）。樂器音軌標頭有音色按鈕（顯示目前音色，例如「Sine ▾」），按下跳出音色選單，目前的音色打勾；選一個就換（一個 Undo 步驟）。在樂器音軌的空白處雙擊，在該小節建立一小節長的 MIDI 片段；雙擊 MIDI 片段在 Compose 打開。MIDI 片段以紫色顯示，裡面畫出音符縮圖。
- Compose：`PianoRollView`。點空白處加音符（長度同上一次拉的長度，預設一拍），點音符選取（Shift 加選），拖動移動、拖右邊緣改長度，對齊格線（1/4–1/32，按住 Alt 不對齊），雙擊或右鍵刪除，Delete 刪除選取的音符，Ctrl+滾輪縮放。拖動中只顯示預覽，放開才送出一個命令（一個 Undo 步驟）。
- M3e：Edit > Cut／Copy／Paste Notes（Ctrl+X／C／V，只在 Compose）。貼上的位置：播放位置在打開的片段內時，最早的音符放在播放位置（往前對齊格線）；否則同一個片段貼在複製的音符後面，別的片段貼在片段開頭。貼上的音符變成選取。剪貼簿在程式執行期間保留，可以貼到別的片段。工具列的 Quantize 按鈕旁有強度選單（100%／75%／50%／25%）與「Lengths」切換。
- M3b：在空白處拖曳框選（Shift 加選），Edit > Select All Notes（Ctrl+A）；下方力度條，拖動長條改力度（選取中的音符一起改，一個 Undo 步驟「Change Velocity」）；Quantize 按鈕或 Q 鍵把選取的音符（沒選就是全部）對齊目前格線；按住音符或點空白處加音符時會聽到那個音，拖到別的音高時跟著變。

## 測試

`tests/engine/MidiTests.cpp`：新增樂器音軌與 Undo/Redo、MIDI 片段只能放在樂器音軌、音符命令與驗證、Undo/Redo 精確還原；以離線渲染確認音符真的有聲音、只在音符時間內有聲音，並用過零次數確認 A4 是 440 Hz、移高八度變 880 Hz；靜音後無聲；片段移動、修剪、分割、刪除後聲音跟著變；刪除樂器音軌再 Undo 仍有聲音；存檔重開後音符完全相同；只有 MIDI 的專案能輸出有聲音的 WAV。M3c 加上：讀取自己產生的兩軌 MIDI 檔（解析度 480）並確認音高、力度、位置、長度；拒絕非 MIDI 檔；輸出後讀回，確認只含樂器音軌、位置換成專案拍子、片段結尾被裁切、讀回新專案後發聲；同音高重疊的音符、力度 0 的 note-off、沒有 note-off 的音符、拒絕 type 2；首尾相接的同音高音符輸出再讀回不變；修剪片段起點後，跨過起點的音符仍會發聲並從片段起點輸出；取代檔案失敗時舊檔保持原樣。冒烟測試另外經由時間軸的拖放介面拖入 .mid（新樂器音軌、一個 Undo 步驟）。M3b 加上：量化（選取的音符、全部、片段不在格線上、最近格線在片段內容之前時移到下一條格線、兩個音符落到同一音高同一起點時拒絕、Undo/Redo）；用虛擬音效卡確認試聽真的發聲、停止後無聲、不在 Undo 歷史裡；試聽中刪除音軌或開始錄音會先停掉試聽的音。M3d 加上：音色清單（id 不重複、第一個是 Sine）、新樂器音軌是 Sine、音訊音軌沒有音色；以離線渲染確認換成 Saw Lead 後聲音明顯變亮（一階差分 RMS／RMS 超過正弦波的 3 倍）、Soft Pad 起音慢（音符開頭的峰值小於中段的 0.6 倍）；Undo 精確放回原本的設定與聲音、Redo 再換回來、再選 Sine 跟新音軌聲音相同；音訊音軌、不存在的音軌、未知的音色都拒絕且不留 Undo 步驟；存檔重開與刪除音軌再 Undo 都保留音色與聲音；不認得的音色 id 原樣回報，可以換成清單裡的音色並 Undo 回去；播放中換音色與 Undo 都繼續從原位置播放、持續的音符換聲音後繼續發聲；輸出 WAV 保留 Soft Pad 片段後的尾音，且在變安靜後就結束、不會拉滿 20 秒。冒烟測試從標頭的音色按鈕與選單項目（跟選單回報的同一段程式）換成 Soft Pad，確認關閉選單或選同一個音色不改變任何東西。冒烟測試在 UI 上走一遍：新增樂器音軌、雙擊建立片段、開啟鋼琴卷簾、加音符、移動、Delete 刪除、拖動力度條、反向拖曳框選、Q 量化與 Undo/Redo、Ctrl+A 全選，每一步一個 Undo。 M3e 加上：量化強度（50% 移一半、再一次再移一半、0% 不動、超出範圍拒絕且不留 Undo 步驟）、量化長度（結尾對齊格線、太短的音符至少一格、Undo/Redo）、剪貼簿（相對位置、排序、不會放到 0 之前）、貼上是一個 Undo 步驟並且真的有聲音、貼到重疊位置拒絕；冒烟測試另外用 Ctrl+C 複製後在播放位置 Ctrl+V 貼上、Ctrl+X 剪下、50% 加長度的量化，每一步一個 Undo。

`tests/engine/LiveMidiTests.cpp`（M3f）：用虛擬音效卡（`testing::HostedAudio`，它的 `process (buffer, midi)` 把 MIDI 從 Tracktion 的虛擬 MIDI 輸入送進來，走的是和實體鍵盤相同的輸入路徑）確認：沒有路由時無聲；選了輸入和樂器音軌後 note-on 發聲、按住持續、note-off 後停止；換音軌時舊音軌的音停止、新音軌發聲；選 Off 或沒有音軌時無聲；錯誤的輸入或音軌被拒絕；Undo 歷史不變、不會開始播放；刪除彈奏中的音軌立刻無聲，Undo 後要重新選擇才發聲；存檔與自動備份檔裡沒有路由，重開後不會發聲。冒烟測試確認預設已選輸入、彈奏的是打開片段的音軌、Transport 選單有 MIDI Keyboard，選 Off 與選輸入都不增加 Undo 步驟。

## 尚未做

MIDI 錄音、Tempo 變化（目前整個專案一個 Tempo）、匯入時採用檔案的 Tempo、自訂音色（調整 4OSC 個別參數、存成自己的音色）、用系統剪貼簿在不同程式之間複製音符、Swing 量化。MIDI 鍵盤：記住選的輸入、在 Arrange 選音軌決定誰發聲、力度曲線與通道篩選。
