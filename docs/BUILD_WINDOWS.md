# Windows 建置指南

## 需要的工具

| 工具 | 版本 | 備註 |
|---|---|---|
| Windows | 10 或 11，x64 | |
| Visual Studio | 2022 或更新 | 安裝時勾選「使用 C++ 的桌面開發」工作負載 |
| CMake | 3.24 以上 | Visual Studio 內建的版本即可；或從 cmake.org 安裝 |
| Git | 任意近期版本 | CMake 用它下載 JUCE、Tracktion Engine、Catch2 |

第一次設定（configure）會從 GitHub 下載相依套件，需要網路，約數分鐘。完整建置約 10 到 20 分鐘，視電腦而定。

## 建置與執行

在專案根目錄開啟 PowerShell（或「Developer PowerShell for VS」）：

```powershell
cmake --preset windows-msvc             # 設定，產生 build\windows-msvc\AuroraDAW.sln
cmake --build --preset windows-release  # 建置 Release
ctest --preset windows-release          # 執行單元測試
.\build\windows-msvc\apps\desktop\AuroraDesktop_artefacts\Release\AURORA.exe
```

Debug 版本：把 `windows-release` 換成 `windows-debug`。

也可以直接用 Visual Studio 開啟 `build\windows-msvc\AuroraDAW.sln`，把 `AuroraDesktop` 設為啟動專案後按 F5。

## 安裝程式（M7a）

