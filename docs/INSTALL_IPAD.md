# 在 iPad 上安裝 AURORA（免費側載）

這份步驟是給第一次側載 App 的人看的。你需要一台 Windows 電腦、一條 USB 線，以及自己的 Apple ID。免費帳號可以安裝，但每 7 天要重新簽一次。

## 1. 下載 iPad 版

1. 打開 [GitHub Actions 的 iPadOS build check](https://github.com/bo20040331-cell/-1/actions/workflows/ios.yml)。
2. 如果這個分支還沒有執行紀錄，按 **Run workflow**，選擇包含你要安裝版本的分支，再按一次 **Run workflow**。等執行完成且狀態成功後，點開那筆紀錄。
3. 往下找到 **Artifacts**，下載名稱像 `AURORA-iPadOS-unsigned-<commit>` 的成品。GitHub 會先下載一個 ZIP 檔。
4. 解壓縮 ZIP，找到裡面的 `.ipa` 檔；等等要把它交給 Sideloadly。

## 2. 在 Windows 安裝 Sideloadly

1. 到 [sideloadly.io](https://sideloadly.io/) 下載並安裝 Sideloadly。
2. Sideloadly 在 Windows 需要 **iTunes 和 iCloud 的網頁下載版**。從 Sideloadly 網站提供的下載連結安裝這兩個程式；Microsoft Store 版不適用。若電腦已裝 Microsoft Store 版的 iTunes 或 iCloud，先從 Windows「設定 > 應用程式」解除安裝，再裝網頁下載版。

## 3. 用自己的 Apple ID 簽署並安裝

1. 用 USB 線把 iPad 接到電腦。iPad 跳出詢問時，點「信任這台電腦」，再輸入 iPad 的解鎖密碼。
2. 開啟 Sideloadly，把剛才解壓縮出的 `.ipa` 拖進視窗，並填入你自己的 Apple ID。
3. 按 **Start**。第一次可能會要求輸入 Apple ID 密碼或雙重認證碼；請只在 Sideloadly 裡自行輸入，不要把密碼或驗證碼傳給別人。使用一個專門拿來側載的 Apple ID 會比較安心。
4. 等 Sideloadly 顯示安裝完成，再拿起 iPad。

## 4. 在 iPad 開啟 App

1. 打開「設定 > 隱私權與安全性 > 開發者模式」，開啟後依照提示重新啟動 iPad。重新開機後若再問一次，選擇開啟並輸入密碼。
2. 打開「設定 > 一般 > VPN 與裝置管理」，在「開發者 App」裡點自己的 Apple ID，選擇信任。
3. 回到主畫面，點 AURORA 開啟。

## 免費側載的限制

- 免費 Apple ID 簽署的 App，簽章 7 天後會過期；過期後 App 會打不開。把同一個 `.ipa` 再拖進 Sideloadly、按 **Start** 重裝即可續用。
- 續簽時直接用 Sideloadly 重裝，**不要先刪除 iPad 上的 AURORA**；保留 App 再重裝，作品資料才會留下。自己也可以定期把專案存到「檔案」裡備份。
- 同一台 iPad 同時最多能放 3 個用免費 Apple ID 側載的 App。

## 先知道的事

- iPad 版目前沿用電腦版介面，還沒為觸控重新設計，也**還沒有在 iPad 上實機測試過**。
- iPad 版沒有外掛（VST3 插件）；內建效果器仍可使用。
- 可選擇改用 [SideStore](https://sidestore.io/) 自己在 iPad 上續簽 App；它的首次設定比較複雜，請依照 [SideStore 官方安裝說明](https://docs.sidestore.io/docs/installation/install)操作。
