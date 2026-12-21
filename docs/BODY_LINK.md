# BodyLink 規格

BodyLink 是本機即時音訊／排程資料線，與 MCP 指令線分離。任何 listener 必須只綁 `127.0.0.1`，以隨機 token 驗證；本文目前描述規格與已落地的純 C++ 核心，TCP listener、token 發布與桌面整合尚未實作。

## 訊框

Little-endian 固定 20-byte 標頭：`AURB` magic (u32)、版本 (u16)、類型 (u16)、payload 長度 (u32)、單調時鐘時間戳 (u64)，接續 payload。payload 上限 1 MiB；錯誤 magic、版本、類型、長度或截斷訊框都應斷線。類型 1–9 依序為 hello、麥克風 float32 mono（另帶取樣率）、transport（拍點／速度／播放狀態）、note（軌道／音高／力度／開始拍／長度拍）、cancelFuture、AI voice float32 mono、AI state (rest/listen/think/speak/play)、userSpeaking、heartbeat。Hello payload 應含協定版本與 token；token 驗證須在 listener 完成後落地。

## 執行緒與失聯

音訊 callback 僅可讀寫預先配置的 SPSC FIFO；socket I/O 留在背景執行緒。滿載丟棄並計數。心跳逾時或斷線時丟棄未來音符並淡出 AI 聲音。速度、播放頭跳轉或停止都使尚未發聲的排程失效。排程音符預設試聽；寫入軌道只能經 CommandBus，保留 undo。

純 C++ 核心提供訊框與 payload encode/decode，以及固定容量麥克風 SPSC FIFO、輸入/輸出 RMS atomic 和私有預覽音源。預覽音符依拍點換算樣本位置，不建立或修改 Edit；速度、播放頭跳轉與停止會取消未響音符，斷線會讓活動預覽音淡出 50 ms。AudioBridge 目前仍是可獨立呼叫的核心，尚未接入 Tracktion callback、桌面生命週期或 TCP listener；AI voice 的 FIFO/淡出及心跳逾時計時也未完成。假大腦 client 目前仍無法實際連線。

## 延遲測量

設定 UI 應送短脈衝並從實際輸入回收，依輸入/輸出時間戳顯示往返毫秒；找不到相關輸入回路時顯示「量不到」，不得回報推測值。設定 UI 與音訊回路偵測尚未實作。

## 後續訊息草案（未實作）

- 視覺：帶時間戳的分析畫格、亮度/色彩特徵與來源標籤；不傳未授權的外部內容。
- 記憶：帶 project/session 範圍、建立時間、有效期限及使用者可清除識別碼的文字記憶項；不可由訊息直接改專案。

第三方依賴：此模組與假大腦目前無新增第三方程式碼或依賴。
