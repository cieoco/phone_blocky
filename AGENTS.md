# AGENTS.md

本檔是 phone_blocky 給 AI 程式助理（Codex、Claude Code 等）的共用專案說明。
`CLAUDE.md` 透過 `@AGENTS.md` 引用本檔，**請只修改本檔**，避免兩份內容分歧。

---

## 專案定位

**phone_blocky** 是一塊 ESP32 桌上測試板，供機構組同事用手機網頁快速驗證馬達與舵機機械行為。它與 `motorControl`（主控板）並存但不互連，目標是讓命令格式與主系統語意對齊，以利機械參數移交。

詳見 [docs/專案角色說明.md](docs/專案角色說明.md)。

---

## 開發環境與常用指令

### 韌體（ESP32 / PlatformIO）

```powershell
pio run                                         # 編譯
pio run --target upload                         # 燒錄
pio run --target uploadfs                       # 上傳 LittleFS 網頁檔（data/ 目錄）
pio device monitor                              # 序列監視器（115200 baud）
pio run --target upload && pio device monitor   # 燒錄 + 監視
```

### AI 中繼服務（Python / ai-relay/，選用）

```powershell
cd ai-relay
pip install -r requirements.txt
cp .env.example .env  # 填入 Azure OpenAI 金鑰（.env 不進版控）
uvicorn main:app --reload --port 8000
```

### 根目錄 Python 工具

```powershell
python usb.py       # Tkinter 互動式 USB 序列指令
python usb_plot.py  # Tkinter + matplotlib 即時繪圖
python inst.py      # Azure 語音辨識 → 序列指令（實驗用，需本機 config.py）
```

`config.py` 只存放 `inst.py` 用的 Azure 金鑰（`KEY`、`END`），**已列入 `.gitignore`，不可再加回版控**；
新環境請自行建立。任何金鑰、密碼一律不得寫進會被 commit 的檔案。

### 桌面調校工具（motor_tuner/，選用）

PC 端 PyQt6 單馬達調參工具（PID、自動估參、曲線圖），WiFi(WS) 與 USB 兩種傳輸皆可。
執行 `motor_tuner/run.bat`，詳見 [motor_tuner/README.md](motor_tuner/README.md)。
`motor_tuner/build*/`、`dist/`、`.venv/` 為建置產物，不要修改。

`motor_tuner/flash_profiles.py` 定義燒錄選項與四檔 Offset。原燒錄分頁預設競賽學生車版，也保留教學版；EXE 依 profile 分目錄包入兩套，不得缺檔時退回其他角色，且不包入裁判憑證或 WAV。打包用 `build_exe.bat` 明確建置 `esp32dev`／`esp32dev_competitor`。相關修改加跑 `motor_tuner/.venv/Scripts/python tests/check_tuner_flash.py`，不得在 UI 測試中實際燒板。發布用產物由打包器生成，不手改 bin／EXE。

---

## 驗證（修改後必跑）

全部離線執行，不需連板子：

```powershell
.venv-check/Scripts/python -m unittest discover -s tests -v   # schema / prompt / 對齊測試
node tests/check_frontend.cjs                                 # 前端（ai.html 等）邏輯
node tests/check_realtime.cjs                                 # joy.html 即時指令契約
node tests/check_examples.cjs                                 # data/examples/ 內建範例
node tests/check_hardware_test.cjs                            # hardware_test.html 啟動/執行/確認流程
node tests/check_oled.cjs                                     # OLED 翻譯／互斥／警告
wsl bash tools/check_i2c_sensors.sh                           # 共用 I2C、TCS34725 驅動與原始韌體解析（需 g++）
node tests/check_competition.cjs                              # 競賽前端、音效去重／缺檔處理、授權操作
node tests/check_student_layout.cjs                           # 學生頁手機排版（需 Playwright 與 Chrome）
node tests/check_timer_referee.cjs                            # 純計時裁判頁（需 Playwright 與 Chrome）
```

- 改了 `ai-relay/prompts.py` 的 `SYSTEM_PROMPT` → 必須執行 `python tools/sync_ai_prompt.py`，把提示詞同步進 `data/ai.html`。
- 改了韌體 → 至少 `pio run` 編譯通過。
- 改了 `data/` 網頁 → 需 `uploadfs` 才會到板子上；更新 `blockly.html` 內 script 的 `?v=` 版本字串以避免手機快取。
- 改了 `data/examples/` → 必須執行 `node tests/check_examples.cjs`（範例是手寫 XML，這是唯一不用上板子就能驗的關卡）。
- 改了 `data/hardware_test.html` → 必須執行 `node tests/check_hardware_test.cjs`（它用假 DOM + 假時鐘把整條啟動／執行／確認鏈跑過一遍）。

