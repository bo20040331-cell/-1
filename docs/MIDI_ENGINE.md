# MIDI 引擎（M3f 現況）

MIDI 由 Tracktion Engine 處理（`MidiClip`、`MidiList`、外掛鏈）。AURORA 只在 `core/engine` 包一層，介面不出現 Tracktion 型別（AGENTS.md §12）。

## 樂器音軌與內建音源

- 樂器音軌＝Tracktion 的 `AudioTrack`，外掛鏈第一個是 Tracktion 內建的 **4OSC** 合成器（`FourOscPlugin`，Tracktion Engine 的一部分，GPLv3，不需要額外的取樣檔或授權）。預設音色為正弦波，沒有濾波器。
- `AddTrackCommand (session, index, TrackKind::instrument)`（命令名 `add_instrument_track`）新增樂器音軌；Undo／Redo 保留同一個 id，刪除再 Undo 會連同合成器與音符一起放回。
- `EditSession::isInstrumentTrack()`、`AudioTrackInfo::instrument` 分辨音訊音軌與樂器音軌。音色設定（換波形、濾波器等）尚未開放（M4 的外掛 UI）。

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

- Arrange：「+ Synth」按鈕或 Edit > Add Instrument Track（Ctrl+Shift+T）。樂器音軌標頭顯示「SYNTH」。在樂器音軌的空白處雙擊，在該小節建立一小節長的 MIDI 片段；雙擊 MIDI 片段在 Compose 打開。MIDI 片段以紫色顯示，裡面畫出音符縮圖。
- Compose：`PianoRollView`。點空白處加音符（長度同上一次拉的長度，預設一拍），點音符選取（Shift 加選），拖動移動、拖右邊緣改長度，對齊格線（1/4–1/32，按住 Alt 不對齊），雙擊或右鍵刪除，Delete 刪除選取的音符，Ctrl+滾輪縮放。拖動中只顯示預覽，放開才送出一個命令（一個 Undo 步驟）。
- M3b：在空白處拖曳框選（Shift 加選），Edit > Select All Notes（Ctrl+A）；下方力度條，拖動長條改力度（選取中的音符一起改，一個 Undo 步驟「Change Velocity」）；Quantize 按鈕或 Q 鍵把選取的音符（沒選就是全部）對齊目前格線；按住音符或點空白處加音符時會聽到那個音，拖到別的音高時跟著變。

## 測試

`tests/engine/MidiTests.cpp`：新增樂器音軌與 Undo/Redo、MIDI 片段只能放在樂器音軌、音符命令與驗證、Undo/Redo 精確還原；以離線渲染確認音符真的有聲音、只在音符時間內有聲音，並用過零次數確認 A4 是 440 Hz、移高八度變 880 Hz；靜音後無聲；片段移動、修剪、分割、刪除後聲音跟著變；刪除樂器音軌再 Undo 仍有聲音；存檔重開後音符完全相同；只有 MIDI 的專案能輸出有聲音的 WAV。M3b 加上：量化（選取的音符、全部、片段不在格線上、最近格線在片段內容之前時移到下一條格線、兩個音符落到同一音高同一起點時拒絕、Undo/Redo）；用虛擬音效卡確認試聽真的發聲、停止後無聲、不在 Undo 歷史裡；試聽中刪除音軌或開始錄音會先停掉試聽的音。冒烟測試在 UI 上走一遍：新增樂器音軌、雙擊建立片段、開啟鋼琴卷簾、加音符、移動、Delete 刪除、改力度、Q 量化與 Undo、Ctrl+A 全選，每一步一個 Undo。

`tests/engine/LiveMidiTests.cpp`（M3f）：用虛擬音效卡（`testing::HostedAudio`，它的 `process (buffer, midi)` 把 MIDI 從 Tracktion 的虛擬 MIDI 輸入送進來，走的是和實體鍵盤相同的輸入路徑）確認：沒有路由時無聲；選了輸入和樂器音軌後 note-on 發聲、按住持續、note-off 後停止；換音軌時舊音軌的音停止、新音軌發聲；選 Off 或沒有音軌時無聲；錯誤的輸入或音軌被拒絕；Undo 歷史不變、不會開始播放；刪除彈奏中的音軌立刻無聲，Undo 後要重新選擇才發聲；存檔與自動備份檔裡沒有路由，重開後不會發聲。冒烟測試確認預設已選輸入、彈奏的是打開片段的音軌、Transport 選單有 MIDI Keyboard，選 Off 與選輸入都不增加 Undo 步驟。

## 尚未做

複製貼上、MIDI 錄音、MIDI 檔匯入匯出與 Tempo 變化（M3c）、音色選擇、量化音符長度與「強度」（各在自己的 PR）。MIDI 鍵盤：記住選的輸入、在 Arrange 選音軌決定誰發聲、力度曲線與通道篩選。
