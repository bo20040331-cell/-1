# 假大腦（目前為協定樣板）

本目錄只使用 Python 標準函式庫。BodyLink 協定預定透過 `127.0.0.1` TCP、隨機 token 驗證；目前桌面程式尚未整合監聽器，因此此樣板會明確停止，不會連到其他主機或假裝已成功排程。

接上正式 listener 後，請將本程式的 `PORT` 與 token 讀取改為 listener 發布的本機連線資訊，先送 hello/版本，再每兩拍提前傳送一個排程和弦。替換真大腦時，讓它只輸出相同的已驗證訊框；專案變更仍須由 AURORA Command API 核准與執行。

驗證語法：`python -m py_compile examples/fake_brain/fake_brain.py`。