---

## 架構總覽

### 韌體層（src/）

```
main.cpp
  ├── jsonTask   ← 套用新 PROG、每 10 ms 整圈執行 loop、角度控制
  └── serialTask ← USB 序列：`{...}` JSON 行與 WebSocket 共用同一個 router；
                   另支援舊 M/S 純文字指令（僅 serial mode）

CommChannel.h        ← 傳輸/協定/回應出口解耦；回應與 telemetry 走回指令來源通道（WS 或 SERIAL）
CommandProcessor.h   ← 核心指令解析與馬達/舵機/感測器執行、PROG 直譯器
  ├── MotorController.h   ← AFMotor 驅動，介面：pwmSigned(±100)
  ├── ServoController.h   ← ESP32Servo，S1(GPIO5) / S2(GPIO13)
  ├── EncoderHandler.h    ← ESP32 PCNT 硬體計數，M3/M4 有編碼器
  └── PWMManager.h        ← 一般 PWM 只用 timer 0 的 0/1/8/9 通道（馬達用 timer 1/2、舵機用 timer 3）
HardwareConfig.h     ← 馬達/舵機能力表（MotorCap 等），對應 capabilities 指令

WebServerHandler.h/.cpp ← AsyncWebServer + WebSocket（ws://<ip>/ws），HTTP API 端點
ProgramStore.h       ← PROG JSON 存檔（NVS，含舊 LittleFS 遷移），支援開機自動執行
CommandTranslator.h  ← 舊格式 command:"motor_control" → 新格式 cmd:"pwm"（相容層）
```

目前沒有 PS4 手把功能；舊文件中的 PS4 描述不適用。

### 前端層（data/）

```
index.html            ← 主選單，連結至各子頁面
blockly.html          ← 頁面容器，載入以下四個 JS 模組（blockly.min.js 以 .gz 提供）
  appBlock.js   (1) 積木 UI 定義（外觀、欄位、下拉選單）
  appIr.js      (2) IR Node 類別 + 積木→IR 翻譯器
  appJson.js    (3) workspace 遍歷 → IR 陣列
  app.js        (4) IR 陣列 → PROG JSON → WebSocket 送出
blockly_test.html     ← Blockly 測試頁
joy.html + joy.js     ← 即時觸控搖桿 → cmd JSON（含角度模式）
hardware_test.html    ← 13 項硬體檢測（馬達/編碼器/舵機/感測器/數位-PWM 輸出/
                        編碼器手轉/I2C 從機/AMB82 相機）。詳細區預設收合、底部執行列可中止；
                        項目清單由 TEST_ITEMS 表驅動（報告也從它推導）
ai.html               ← AI 自然語言 → PROG（瀏覽器直接呼叫 Azure；ai-relay/ 為選用獨立服務）
set.html              ← WiFi 設定、PID 與編碼器/減速比/保持參數
plotter.html          ← 即時資料繪圖
wiring.html           ← 接線圖與腳位對照
hw_config.json        ← 前端硬體元資料
examples/             ← 內建範例程式（唯讀）：index.json 清單 + 每支一個 .xml
```

`app_combined.js` 未被任何頁面載入，屬舊檔；修改請以四個模組為準。

#### Blockly 四步流程

```
使用者拖拉積木
  ↓ parseWorkspaceToIR()           [appJson.js]
    getTranslator(block.type)(block) → IR Node 物件   [appIr.js]
  ↓ node.toJson()                  [appIr.js 各 Node 類別]
    每個積木對應一條 JSON 指令
  ↓ runBlocklyCode()               [app.js]
    { mode:'PROG', setup:[...], loop:[...] }
  ↓ WebSocket
    CommandProcessor（韌體）
```

**新格式積木**（直接生成正確指令）：

