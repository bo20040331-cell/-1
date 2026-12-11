# MIDI 引擎（M3d 現況）

MIDI 由 Tracktion Engine 處理（`MidiClip`、`MidiList`、外掛鏈）。AURORA 只在 `core/engine` 包一層，介面不出現 Tracktion 型別（AGENTS.md §12）。

## 樂器音軌與內建音源

- 樂器音軌＝Tracktion 的 `AudioTrack`，外掛鏈第一個是 Tracktion 內建的 **4OSC** 合成器（`FourOscPlugin`，Tracktion Engine 的一部分，GPLv3，不需要額外的取樣檔或授權）。預設音色為正弦波，沒有濾波器。
- `AddTrackCommand (session, index, TrackKind::instrument)`（命令名 `add_instrument_track`）新增樂器音軌；Undo／Redo 保留同一個 id，刪除再 Undo 會連同合成器與音符一起放回。
- `EditSession::isInstrumentTrack()`、`AudioTrackInfo::instrument` 分辨音訊音軌與樂器音軌。

## 音色（M3d）

- `EditSession::getInstrumentPresets()`：內建音色清單（id／名稱），依選單順序：`sine` Sine（新樂器音軌的預設）、`saw-lead` Saw Lead、`square-bass` Square Bass（低八度）、`soft-pad` Soft Pad（慢起音、殘響）、`pluck` Pluck。都是 4OSC 的設定組合，不需要取樣檔。
- 每個音色只列出跟 4OSC 預設值不同的設定，以 Tracktion 的 `FourOscPlugin::restorePluginStateFromValueTree()` 套用：沒列出的設定會回到預設值，所以結果跟之前的音色無關。
- `SetInstrumentPresetCommand (session, trackId, presetId)`（命令名 `set_instrument_preset`，Undo 說明「Change Sound」）：只接受樂器音軌與清單裡的 id，錄音中拒絕。第一次套用前記下合成器的完整設定（`getInstrumentState()`，XML 文字），Undo 用 `restoreInstrumentState()` 原樣放回，Redo 再套用一次同一個音色。
- 目前的音色 id 存在合成器狀態的 `auroraPreset` 屬性，隨 Edit 存進 .aurora，專案格式不變；`getInstrumentPreset()`／`AudioTrackInfo::instrumentPreset` 讀它，M3d 之前的專案沒有這個屬性，讀成 `sine`（就是當時的預設音色）。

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

## 介面（apps/desktop）

- Arrange：「+ Synth」按鈕或 Edit > Add Instrument Track（Ctrl+Shift+T）。樂器音軌標頭有音色按鈕（顯示目前音色，例如「Sine ▾」），按下跳出音色選單，目前的音色打勾；選一個就換（一個 Undo 步驟）。在樂器音軌的空白處雙擊，在該小節建立一小節長的 MIDI 片段；雙擊 MIDI 片段在 Compose 打開。MIDI 片段以紫色顯示，裡面畫出音符縮圖。
- Compose：`PianoRollView`。點空白處加音符（長度同上一次拉的長度，預設一拍），點音符選取（Shift 加選），拖動移動、拖右邊緣改長度，對齊格線（1/4–1/32，按住 Alt 不對齊），雙擊或右鍵刪除，Delete 刪除選取的音符，Ctrl+滾輪縮放。拖動中只顯示預覽，放開才送出一個命令（一個 Undo 步驟）。
- M3b：在空白處拖曳框選（Shift 加選），Edit > Select All Notes（Ctrl+A）；下方力度條，拖動長條改力度（選取中的音符一起改，一個 Undo 步驟「Change Velocity」）；Quantize 按鈕或 Q 鍵把選取的音符（沒選就是全部）對齊目前格線；按住音符或點空白處加音符時會聽到那個音，拖到別的音高時跟著變。

## 測試

`tests/engine/MidiTests.cpp`：新增樂器音軌與 Undo/Redo、MIDI 片段只能放在樂器音軌、音符命令與驗證、Undo/Redo 精確還原；以離線渲染確認音符真的有聲音、只在音符時間內有聲音，並用過零次數確認 A4 是 440 Hz、移高八度變 880 Hz；靜音後無聲；片段移動、修剪、分割、刪除後聲音跟著變；刪除樂器音軌再 Undo 仍有聲音；存檔重開後音符完全相同；只有 MIDI 的專案能輸出有聲音的 WAV。M3b 加上：量化（選取的音符、全部、片段不在格線上、最近格線在片段內容之前時移到下一條格線、兩個音符落到同一音高同一起點時拒絕、Undo/Redo）；用虛擬音效卡確認試聽真的發聲、停止後無聲、不在 Undo 歷史裡；試聽中刪除音軌或開始錄音會先停掉試聽的音。M3d 加上：音色清單（id 不重複、第一個是 Sine）、新樂器音軌是 Sine、音訊音軌沒有音色；以離線渲染確認換成 Saw Lead 後聲音明顯變亮（一階差分 RMS／RMS 超過正弦波的 3 倍）、Soft Pad 起音慢（音符開頭的峰值小於中段的 0.6 倍）；Undo 精確放回原本的設定與聲音、Redo 再換回來、再選 Sine 跟新音軌聲音相同；音訊音軌、不存在的音軌、未知的音色都拒絕且不留 Undo 步驟；存檔重開與刪除音軌再 Undo 都保留音色與聲音。冒烟測試在 UI 上走一遍：新增樂器音軌、雙擊建立片段、開啟鋼琴卷簾、加音符、移動、Delete 刪除、改力度、Q 量化與 Undo、Ctrl+A 全選、從音色選單換成 Soft Pad，每一步一個 Undo。

## 尚未做

複製貼上、MIDI 鍵盤輸入與錄音、MIDI 檔匯入匯出與 Tempo 變化（M3c）、量化音符長度與「強度」、自訂音色（調整 4OSC 個別參數、存成自己的音色）。