另外安裝 [Inno Setup 6](https://jrsoftware.org/isdl.php)（CI 用 6.7.1）後，**重新執行一次** `cmake --preset windows-msvc`（讓 CMake 找到 `ISCC.exe`），再：

```powershell
cmake --build --preset windows-release --target aurora_installer
# 產生 build\windows-msvc\installer\AURORA-Setup-<版本>-x64.exe
pwsh packaging\windows\test-installer.ps1 -Setup (Get-Item build\windows-msvc\installer\AURORA-Setup-*-x64.exe)
```

沒裝 Inno Setup 時設定階段會顯示「Inno Setup 6 not found」，`aurora_installer` 目標不存在，其他建置不受影響。`test-installer.ps1` 會靜默安裝到暫存資料夾、跑一次安裝後的冒煙測試、再靜默移除，CI 每次都會跑。

不想自己建置的話，可以直接下載 CI 產生的安裝程式：PR 或 main 的 Windows build 頁面最下方 Artifacts 裡的 `AURORA-Setup-windows-x64-…`（zip 內就是安裝程式）。

## 冒煙測試

```powershell
.\build\windows-msvc\apps\desktop\AuroraDesktop_artefacts\Release\AURORA.exe --smoke-test
echo $LASTEXITCODE   # 0 表示成功
```

程式會正常啟動、開啟視窗並建立 Tracktion Engine，約 2 秒後自動切換到 Mix 工作區、按 Play/Stop、把 Tempo 改成 128 再 Undo，然後關閉。任何一步失敗結束碼就是 1。CI 每次都會跑這一步。它只證明程式能啟動與正常結束，**不能證明畫面正確**，畫面需要人眼確認。

## M0a 驗收步驟（開發者在自己的 Windows 上做）

1. 依上方指令建置成功，沒有錯誤。
2. `ctest` 顯示 `100% tests passed`。
3. 直接執行 `AURORA.exe`（不加參數），應看到：
   - 視窗標題 `AURORA 0.0.1`；
   - 深色背景，中央有「AURORA」字樣；
   - 底部狀態列顯示版本、JUCE 與 Tracktion Engine 版本，以及目前的音訊裝置（例如 `Audio: 喇叭 (Realtek) @ 48000 Hz / 480`）。
4. 視窗可以縮放、最小化、關閉，關閉後程式結束。

## M0b 驗收步驟

1. 視窗上方有選單列 File／Edit／View／Transport，下面是 Transport Bar（AURORA、Play、BPM 120、TIME 4/4），再下面是四個分頁 Arrange／Compose／Mix／AI Studio。
2. 點分頁或按 `Ctrl+1` 到 `Ctrl+4` 會切換工作區，每頁顯示用途與預計完成的里程碑。
3. 按 Play（或空白鍵）變成 Stop，再按回到 Play。**目前不會有聲音**，這是預期行為。
4. 雙擊 BPM 數字，輸入 `128` 按 Enter：BPM 變 128，視窗標題名稱後面出現 `*`。輸入 `5` 或 `abc` 應被拒絕，狀態列顯示紅色錯誤。輸入跟目前相同的數字（例如 `128.0`）不會出現 `*`。
5. `Ctrl+Z` 回到 120、`*` 消失；`Ctrl+Y` 再回到 128。Edit 選單顯示「Undo Set Tempo to 128 BPM」。
6. `Ctrl+S` 存檔：選位置、輸入名稱（可用中文），會建立 `名稱.aurora` 資料夾，裡面有 `project.json`。標題的 `*` 消失，標題開頭變成你輸入的名稱。
7. `Ctrl+N` 開新專案；`Ctrl+O` 選剛才的 `.aurora` 資料夾開啟，BPM 應是 128。
8. 有未存檔變更時關閉視窗，會詢問是否存檔；選 Cancel 視窗不會關。

## M1a 驗收步驟

1. 狀態列左邊顯示音訊裝置（例如 `Speakers (Realtek) @ 48000 Hz / 512`）。`Ctrl+,`（File > Audio Settings）打開設定視窗，可以換輸出裝置、取樣率、緩衝區；改完狀態列跟著變。
2. `Ctrl+I`（File > Import Audio）選一個 WAV（或 AIFF／FLAC／Ogg）。Arrange 分頁出現一行「Track 1 檔名 0:00.000 - 長度」，標題出現 `*`。
3. 按空白鍵：**喇叭應該聽到聲音**，Play 左邊的時間開始走。再按空白鍵停止，時間停在原處；`Home` 回到 0:00.000。
4. 播到最後會自己停下，狀態列顯示「Reached the end」；再按 Play 從頭播。
5. 再匯入一個檔案，變成 Track 2，兩個一起播。`Ctrl+Z` 移除最後匯入的檔案，`Ctrl+Y` 加回來。
6. 改 BPM 不影響音訊播放速度（音訊片段以秒為單位放置），這是預期行為。
7. 存檔只會存設定（狀態列會提示）；**重新開啟後片段不在，是預期行為**，M1b 會補上。

## M1b 驗收步驟

1. 匯入一兩個聲音檔，`Ctrl+S` 存成新專案（例如 `測試歌.aurora`）。在檔案總管打開這個資料夾：裡面有 `project.json`、`edit.tracktionedit` 和 `audio` 資料夾，`audio` 裡是剛才的聲音檔副本。
2. `Ctrl+N` 開新專案，再 `Ctrl+O` 打開剛才的專案：片段都回來了，按空白鍵有聲音。
3. 關掉 AURORA，把整個 `.aurora` 資料夾搬到別的地方（例如桌面），再開啟：一樣正常，有聲音。
4. 把 `audio` 裡的一個檔案改名，再開啟專案：會跳出提示，列出找不到的檔案；那個片段播放時沒有聲音。
5. 自動存檔：匯入一個檔案但**不要存檔**，等一分多鐘，然後用工作管理員「結束工作」強制關閉 AURORA。重新開啟時會問「Restore unsaved work?」，選 Yes，剛才的片段回來了，標題有 `*`；按 `Ctrl+S` 存檔。
6. 正常關閉 AURORA 後再開啟，不應該出現還原提示。

## M1c 驗收步驟

1. 匯入一個聲音檔，按空白鍵播放。拖動 Transport Bar 右邊的 **MASTER** 推桿：往左聲音變小，往右變大，右邊數字顯示 dB。雙擊推桿回到 0 dB。
2. 放開推桿後 `Ctrl+Z`：音量回到拖動前的位置（整個拖動只算一步）；`Ctrl+Y` 再回來。
3. 把總音量調到例如 -10 dB，`Ctrl+S` 存檔，`Ctrl+N` 再 `Ctrl+O` 打開：推桿還在 -10 dB。
4. `Ctrl+E`（File > Export WAV）選位置和檔名，狀態列顯示「Exported ...」。用 Windows 內建播放器打開這個 WAV：聽到的內容和 AURORA 播放的一樣，音量也反映總音量；長度從 0 秒到最後一個片段結尾。
5. 開新的空專案時，File > Export WAV 是灰的（沒有東西可以輸出）。

## M1d 驗收步驟

1. `Ctrl+,`（File > Audio Settings）在輸入（Input）那裡打開麥克風或錄音介面的輸入。
2. Transport > Recording Input 確認選到剛才的輸入。
3. 按 **R**（或 Rec 按鈕），按鈕變紅、狀態列顯示「Recording from ...」；對麥克風說話或唱幾秒，再按 R（或空白鍵）停止。Arrange 多一行新的軌道，按 Home 再按空白鍵可以聽到剛才錄的聲音。
4. `Ctrl+Z` 移除剛才的錄音，`Ctrl+Y` 加回來。
5. 先匯入一首歌，再按 R 錄音：錄音時歌會照常播放（可以跟著唱）；錄好後兩軌一起播。
6. 存檔後在檔案總管打開專案的 `audio` 資料夾，錄好的 WAV 在裡面。
7. 錄音時聽不到自己的聲音是預期行為（沒有輸入監聽，避免喇叭回授）。

## M7a 驗收步驟（安裝程式）

1. 下載並執行 `AURORA-Setup-<版本>-x64.exe`。Windows 可能顯示「Windows 已保護您的電腦／未知的發行者」，這是因為安裝程式沒有程式碼簽章：按「其他資訊」→「仍要執行」。
2. 安裝精靈：第一頁可選只為自己安裝（預設，不需要管理員）或所有使用者；接著是 AGPL 授權頁、安裝位置、可勾選「建立桌面捷徑」。完成後勾著「Launch AURORA」按 Finish，AURORA 會開啟。
3. 開始選單搜尋「AURORA」可以找到並開啟；安裝資料夾裡有 `aurora-mcp.exe`（讓 AI 應用程式透過 MCP 操作 AURORA，見 docs/AI_AGENT.md）、`LICENSE.txt`、`THIRD_PARTY_LICENSES.md`、`SOURCE.txt`（原始碼網址）。
4. AURORA 開著時再執行一次同一個（或更新的）安裝程式：會提示先關閉 AURORA，然後覆蓋安裝，開始選單只有一個 AURORA。
5. 「設定 > 應用程式」找到 AURORA，解除安裝：程式資料夾與捷徑消失；之前存的專案、`%APPDATA%\AURORA` 的設定與外掛清單仍在。

## 常見問題

- **找不到編譯器 / generator**：確認已安裝 Visual Studio 的 C++ 工作負載。
- **下載相依套件失敗**：檢查網路或公司防火牆是否擋 GitHub。
- **狀態列顯示 `No audio device`**：表示沒有可用的輸出裝置，不影響 M0a 驗收，但請在回報中註明。