| 積木名稱 | 生成 JSON |
|----------|-----------|
| `motor_pwm` | `{ cmd:"pwm", motor, duty:±100 }` |
| `motor_speed` | `{ cmd:"speed", motor, rpm:60-250 }` ← 閉迴路 RPM（M3/M4 有編碼器） |
| `motor_stop` | `{ cmd:"stop", motor }` |
| `motor_position` | `{ cmd:"move_to", motor, deg:度數×100 }` ← 固定小數點格式，到位後保持角度 |
| `motor_move_by` | `{ cmd:"move_by", motor, deg:度數×100 }` ← 相對角度移動，到位後保持角度 |
| `motor_zero` | `{ cmd:"zero", motor }` |
| `servo_set` | `{ cmd:"servo", ch, deg }` |

**感測器積木**（都是 value-producing，可放進任何數值插槽或 `if` 條件）：

| 積木名稱 | 生成 JSON | 預設腳位 |
|----------|-----------|----------|
| `arduino_ultrasonic` | `{ command:"arduinoUltrasonic", trigPin, echoPin }` | 2 / 33 |
| `lego_button` | `{ command:"legoButton", pin }` | 4 |
| `ir_digital` | `{ command:"digitalRead", pin }` | 15 |
| `ir_analog` | `{ command:"analogRead", pin }` | 32 |
| `arduino_digitalRead` | `{ command:"digitalRead", pin }` | 15 |
| `arduino_analogRead` | `{ command:"analogRead", pin }` | 32 |
| `encoder_read` | `{ command:"encoderRead", motor, read:"deg"\|"ticks"\|"rpm" }` | M3/M4（A=35/B=34、A=36/B=39）|

`ir_digital` / `ir_analog` 是「具名版」的數位／類比讀取：欄位名同為 `PIN`，直接共用
`translateDigitalRead` / `translateAnalogRead`，**產生的 JSON 與通用積木完全相同**，韌體不必
認識新指令。板子上接的就是紅外線模組（硬體檢測頁的 GPIO15 / GPIO32 兩項測的也是它）。

`arduino_digitalRead` / `arduino_analogRead` **同時列在「Arduino」與「感測器」兩個分類**
（Blockly 允許，拖出來是同一顆積木）：在 Arduino 分類它們是與 `digitalWrite` /
`analogWrite` 成對的 GPIO 基本積木，在感測器分類則是給上面沒具名到的其他模組用。

`encoder_read` 的 `read` 值與韌體 `ENCODER_READ_DEG/TICKS/RPM` 對應，角度相對 `zero` 的零點。

**流程控制積木**（容器，可互相包，**最多 8 層**）：

| 積木名稱 | 生成 JSON |
|----------|-----------|
| `controls_if` | `{ command:"if", condition, then:[...], else:[...] }` |
| `controls_repeat_ext` | `{ command:"repeat", times:<值>, do:[...] }` ← 次數進入時求值一次 |
| `controls_whileUntil` | `{ command:"while", mode:"WHILE"\|"UNTIL", condition, do:[...] }` ← 每圈重新判斷 |

層數上限三處需一致：韌體 `PROG_MAX_BLOCK_DEPTH`（CommandProcessor.h）、前端 `MAX_BLOCK_DEPTH`（app.js）、
`platformio.ini` 的 `ARDUINOJSON_DEFAULT_NESTING_LIMIT=32`（每層積木佔 2 層 JSON，拿掉會退回只剩 3 層）。
頂層 loop 每圈完成後間隔約 10 ms 再整圈執行，容器同步執行；競賽學生車由 `ControlTiming::LoopCadence` 對齊此節奏。`delay` 與每圈迴圈經 `programYield()` 讓出 CPU 並維持 10ms 控制節拍（含 I2C 從機的主機命令落地與看門狗，見 `setProgramServiceHook`），新程式到達時全部跳出。
`updateAngleControl()` 所有入口共用 `ControlTiming::takeStep`：距上次不足 10ms 不更新，10–100ms 使用實際時間差；超過 100ms 則重設時間基準並跳過該步，避免把閒置期間計入 PID／斜坡。不得把同毫秒呼叫補成 0.01 秒。時間、閒置恢復與環回測試隨 `bash tools/check_competition_core.sh` 執行。
**不要在 `programYield()` 裡呼叫 WebSocket 逾時檢查**：Blockly 頁沒有心跳，會提早停掉正常的延遲動作。
AI 子集（`prompts.py` / `schema.py` / `ai.html`）目前不產生迴圈。

