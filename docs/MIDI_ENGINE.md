# MIDI 引擎（M3e 現況）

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

## 量化選項、複製與貼上（M3e）

- `QuantizeNotesCommand` 多了 `QuantizeOptions`：`strength`（0–1，開頭往最近格線移動的比例，1 = 對齊、0.5 = 移一半、0 = 不動）與 `lengths`（結尾也往最近格線移動，同樣的強度；音符至少一格長）。預設值（1、false）等於 M3b 的行為。強度超出 0–1 或不是數字時拒絕。
- `NoteClipboard`（不是命令，不依賴 Tracktion）：`copy (clipId, notes)` 記下音符的相對位置（最早的音符從 0 開始）、來源片段、來源的開頭與結尾；`placedAt (beat)` 把最早的音符放到指定的內容拍位置（不會小於 0）。剪下＝一個 `DeleteNotesCommand`，貼上＝一個 `AddNotesCommand`，各是一個 Undo 步驟；貼到已有相同音高與開頭的音符上時整個拒絕，什麼都不改。

## 試聽（M3b）

`EditSession::startNotePreview (trackId, pitch, velocity)`／`stopNotePreview()`：透過 Tracktion 的 `AudioTrack::injectLiveMidiMessage` 把 note-on／note-off 送進樂器音軌的合成器，不論是否在播放都聽得到。不是命令，專案不會改變。訊息由 Tracktion 的即時 MIDI 節點交給音訊執行緒，AURORA 不在音訊執行緒做任何事。

## 介面（apps/desktop）

- Arrange：「+ Synth」按鈕或 Edit > Add Instrument Track（Ctrl+Shift+T）。樂器音軌標頭顯示「SYNTH」。在樂器音軌的空白處雙擊，在該小節建立一小節長的 MIDI 片段；雙擊 MIDI 片段在 Compose 打開。MIDI 片段以紫色顯示，裡面畫出音符縮圖。
- Compose：`PianoRollView`。點空白處加音符（長度同上一次拉的長度，預設一拍），點音符選取（Shift 加選），拖動移動、拖右邊緣改長度，對齊格線（1/4–1/32，按住 Alt 不對齊），雙擊或右鍵刪除，Delete 刪除選取的音符，Ctrl+滾輪縮放。拖動中只顯示預覽，放開才送出一個命令（一個 Undo 步驟）。
- M3e：Edit > Cut／Copy／Paste Notes（Ctrl+X／C／V，只在 Compose）。貼上的位置：播放位置在打開的片段內時，最早的音符放在播放位置（往前對齊格線）；否則同一個片段貼在複製的音符後面，別的片段貼在片段開頭。貼上的音符變成選取。剪貼簿在程式執行期間保留，可以貼到別的片段。工具列的 Quantize 按鈕旁有強度選單（100%／75%／50%／25%）與「Lengths」切換。
- M3b：在空白處拖曳框選（Shift 加選），Edit > Select All Notes（Ctrl+A）；下方力度條，拖動長條改力度（選取中的音符一起改，一個 Undo 步驟「Change Velocity」）；Quantize 按鈕或 Q 鍵把選取的音符（沒選就是全部）對齊目前格線；按住音符或點空白處加音符時會聽到那個音，拖到別的音高時跟著變。

## 測試

`tests/engine/MidiTests.cpp`：新增樂器音軌與 Undo/Redo、MIDI 片段只能放在樂器音軌、音符命令與驗證、Undo/Redo 精確還原；以離線渲染確認音符真的有聲音、只在音符時間內有聲音，並用過零次數確認 A4 是 440 Hz、移高八度變 880 Hz；靜音後無聲；片段移動、修剪、分割、刪除後聲音跟著變；刪除樂器音軌再 Undo 仍有聲音；存檔重開後音符完全相同；只有 MIDI 的專案能輸出有聲音的 WAV。M3b 加上：量化（選取的音符、全部、片段不在格線上、最近格線在片段內容之前時移到下一條格線、兩個音符落到同一音高同一起點時拒絕、Undo/Redo）；用虛擬音效卡確認試聽真的發聲、停止後無聲、不在 Undo 歷史裡；試聽中刪除音軌或開始錄音會先停掉試聽的音。M3e 加上：量化強度（50% 移一半、再一次再移一半、0% 不動、超出範圍拒絕且不留 Undo 步驟）、量化長度（結尾對齊格線、太短的音符至少一格、Undo/Redo）、剪貼簿（相對位置、排序、不會放到 0 之前）、貼上是一個 Undo 步驟並且真的有聲音、貼到重疊位置拒絕。冒烟測試在 UI 上走一遍：新增樂器音軌、雙擊建立片段、開啟鋼琴卷簾、加音符、移動、Delete 刪除、改力度、Q 量化與 Undo、Ctrl+A 全選、Ctrl+C 複製後在播放位置 Ctrl+V 貼上、Ctrl+X 剪下、50% 加長度的量化，每一步一個 Undo。

## 尚未做

MIDI 鍵盤輸入與錄音、MIDI 檔匯入匯出與 Tempo 變化（M3c）、音色選擇（M3d）、用系統剪貼簿在不同程式之間複製音符、Swing 量化。
