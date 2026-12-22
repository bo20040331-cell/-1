# BodyLink 規格

BodyLink 是本機即時音訊／排程資料線，與 MCP 指令線分離。listener 只綁 `127.0.0.1`，以隨機 token 驗證。桌面 AppController 擁有 BodyServer 與 AudioBridge，並在關閉時先停止麥克風背景送出，再關閉 server 和移除音訊 callback。

## 訊框

Little-endian 固定 20-byte 標頭：`AURB` magic (u32)、版本 (u16)、類型 (u16)、payload 長度 (u32)、單調時鐘時間戳 (u64)，接續 payload。payload 上限 1 MiB；錯誤 magic、版本、類型、長度或截斷訊框都應斷線。類型 1–9 依序為 hello、麥克風 float32 mono（另帶取樣率）、transport（拍點／速度／播放狀態）、note（軌道／音高／力度／開始拍／長度拍）、cancelFuture、AI voice float32 mono、AI state (rest/listen/think/speak/play)、userSpeaking、heartbeat。Hello payload 應含協定版本與 token；token 驗證須在 listener 完成後落地。

## 執行緒與失聯

音訊 callback 僅可讀寫預先配置的 SPSC FIFO；socket I/O 留在背景執行緒。滿載丟棄並計數。心跳逾時或斷線時丟棄未來音符並淡出 AI 聲音。速度、播放頭跳轉或停止都使尚未發聲的排程失效。排程音符預設試聽；寫入軌道只能經 CommandBus，保留 undo。

純 C++ 核心提供訊框與 payload encode/decode，以及固定容量麥克風 SPSC FIFO、輸入/輸出 RMS atomic 和私有預覽音源。桌面裝置 callback 把第一個啟用輸入寫進 FIFO，將 mono 預覽累加到每個輸出通道；背景執行緒把 FIFO 區塊送給 BodyServer。AppController 訊息執行緒輪詢 Edit 傳輸並送出 transport，狀態和 RMS 更新兩個 ParticleOrb。預覽音符不建立或修改 Edit。

限制：目前傳輸快照沿用 AppController 30 Hz UI timer（約 33 ms）；AudioBridge 的 AI voice 輸入尚未接線。音訊 callback 以 48 kHz 作預設，裝置啟動時更新取樣率。未在編譯器上驗證 JUCE 8 callback 簽名。

## 延遲測量

音訊設定視窗提供「測量延遲」按鈕，透過 AudioDeviceManager callback 對輸出送 1 ms 短脈衝，並在脈衝後於所有啟用輸入中偵測超過門檻的回音；以樣本數除以目前取樣率顯示往返毫秒。偵測逾時或沒有裝置時顯示「量不到，請把輸出接回輸入或靠近麥克風」，不顯示估算值。callback 只讀寫已存在的通道緩衝區、比較門檻和更新 atomic 結果；裝置名稱、緩衝大小、取樣率及文字顯示由 UI timer 更新。核心 `LatencyMeasurement` 是無配置的樣本計數器，單元測試以模擬回路驗證樣本換算及無回路狀態。此測量依賴實際輸入可收到輸出脈衝；回音或環境噪音可能觸發門檻，因此建議在安靜環境測量。

## 後續訊息草案（未實作）

- 視覺：帶時間戳的分析畫格、亮度/色彩特徵與來源標籤；不傳未授權的外部內容。
- 記憶：帶 project/session 範圍、建立時間、有效期限及使用者可清除識別碼的文字記憶項；不可由訊息直接改專案。

第三方依賴：此模組與假大腦目前無新增第三方程式碼或依賴。