其餘積木：`arduino_setup/loop`、`arduino_delay`、`logic_*`（含 `logic_operation` 且／或）、
`math_*`（`math_arithmetic` 含 MODULO、`math_abs`、`math_random_int`→`math_random`、`math_constrain`、`math_map`，整數運算）、
`arduino_pinMode`、`arduino_digitalWrite`、`arduino_analogWrite`、
`arduino_millis`、`arduino_serial_println`、`message_print`、`plot_print`。

**數值插槽**：上表積木的動力／角度／RPM，以及延遲毫秒，都是可接積木的插槽（預設放數字積木）。
只放數字時輸出整數常數（前端檢查範圍，JSON 與舊版相同）；接變數／算式時輸出表達式物件，由韌體
`parseNumericArg` / `numericArg` 在執行時求值並夾限。舊存檔（數值是 field）載入時由 `app.js`
的 `upgradeLegacyXml` 轉成插槽，新增這類積木時要一併登記到 `LEGACY_NUMBER_FIELDS`。

**副程式**：工具箱「副程式」分類由 `app.js` 的 `subroutineFlyout()` 動態產生（只放無回傳值的
`procedures_defnoreturn` / `procedures_callnoreturn`）。PROG 頂層選用 `procedures:[{name,params,body}]`，
呼叫為 `{command:"call",name,args}`；參數用 Blockly 變數 ID。韌體 `parseProgramDoc` 統一解析
setup／loop／procedures（stage 與存檔驗證共用），拒絕遞迴，呼叫算一層計入 8 層上限。
被停用（disabled）的積木不翻譯、不執行。

**存檔**：`ProgramStore.h` 存在專用 NVS 分割區 `prog`（`partitions.csv`，128 KB），找不到時退回預設 NVS；
`/api/program` 的解析與回應在 `ProgramPayload.h`（不要再用固定大小 JsonDocument 裝 XML）。
存檔上限 JSON+XML 32 KB，前端 `MAX_SAVE_BYTES` 與韌體 `PROGRAM_STORE_MAX_BYTES` 需一致。
積木頁「程式操作」分 ESP32（`saveFile` / `openFile`，板子只存一支）與本機（`downloadFile` / `openLocalFile`，.xml）兩組；
`loadXmlIntoWorkspace` 失敗會還原原本積木，`workspaceDirty` / `workspaceMatchesEsp32` 決定是否跳確認。
改了 `partitions.csv` 需 `pio run --target upload`（會寫入分割表）；`uploadfs` 不受影響。

**不默默略過積木**：`getTranslator` 遇到不認得的積木會丟出錯誤；沒接在 setup／loop 裡的積木
不翻譯，只在執行／存檔時顯示「有 N 個積木不會執行」。新增積木時務必在 `getTranslator` 登記。

舊版「馬達」「舵機」積木已於 2026-10-09 刪除（不需讀取舊程式），含此兩積木的舊 XML 無法載入。
韌體端的舊 JSON 相容層（`CommandTranslator`、`motor_control` / `servo_control`）仍保留。

> `move_to` 與 `move_by` 的 `deg` 欄位單位均為「度 × 100」的整數（固定小數點），韌體端除以 100 還原。
>
> **到位後保持角度**：`move_to` / `move_by`（含直接指令與 joy.html 角度模式）到位後一律進入 `POSITION_PHASE_HOLD`，閉迴路持續修正、被外力推動會夾回目標。保持力道/死區由 `holdSettleDeg` / `holdKi` / `holdMaxDuty` 決定（set.html 可調）。要解除保持，對該馬達下 `stop`（或 `pwm` / `speed` 切換模式）。

### 硬體能力（hw_config.json）

| 元件 | ID | 有編碼器 | 腳位 |
|------|----|----------|------|
| M1 | afm=1 | ✗ | — |
| M2 | afm=2 | ✗ | — |
| M3 | afm=3 | ✓ | A=35, B=34 |
| M4 | afm=4 | ✓ | A=36, B=39 |
| S1 | — | — | GPIO 5 |
| S2 | — | — | GPIO 13 |

使用者腳位：LEGO 按鈕 4、超音波 TRIG 2 / ECHO 33、數位輸入 15、類比輸入 32。

OLED：SSD1306 I2C 128×32（0.91 吋），SDA21 / SCL22，0x3C 或 0x3D。
`oled_text` / `oled_value` / `oled_clear` 自動初始化，僅支援每行 21 個 ASCII 字元、共 4 行。
與對上 I2C／`blockly_func_*` 互斥，前端警告與韌體 `parseProgramDoc` 皆檢查。
角色切換只在主迴圈 `applyPendingProgramIfAny`，由 `I2CSlaveBridge::setSuspended` 停用 callbacks／佇列／看門狗；勿從 WS callback 切換 Wire。
停止程式保留角色；新程式依 OLED／TCS34725 用途選擇角色。AI 子集尚不產生 OLED 指令。

TCS34725：`tcs34725_read` 數值積木，channel=`r/g/b/c`；0x29、24 ms、1 倍增益。
與 OLED 共用 SDA21/SCL22，統一由 `PeripheralI2cBus` 啟閉 Wire，驅動不可自行 end／重啟共用匯流排。
對下角色由 OLED 或 TCS 值表達式自動選擇，與對外功能及 21/22 GPIO 互斥。
`Tcs34725Sensor` 非阻塞初始化，24 ms RGBC 快取，準備中／失敗回 -1；通訊失敗500 ms後重試。
AI 子集尚不產生 TCS 指令。`tools/examples_src/` 是範例來源，以 `node tools/gen_examples.cjs` 生成 XML。

---

## 指令格式（PROG JSON Schema）

權威定義在 [docs/prog_json_schema.md](docs/prog_json_schema.md)，改指令格式時先改它。

**直接指令（即時）：**
```json
{"cmd": "pwm",      "motor": 1, "duty": 50}
{"cmd": "speed",    "motor": 3, "rpm": 120}
{"cmd": "move_to",  "motor": 3, "deg": 9000}
{"cmd": "move_by",  "motor": 4, "deg": -4500}
{"cmd": "servo",    "ch": 1, "deg": 90}
{"cmd": "stop",     "motor": 3}
{"cmd": "zero",     "motor": 3}
```

**系統/調校指令**（見 `CommandProcessor.h` 的 router）：`ping`、`capabilities`、`read`、
`pid` / `apply_config`、`read_config`、`write_config`、`reset_config`、`set_wifi`、`set_name`、
`subscribe`（10Hz telemetry）、`chart_buffer_start` / `chart_buffer_stop`（50Hz 擷取）。

**PROG 程式（Blockly / AI 生成）：**
```json
{
  "mode": "PROG",
  "setup": [...],
  "loop":  [...]
}
```

**三處必須保持一致**：Blockly（`appBlock.js` / `appIr.js`）、AI relay（`ai-relay/prompts.py`、`ai-relay/schema.py`）、
`data/ai.html` 內嵌的 `SYSTEM_PROMPT`（由 `tools/sync_ai_prompt.py` 產生，勿手改）。
`if` 指令與感測器讀取格式尤其容易分歧。

---

## 關鍵設計約定

- **PWM 單位（`duty` 欄位）**：JSON 指令用 ±100 簽號制，正值前進，負值後退；`pwmSigned()` 內部再映射至 AFMotor 的 0–255 硬體訊號。
- **角度單位**：度（°），`TICKS_PER_DEGREE = 2.0`（輸出軸 360 PPR × 2X ÷ 360；PPR 已含減速比，不再乘 48）。程式中請用執行期 `ticksPerDegree()`，因減速比/編碼器參數可由 set.html 修改。
- **馬達速度**：RPM；Blockly 提供正向 60–250，AI 子集另允許 0 停止。底層 direct 指令保留帶符號浮點 RPM，PROG 以整數解析，兩者未硬性限制 60–250；詳見 schema 的 speed 一節。
- **PID 預設**：速度環 Kp=2.0, Ki=0.0, Kd=0.1；位置環 Kp=1.0, Ki=0.0, Kd=0.05；可由 set.html、motor_tuner 或 WebSocket API 調整。
- **舊格式相容**：`CommandTranslator` 自動轉換，新功能一律使用新格式。
- **硬體設定單一真相**：`include/config.h`（腳位/常數）和 `data/hw_config.json`（前端元資料）需同步。
- **機密**：不得 commit 金鑰；Azure 金鑰在 `ai-relay/.env`（relay）或使用者瀏覽器 localStorage（ai.html）。

---

## 重要檔案速查

### ESP-NOW 相撲比賽（獨立建置角色）

- 設計與實作差異：[docs/espnow_competition_sdd.md](docs/espnow_competition_sdd.md)；操作：[docs/competition_setup.md](docs/competition_setup.md)。
- `esp32dev_referee` 僅編譯 `src/referee_main.cpp`，檔案系統來自 `referee_data/`；repo 不附 WAV，不自動下載。音檔須由操作者確認使用許可後在本機提供，不可提交或隨映像轉散布。
- ESP32-S3-Zero（4 MB Flash）裁判使用 `esp32s3_zero_referee`，繼承裁判邏輯及檔案系統，S3 通用板型覆寫 4 MB、啟用原生 USB CDC，不啟用 PSRAM。不得將一般 ESP32 韌體燒入 S3；學生車仍用原 `esp32dev_competitor`。S3 修改需編譯／buildfs 此環境，實板燒錄前確認晶片、Flash 與 USB 埠。
- 裁判使用 AP＋STA；AP 名稱為 `<MAC末四碼>-<STA IPv4>`，STA 離線則顯示 `STA-offline`，可從 Wi-Fi 清單讀到 STA IP；AP 與 STA 都能進同一裁判頁。路由器帳密只放 Git 排除的 `include/referee_wifi.local.h`，格式見 `include/referee_wifi.example.h`。不可放在 `referee_data/`（會被靜態網頁服務公開）或 build_flags。裁判頻道跟隨 STA 路由器，斷線／換頻／同頻重連都使活躍本場中止，不自動恢復。
- 2026-11-03 使用者確認：學生車沿用原控制板、`main.cpp`、`WebServerHandler` 與既有 `data/`，`esp32dev_competitor` 只加入 `src/competition/Student.cpp` 管制。原頁面載入 `competition_client.js` 顯示裁判狀態；不得另外建立替代學生操控頁。
- 未選入比賽可使用原功能；準備至清場期間，原 `/ws` 指令由 jsonTask 排隊，手動指令驗證當階段 token；AUTO 僅執行鎖定快照。USB 動作、設定寫入與 hardwareTest 在管制中拒絕。HTTP mutation guard 與接管共用鎖，禁止繞過此機制。I2C 版維持獨立。
- `src/competition/Gate.h` 是輸出最後防線；撤權解除 HOLD、SysId、GPIO/PWM 與舵機脈波，退出長程式且不回中。管制持久化，重開機仍鎖定；正常由本場終局 RELEASE 清場返回教學。裁判故障可由學生原頁開放接管，成功配對新裁判後返回教學；不得以逾時或重開機自行解除。ESP-NOW v2 裁判與學生須一起更新。
- 同頻道搜尋／登記走 ESP-NOW：`PairingPolicy.h` 管理 60 秒接管窗口與先到先得，`PairingCrypto.h` 以 ECDH 推導金鑰、HMAC 確認持久化配對。搜尋回報不代表認證／READY。更換裁判必須在 `!lease.committed` 時由學生頁確認；先持久化鎖定再移除舊配對。NVS／peer 失敗保留鎖定；只在直譯器外層安全點完成配對與解除。不得清除學生程式、Wi-Fi 或 PID NVS。前端變更加跑 `node tests/check_student_competition.cjs`、`node tests/check_pairing_ui.cjs`。
- 配對工具 `tools/competition_pair.py` 只將金鑰寫板上 NVS；不得把配對金鑰或 `--show-credentials` 輸出存入 repo。
- 裁判 USB `competition_set_password` 僅兩場皆 IDLE 且無配對時接受 8–32 個可列印 ASCII 字元；只更新 NVS secret，回覆後重開機，使 HTTP 與 AP 一起使用新密碼。Settings.load 必須保留有效自訂短密碼，不可限定為隨機產生的 32 字元。實際密碼不可硬編碼或提交。
- 一塊裁判板管理 A／B 兩場：`referee_data/index.html` 驗證操作密碼後分流至各場裁判頁與中央音效頁。`referee_main.cpp` 每場獨立 engine／operator／名單／清場；無線序號與傳輸共用，成功送出後才輪換場地。`ArenaRoster.h` 限制兩場合計 4 車，收到 Release 確認前不可轉場。搜尋／配對僅兩場皆 IDLE 可用；網路或無線佇列故障停止兩場，單車故障只停止所屬場。一般 stop 只影響指定場；stop_all 是另行確認的全場緊急操作。
- 中央音效：`referee_data/audio.html`＋`central_audio.js` 直接向同一裁判板取狀態，不需 Python。音檔由本機忽略目錄打包 uploadfs；操作密碼只留 sessionStorage，不放 URL 或 localStorage。中央播放權與各場操作權分離，5 秒到期後等待各場明確手動接回，不得自動恢復本機播放；中央重連不重播舊事件，A／B 允許同時播放。相關修改加跑 `node tests/check_central_audio.cjs`、`node tests/check_referee_portal.cjs`。
- `ChannelSearch.h` 是競賽學生車的背景尋頻試作：裁判 Beacon 每 500ms、車每 900ms 輪詢 1–11 頻道、見公告停留 3 秒。手機連著 AP、STA 連線／未配對車有 STA 設定、有效 lease 或接管窗口時不跳頻。公告不能解鎖或授權；已配對車只跟隨原裁判。一般教學版不編入此功能。未管制學生 UI 隱藏狀態列，設定頁保留選用收合的無線換裁判入口。
- 裁判／音效多頁：各頁狀態 GET 不得重疊；中央 250ms 查狀態、1 秒續租，裁判約 3 秒續租。`heartbeat`／`audio_heartbeat`／`audio_release` 不進命令結果環；不要用 invoke 等待這些心跳結果。修改此流程加跑 `node tests/check_multi_referee.cjs`（Playwright＋Chrome，三個獨立頁面延遲測試）。
- 修改共用競賽核心後加跑 `bash tools/check_competition_core.sh`（Windows 可從 WSL 執行），它編譯真正的 Core.h／Protocol.h／ArenaRoster.h／ChannelSearch.h。改韌體需編譯兩個競賽角色並回歸既有兩角色；打包兩角色 `buildfs`。`tests/check_timer_referee.cjs` 以 Playwright＋Chrome 測試純計時及加入本場自動勾選；`tests/check_student_layout.cjs` 測試九個原學生頁排版。尚未量測的無線同步／停止時限不得宣稱已驗證。

| 需求 | 位置 |
|------|------|
| WiFi / 腳位 / PID 常數 | [include/config.h](include/config.h) |
| 指令解析邏輯 | [src/CommandProcessor.h](src/CommandProcessor.h) |
| 通訊通道抽象 | [src/CommChannel.h](src/CommChannel.h) |
| 指令格式（權威） | [docs/prog_json_schema.md](docs/prog_json_schema.md) |
| 直譯器架構（積木為何免編譯即跑） | [docs/直譯器架構.md](docs/直譯器架構.md) |
| 角度保持（M3/M4 伺服式 hold）作法 | [docs/角度保持.md](docs/角度保持.md) |
| 內建範例程式（含新增步驟） | [docs/範例程式.md](docs/範例程式.md) |
| Blockly 積木定義 | [data/appBlock.js](data/appBlock.js) |
| AI 提示詞 / 驗證 schema | [ai-relay/prompts.py](ai-relay/prompts.py)、[ai-relay/schema.py](ai-relay/schema.py) |
| 提示詞同步工具 | [tools/sync_ai_prompt.py](tools/sync_ai_prompt.py) |
| 5 階段重構計畫 | [docs/重新規畫計畫_2026-05-21.md](docs/重新規畫計畫_2026-05-21.md) |
| 收尾對齊清單 | [docs/收尾對齊清單.md](docs/收尾對齊清單.md) |
| 更新紀錄 | [docs/更新紀錄.md](docs/更新紀錄.md) |
| 硬體腳位圖 | [docs/腳位.md](docs/腳位.md) |
| 使用者操作說明 | [docs/操作說明書.md](docs/操作說明書.md) |
| 疑難排解 | [docs/卡住了怎麼辦.md](docs/卡住了怎麼辦.md) |

AMB82 直連（`src/Amb82Direct.h`、`Amb82Link.h`）：NVS `amb82`/`direct` 預設關，`set.html` 開啟後下次開機生效；UART2 RX32／TX26，解碼器 `VisionFrame.h` 必須與 i2cESP32 同名檔保持一致。開啟時 GPIO32／26 不可作一般腳位（`amb82_uart_conflict`），AMB82 積木不佔對上 I²C，從機版忽略主控轉送的 0x6A–0x6C。相關修改加跑 `wsl bash tools/check_amb82_direct.sh`。

TCS34725 擴充積木：`tcs34725_lux/cct/color/is_color/gain/time`；共用對下 I2C，與對上角色互斥。曝光設定每支程式重設為 1x/24ms，設定建議放 setup；色名為估算。能力旗標 `tcs34725_extended`。驗證另跑 `wsl bash tools/check_i2c_sensors.sh`。
