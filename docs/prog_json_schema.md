# PROG JSON Schema (v1)

> phone_blocky `mode:"PROG"` 程式片段的權威格式。AI relay 與 ai.html 都以此為準。

## Top-level

### TCS34725 顏色感測器（Blockly 專用，AI 子集尚不產生）

RGB 分量：`{"command":"tcs34725_rgb","channel":"r"}`，接受 r/g/b。以同一筆樣本的總光量 C 換算分量 × 255 / C，四捨五入並限制 0–255。C 為 0 回 0，準備中或讀取失敗回 -1。

擴充數值表達式：`{"command":"tcs34725_lux"}`（估算照度，整數 lux）、
`{"command":"tcs34725_cct"}`（估算色溫，整數 K）、
`{"command":"tcs34725_color"}`（0 未知／1 紅／2 黃／3 藍／4 綠，沿用 motorControl 參考色與 0.15 距離門檻）。
布林表達式：`{"command":"tcs34725_is_color","color":1}`，color 必須為整數 0–4；故障／準備中一律 false，不當成未知色。
辨色是未校正的近似判斷，非模組直接輸出的顏色名稱；不可靠時回未知。照度／色溫採 DN40 模型（GA=1），不是校準儀器讀值。

設定動作（選用，建議放 setup，並非必需初始化）：
`{"command":"tcs34725_gain","gain":4}`，只接受整數 1／4／16／60；
`{"command":"tcs34725_time","cycles":10}`，只接受整數 1／10／21／42／64／256，對應 2.4／24／50.4／100.8／153.6／614.4 ms。
設定變更會丟棄舊快取並非阻塞地等待新量測；重複設定相同值不重啟感測。每次執行新程式恢復 24 ms／1 倍預設，再執行設定積木；不寫 NVS。
原始值與計算值共用同一份快取。過曝時衍生數值回 -1；照度最低為 0，無法計算色溫（如黑暗／校正紅通道為 0）回 -1。
擴充能力以 `capabilities.tcs34725_extended:true` 判定，舊版僅 RGBC 韌體不能執行這些積木。

數值表達式：`{"command":"tcs34725_read","channel":"r"}`。
`channel` 必填，只能是 `r`、`g`、`b`、`c`（紅／綠／藍／總光量）。
回傳原始整數讀值，不是 0–255 的 RGB，也不是顏色名稱；24 ms 設定下滿刻度約 10240。

- 固定位址 0x29，SDA21／SCL22；預設 24 ms 積分、1 倍增益，首次使用自動初始化。
- 與 OLED 共用對下匯流排，不與對上主控／對外功能或同腳位 GPIO 混用。巢狀值、條件及副程式同樣檢查。
- 初始化和首次轉換期間回 -1；未連接、讀取失敗或資料逾時亦回 -1，並顯示錯誤。條件判斷應先排除 -1。
- 初始化採非阻塞等待；整組 RGBC 以一次 8-byte 交易讀取，依所選積分時間快取（預設 24 ms），避免相鄰讀值積木重複等待。
- 故障後間隔 500 ms 重試，不重啟共用匯流排，避免干擾 OLED；恢復後可繼續讀取。
- `capabilities` 新增 `tcs34725:true`。舊韌體不支援時，前端阻止傳送／存入含此積木的程式。

### 競賽角色的執行權限

`esp32dev_competitor` 沿用原韌體與 `/ws`，PROG JSON、角度與 PWM 單位維持本文件定義。未進入比賽時保留原有即時控制、Blockly 執行／存檔、USB、設定與 autorun。裁判準備本場後鎖定存檔快照，AUTO 只執行該快照；Blockly 執行、存檔、設定寫入、hardwareTest 與 USB 動作在管制中拒絕。一般教學／I2C 建置不受此限制。

原頁面的 `competition_client.js` 接收 `/ws` 每 100ms 推送的 `type:"competition_state"`，包含 managed、state、remaining_ms、generation、epoch、allowed 與短效 token。管制中的手動指令仍是原 `mode:"joy"` 或 `cmd:pwm/speed/move_to/move_by/servo/stop`，額外帶 `_competition:{token,generation,sequence}`。token 在學生板上固定 250ms 到期、綁定當階段；第一個合法手動指令取得本階段單一 WebSocket 操作者，其他連線只能讀取。頁面序號單調增加。讀取指令不能搭配其他 mode 或舊 command 欄位繞過權限。

`{"cmd":"competition_stop"}`（或 `POST /api/competition/stop`）停止本車並回報裁判故障；原 Blockly 空程式停止由共用前端轉成此指令。一般放開搖桿仍送零值。終局停止不代表解除管制；裁判清場發出 RELEASE、收到學生回覆後，原 UI 才回到教學。見 [比賽操作](competition_setup.md) 與 [SDD](espnow_competition_sdd.md)。

### OLED（Blockly 專用擴充；AI 子集尚不產生）

適用 SSD1306 I2C 128×32（0.91 吋）。固定 SDA=21 / SCL=22，首次使用自動初始化，不需要初始化積木。

```json
{"command":"oled_text","address":60,"row":0,"text":"Hello!"}
{"command":"oled_value","address":60,"row":1,"value":{"command":"arduinoUltrasonic","trigPin":"2","echoPin":"33"}}
{"command":"oled_clear","address":60}
```

- `address`：60（0x3C，預設）或 61（0x3D）。`row`：0–3（畫面第 1–4 行）。
- `text`：最多 21 個可列印 ASCII 字元；不支援中文。`value`：整數或既有數值表達式。
- 文字／數值會覆寫整行並立即更新；clear 清除整個畫面。相同內容不重複傳輸。
- 程式含 OLED 指令（包括容器與副程式）時，自動選擇對下主機模式；不能同時含對外功能宣告／讀寫，或把 21／22 作其他 GPIO 使用，否則回 `i2c_role_conflict`。存檔驗證與執行驗證相同。
- 從機版在主迴圈安全點停止對上橋接、清除待執行主控命令並停用其看門狗，才交出匯流排；執行不含 OLED 或 TCS34725 的新程式會恢復對上模式。停止程式維持目前角色。
- 角色不是額外的永久設定；重開機依韌體預設啟動，若啟用自動執行則依存檔程式切換。使用 OLED 前須移除上層主控接線，勿把兩個主機連在一起。
- `capabilities` 新增 `oled_ssd1306_128x32:true` 與 `i2c_role`（upstream/downstream/idle）。舊韌體沒有此能力時，前端阻止傳送／存入 OLED 程式。
- 未找到螢幕或初始化失敗時回 `oled_not_found`，該次執行不再重試；修正接線／位址後重新執行。

```json
{
  "mode": "PROG",
  "setup": [<cmd>, ...],
  "loop":  [<cmd>, ...]
}
```

- `mode` 必須為字串 `"PROG"`
- `setup` 與 `loop` 皆為陣列；可空但必須存在
- `setup` 只在程式載入時跑一次
- `loop` 內元素依序執行,跑完最後一個會回到第一個 (見 `CommandProcessor::executeLoopCommands`)
- 巢狀容器為 `if`（then/else）、`repeat`、`while`（do），可互相包，**最多 8 層**（韌體 `PROG_MAX_BLOCK_DEPTH`，前端 `MAX_BLOCK_DEPTH`）。超過時前端擋下、韌體回 `nesting_too_deep`。AI 子集目前不產生迴圈。
- 一次性動作全部放 `setup`，`loop: []`；`stop` 只停馬達，**不會終止 loop**。
- 新 Blockly 輸出扁平陣列；韌體仍接受舊 `{command:"arduino_setup"|"arduino_loop", body:[...]}` 包裝。
- 選用的 `procedures` 陣列放副程式定義（見下方「副程式」）；沒有副程式時 Blockly 不輸出這個鍵。

## 即時控制路由與單位

`processCommands()` 先判斷 mode，再進入各自的解析器。以下封裝不能只按欄位名稱互換：

| 來源／路由 | 例子 | 單位與相容性 |
|---|---|---|
| Blockly／AI PROG | `{mode:"PROG",setup:[],loop:[]}` | `type:"prog"` 不是支援的別名；不要用它代替 mode |
| 即時舵機 `executeDirectCommand` | `{cmd:"servo",ch:2,deg:90}` | 舵機角度為度，不乘 100；joy.html 的滑桿使用此格式 |
| 即時定位 `executeDirectCommand` | `{cmd:"move_to",motor:3,deg:9000}` | 馬達角度為度×100，與 PROG 相同 |
| 搖桿 `mode:"joy"` | `{mode:"joy",Button1:1,Action3:2,M3A:90}`（片段） | M3A/M4A 是度；`updateJoyPositionTarget` 乘 100。進入角度模式／按鈕由 OFF→ON 時會歸零，不能當作 direct move_to 的無狀態替代 |
| 搖桿 M3/M4 PWM | `{cmd:"pwm",motor:3,duty:-60}` 或 joy 封裝的 M3/M4 | ±100 百分比；Action3/4=1 且 Button1/2=1 時使用 joy 的值 |
| 硬體測試舵機 `handleHardwareTest` | `{mode:"hardwareTest",test:"servoTest",servo:2,angle:90}` | servo/angle 為既有欄位；此路由也接受 ch/deg，回應為 servoAck + servo/angle |
| 硬體測試馬達 `handleHardwareTest` | `{mode:"hardwareTest",type:"motorControl",motor:"M3",speed:-255}` | speed 為帶方向的原始 PWM ±255，不是 cmd:pwm 的 ±100；motor 是 M1..M4 字串 |
| 硬體測試輸出 `handleHardwareTest` | `{mode:"hardwareTest",test:"outputTest",pinMode:"digital"\|"pwm",gpio:2,value:1}` | 數位 0/1、PWM 0–255；腳位需在韌體 `isUserOutputPin()` 白名單內，否則回 `pin_not_allowed`。回應 `outputAck` |
| 硬體測試 I2C `handleHardwareTest` | `{mode:"hardwareTest",test:"i2cStatus"}` | 回應 `i2cStatus`；桌上模式韌體回 `supported:false`，從機韌體附 `stats`（rx/bad_cmd/not_ready/dropped/link_recoveries 等）|
| 舊直接舵機相容層 | `{command:"servo_control",servo:"2",angle:"90"}` | 由 CommandTranslator 轉成 cmd:servo/ch/deg；PROG 內由 parseCommandArray 接受 |

`data/joy.js` 提供搖桿元件，真正封裝／發送命令在 `data/joy.html`；硬體測試的 `sendCommand()` 會加入 `mode:"hardwareTest"`。`servo` 與 `ch` 不是所有路由都通用的同義欄位。

## 指令(cmd)

> **數值參數可用表達式（Blockly 延伸）**：`pwm.duty`、`servo.deg`、`move_to.deg`、`move_by.deg`、`speed.rpm`、`delay.ms`
> 除了整數常數，也可以是數值表達式物件（`variable_get`、`math_arithmetic`、感測器讀值…），韌體在**執行到該指令時**求值。
> 例：`{"cmd":"servo","ch":1,"deg":{"command":"math_arithmetic","operator":"MULTIPLY","left":{"command":"variable_get","variableName":"i"},"right":10}}`。
> 表達式結果由韌體夾限：duty ±100、servo 0–180、delay 負值視為 0；`move_to/move_by` 的表達式需自行 ×100（Blockly 會自動包一層 ×100）。
> Blockly 在插槽裡只放數字時仍輸出整數常數（並在前端檢查範圍），與舊格式相同。AI 子集只用常數。

每個指令是一個物件,以 `cmd` 字串選擇類型,其他鍵依類型而定。

### `pwm` — 馬達 PWM 直接驅動

```json
{ "cmd": "pwm", "motor": 1, "duty": 78 }
```

| 欄位    | 型別 | 範圍       | 說明                |
|--------|------|-----------|---------------------|
| motor  | int  | 1..4      | 馬達編號            |
| duty   | int  | -100..100 | 帶正負號 PWM 百分比 |

- `duty > 0` 正轉、`duty < 0` 反轉、`duty == 0` 視為停止
- M1/M2 無編碼器,M3/M4 有 — `pwm` 對四顆都可用

### `stop` — 停止馬達

```json
{ "cmd": "stop", "motor": 1 }
```
```json
{ "cmd": "stop" }
```

| 欄位    | 型別 | 範圍   | 說明                          |
|--------|------|--------|-------------------------------|
| motor  | int  | 0..4   | 馬達編號;0 或省略 = 停全部     |

### `move_to` / `move_by` — 角度定位（含到位後保持）

```json
{ "cmd": "move_to", "motor": 3, "deg": 9000 }
{ "cmd": "move_by", "motor": 4, "deg": -4500 }
```

| 欄位    | 型別 | 範圍   | 說明                                        |
|--------|------|--------|---------------------------------------------|
| motor  | int  | 3..4   | **僅 M3/M4 有編碼器**,直接指令回 `no_encoder`，PROG 於解析時拒絕    |
| deg    | int  | —      | 角度 × 100（固定小數點整數）,韌體除以 100 還原 |

- `move_to` 為絕對角度（相對零點）；`move_by` 為相對位移：馬達正在定位或保持時以**上一次的目標**為基準（連續分度不累積誤差），否則以目前位置為基準
- **到位後會主動保持角度**：閉迴路持續修正,被外力推動也會夾回目標（與 joy.html 角度模式同一機制 `POSITION_PHASE_HOLD`）
- 保持力道/死區由 `holdSettleDeg` / `holdKi` / `holdMaxDuty` 決定（可在 set.html 調整）
- **解除保持**：對該馬達下 `stop`（或 `pwm` / `speed` 切換模式）
- 不阻塞 loop：指令送出後立即排程,馬達在背景行進與保持,loop 接續執行下一條

### `speed` — 閉迴路轉速（RPM）

```json
{ "cmd": "speed", "motor": 3, "rpm": 120 }
```

| 欄位    | 型別 | 範圍     | 說明                              |
|--------|------|----------|-----------------------------------|
| motor  | int  | 3..4     | 僅 M3/M4 有編碼器                  |
| rpm    | number | 依入口，見下方 | 目標轉速；0 視為停止 |

速度範圍依入口區分（保留既有韌體能力）：

- Blockly 的 `motor_speed` 欄位提供正向整數 60..250 RPM；停止使用 stop 積木。
- AI 頁面與 relay 子集接受整數 60..250 或 0；不生成負 RPM。
- 底層直接 `cmd:"speed"` 接受帶正負號的浮點 RPM，沒有硬編碼的 60..250 範圍檢查；絕對值小於 0.01 視為停止。
- 韌體 PROG 的 `cmd:"speed"` 以整數解析，保留負值與範圍外值的既有相容性；0 停止。不要把直接指令支援的小數精度套用到 PROG。
- 「可接受的指令值」不代表馬達一定能達到該速度；實際可用範圍由馬達、供電與調校決定，待實機驗證。本輪不新增韌體限速或擴充 UI／AI 可選範圍。

### `zero` — 重設角度零點

```json
{ "cmd": "zero", "motor": 3 }
```

| 欄位    | 型別 | 範圍   | 說明                          |
|--------|------|--------|-------------------------------|
| motor  | int  | 3..4   | 把目前位置設為 0°（清編碼器）  |

### `servo` — 舵機角度

```json
{ "cmd": "servo", "ch": 1, "deg": 90 }
```

| 欄位    | 型別 | 範圍   | 說明           |
|--------|------|--------|----------------|
| ch     | int  | 1..2   | 舵機通道       |
| deg    | int  | 0..180 | 目標角度       |

### `delay` — 等待

```json
{ "cmd": "delay", "ms": 1000 }
```

| 欄位    | 型別 | 範圍       | 說明           |
|--------|------|-----------|----------------|
| ms     | int  | 0..10000  | 等待毫秒數     |

- 在 `loop` 內使用 `delay` 會讓該次 loop iteration 阻塞指定時間
- `setup` 中的 `delay` 會阻塞啟動

### 感測器讀值 — `arduinoUltrasonic`

```json
{ "command": "arduinoUltrasonic", "trigPin": "2", "echoPin": "33" }
```

| 欄位 | 型別 | 範圍 | 說明 |
|------|------|------|------|
| trigPin | string \| int | 0..39 | Trig GPIO |
| echoPin | string \| int | 0..39 | Echo GPIO |

- **value-producing**:只能放在 `if.condition.left` 或 `.right`,不能單獨出現在 setup/loop
- 韌體回 -1 表示 timeout (沒回波)
- **使用 Blockly 既有形狀** (`command:` key + 字串腳位),AI 端與 Blockly 端共用同一個 parser

### 感測器讀值 — 其餘輸入

```json
{ "command": "legoButton",  "pin": "4" }
{ "command": "digitalRead", "pin": "15" }
{ "command": "analogRead",  "pin": "32" }
{ "command": "encoderRead", "motor": 3, "read": "deg" }
```

| 指令 | 回傳 | 說明 |
|------|------|------|
| `legoButton` | 0 / 1 | INPUT_PULLUP 原始值，按下是 0 還是 1 由接線決定 |
| `digitalRead` | 0 / 1 | INPUT（無上拉） |
| `analogRead` | 0..4095 | ADC 原始值 |
| `encoderRead` | int | `read`：`deg` 角度（度，取整；相對 `zero` 的零點）／`ticks` 原始計數／`rpm` 量測轉速。**只有 M3/M4**，其他馬達回 0 |

- 這些都是 **value-producing**：放在 `if.condition` 的左右、迴圈次數，或任何數值插槽裡
- `encoderRead` 是 Blockly 專用（AI 子集不產生它），韌體端由 `readSensorValue()` 處理

### `if` — 條件分支 (沿用 Blockly 形狀)

```json
{
  "command": "if",
  "condition": {
    "command": "logic_compare",
    "operator": "LT",
    "left":  { "command": "arduinoUltrasonic", "trigPin": "2", "echoPin": "33" },
    "right": 20
  },
  "then": [{ "cmd": "stop", "motor": 1 }],
  "else": [{ "cmd": "pwm",  "motor": 1, "duty": 60 }]
}
```

| 欄位 | 型別 | 說明 |
|------|------|------|
| condition.operator | string | `LT` `GT` `EQ` `NEQ` `LTE` `GTE` (Blockly 字串代號) |
| condition.left  | object \| int | 感測器讀值物件或整數常數 |
| condition.right | object \| int | 同上 |
| then | array | 條件成立時依序執行 |
| else | array | 條件不成立時執行,可省略 = 空陣列 |

- **動作指令用 `cmd:`、if/感測器用 `command:`** — 兩種 key 在同一個程式裡可混用,parser 會自動分辨
- 每次輪到這個 `if` 指令時重新讀 sensor、重新判斷；不是所有 if 在每個 tick 同時執行
- `then` / `else` 內可再放 `if` / `repeat` / `while`，與迴圈合計最多 8 層
- 韌體執行單一 `if` 整支跑完 (同步) 才會回到 loop 排程

### `repeat` — 重複 N 次（Blockly 延伸，AI 不產生）

```json
{ "command": "repeat", "times": { "command": "math_number", "number": 3 },
  "do": [ { "cmd": "servo", "ch": 1, "deg": 30 }, { "cmd": "delay", "ms": 500 } ] }
```

| 欄位 | 型別 | 說明 |
|------|------|------|
| times | object \| int | 數值表達式（常數、變數、感測器、算式）；**進入迴圈時求值一次**，≤0 不執行 |
| do | array | 迴圈本體，必填（可空） |

### 副程式 — `procedures` 與 `call`（Blockly 延伸，AI 不產生）

```json
{
  "mode": "PROG",
  "setup": [],
  "loop": [ { "command": "call", "name": "夾爪", "args": [30] },
            { "command": "call", "name": "夾爪", "args": [150] } ],
  "procedures": [
    { "name": "夾爪", "params": ["vdeg"],
      "body": [ { "cmd": "servo", "ch": 1, "deg": { "command": "variable_get", "variableName": "vdeg" } },
                { "cmd": "delay", "ms": 500 } ] }
  ]
}
```

| 欄位 | 說明 |
|------|------|
| procedures[].name | 副程式名稱，不可重複（`duplicate_procedure`） |
| procedures[].params | 參數 = 全域變數名（Blockly 送變數**名稱**，與本體內「取得變數」一致）；可省略 = 無參數 |
| procedures[].body | 指令陣列，可含 if／迴圈／呼叫其他副程式 |
| call.name | 要呼叫的副程式；不存在回 `unknown_procedure` |
| call.args | 數值表達式陣列，個數必須等於 params 個數 |

- 呼叫時**先算出全部參數值再寫入**參數變數，然後同步執行 body（同 if／迴圈）。參數是全域變數，副程式結束後仍保留最後的值。
- 副程式可以呼叫其他副程式（不論定義先後），但**不可直接或間接呼叫自己**（`recursive_procedure`）：遞迴會把韌體堆疊用光。
- 每次呼叫算一層巢狀，與 if／迴圈合計（展開所有呼叫後）最多 8 層，超過回 `nesting_too_deep`。
- 不支援回傳值；Blockly 的「有回傳值副程式」會在前端被擋下。

### `while` — 當／直到重複（Blockly 延伸，AI 不產生）

```json
{ "command": "while", "mode": "WHILE",
  "condition": { "command": "logic_compare", "operator": "GT",
                 "left": { "command": "arduinoUltrasonic", "trigPin": "2", "echoPin": "33" }, "right": 20 },
  "do": [ { "cmd": "pwm", "motor": 1, "duty": 60 }, { "cmd": "delay", "ms": 50 } ] }
```

| 欄位 | 型別 | 說明 |
|------|------|------|
| mode | string | `WHILE`：條件成立就繼續；`UNTIL`：條件成立就停止。省略視為 `WHILE` |
| condition | object \| int | 條件表達式，**每圈開頭重新求值** |
| do | array | 迴圈本體，必填（可空） |

迴圈執行規則（`CommandProcessor` 的 `CMD_REPEAT` / `CMD_WHILE`）：

- 同步執行：迴圈與其本體整段跑完才回到頂層 loop 排程，與 `if` 相同。本體內指令連續執行，與頂層 loop 相同（頂層 loop 每 10 ms 整圈跑一次）；需要間隔請放 `delay`。
- 每圈結束呼叫 `programYield()`：讓出 CPU、約每 10 ms 跑一次角度／速度控制（M3/M4 保持照常），I2C 從機模式下同時落地主機命令。空迴圈不會卡死板子。
- 新 PROG 到達（含按「停止」送出的空程式）時，各層迴圈立即跳出，與 `delay` 相同。
- 條件永遠成立的 `while` 不會自行結束，迴圈後面的指令也不會執行；要持續判斷但仍能往下跑，請改用頂層 loop + if。

### `digitalWrite` / `analogWrite` — GPIO (進階,AI 預設不產生)

```json
{ "cmd": "digitalWrite", "pin": 2, "state": "HIGH" }
{ "cmd": "analogWrite",  "pin": 26, "value": 128 }
```

> AI 支援 `pwm`、`stop`、`servo`、`delay`、`speed`、`move_to`、`move_by`、`zero` 與 `if`；不產生 GPIO 寫入。一般 analogWrite 限 GPIO 0/2/4/15/18/21/22/26/32/33，使用 timer 0 的 ch 0/1/8/9，避開馬達 timer 1/2 與舵機 timer 3。

## 範例:讓 M1 前進 2 秒後停止（只執行一次）

```json
{
  "mode": "PROG",
  "setup": [
    { "cmd": "pwm", "motor": 1, "duty": 60 },
    { "cmd": "delay", "ms": 2000 },
    { "cmd": "stop", "motor": 1 }
  ],
  "loop": []
}
```

## 範例:夾爪開關循環

```json
{
  "mode": "PROG",
  "setup": [
    { "cmd": "servo", "ch": 1, "deg": 47 }
  ],
  "loop": [
    { "cmd": "servo", "ch": 1, "deg": 138 },
    { "cmd": "delay", "ms": 1500 },
    { "cmd": "servo", "ch": 1, "deg": 47 },
    { "cmd": "delay", "ms": 1500 }
  ]
}
```

## 持久化儲存 (NVS,Blockly 與 AI 共用)

韌體用 [src/ProgramStore.h](../src/ProgramStore.h) 把目前的程式存到 ESP32 NVS,
不論是從 Blockly 還是 ai.html 存的,都是同一份資料。NVS 不受
`pio run --target uploadfs` 影響；LittleFS 僅用來存放網頁檔案。

### NVS 配置

程式存在**專用 NVS 分割區 `prog`**（`partitions.csv`，128 KB，位於 flash 末端原本未使用的空間）。
預設 NVS 只有 20 KB、單筆上限約 8 KB，Blockly XML 約 30 個積木就放不下，所以另開分割區。
- 若燒錄時沒有更新分割表（找不到 `prog`），自動退回預設 NVS，功能照舊但容量小。
- 第一次使用時會把預設 NVS 裡的舊存檔（含 autorun 設定）搬到 `prog`，並清掉舊位置。
- 存檔上限：JSON + XML 合計 **32 KB**（約 140 個動作積木）；前端存檔前先檢查，韌體也會擋（`program_too_large`）。
  上限來自讀回時 XML 與回應字串要同時放在 heap，不是 NVS 容量。

| NVS key（namespace `program`） | 用途 |
|------|------|
| `program/json` | PROG JSON,ESP32 執行用 (autorun 讀這個) |
| `program/xml` | Blockly workspace XML,**只有從 Blockly 存才有** |
| `program/meta` | `{source: "blockly"|"ai", has_xml: bool}` |
| `program/autorun` | 是否開機自動執行 |

> 韌體首次啟動時，若偵測到舊版 LittleFS 的 `/program.*` 檔案，會自動搬移到 NVS。

### HTTP API

| Method | Path | Body | 回傳 |
|--------|------|------|------|
| `GET` | `/api/program` | — | `{ok, has_program, json, xml, meta, autorun}`（存的 JSON 損毀時 `json:null, json_parse_error`） |
| `POST` | `/api/program` | `{json, xml?, source}` | `{ok, source, has_xml}`；失敗 `{ok:false, error:<代碼>}` |
| `DELETE` | `/api/program` | — | `{ok}` |
| `GET` | `/api/program/autorun` | — | `{ok, on}` |
| `POST` | `/api/program/autorun` | `{on: bool}` | `{ok, on}` |

POST `/api/program` 的 body 範例:

```json
{
  "json": { "mode": "PROG", "setup": [], "loop": [...] },
  "xml":  "<xml>...</xml>",
  "source": "blockly"
}
```

- `json.mode` 必須是 `"PROG"`，setup/loop 必須是陣列，且通過韌體解析與 16KB JSON 容量檢查，否則回 400；檢查不執行任何指令
- `xml` 是 optional,ai.html 不會附,Blockly 會附
- `source` 是字串標籤,顯示「這份檔是誰存的」
- 錯誤代碼：`bad_json`、`missing_json`、`mode_must_be_prog`、`program_too_large`（請求 > 64 KB 時 413）、
  `nvs_write_failed`、`program_persistence_verification_failed`，以及 PROG 解析錯誤（`nesting_too_deep` 等）
- 請求與回應的解析／組裝在 [src/ProgramPayload.h](../src/ProgramPayload.h)：POST 以 zero-copy 解析（容量依節點數估算），
  GET 直接把存好的 JSON／XML 文字組成回應，不經固定大小的 JsonDocument
- Blockly 存的 XML 不含積木 ID（`workspaceToDom(ws, true)`），約小 20%；變數 ID 保留，與 JSON 一致

### 開機 autorun 行為

`main.cpp` 在 WiFi 模式啟動完後呼叫 `webServerHandler.runAutorunProgramIfEnabled()`:

```cpp
if (ProgramStore::isAutorun() && ProgramStore::exists()) {
    cmdProcessor.processCommands(ProgramStore::loadJson());
}
```

目前 `main.cpp` 啟動 WiFi/Web 後呼叫 autorun，沒有 PS4 任務／模式分支。舊 LittleFS 遷移只搬 JSON/XML/來源標籤，autorun 須透過目前 API 明確設定。

## AI 子集驗證（relay 與 ai.html）

1. `mode == "PROG"`，`setup` / `loop` 必須存在且為陣列。
2. 動作用 `cmd`，條件／讀值用 `command`；同一物件不得同時帶兩者。
3. 動作支援 `pwm`、`stop`、`servo`、`delay`、`speed`、`move_to`、`move_by`、`zero`。範圍如前表；定位 deg 限 signed 32-bit 整數。
4. `if.condition` 必須是 `logic_compare`；左右為整數、`arduinoUltrasonic` 或 `legoButton`。`then` 必填，`else` 可省略。
5. `{ "command":"legoButton", "pin":"4" }` 讀取 INPUT_PULLUP 的原始 0/1，按下的值由接線決定。超音波無回波為 999（當成很遠；2026-10-13 前為 -1）。
6. 腳位接受 0..39 整數或只含 ASCII 數字的字串；這是格式範圍，不代表每個 GPIO 都可接外設，接線依 [腳位.md](腳位.md)。拒絕 `2junk`、空字串與布林值。
7. 指令總數含 then/else，前端最多 64；relay 預設 64（環境變數 MAX_COMMANDS 可調整，配合前端時應維持 64）。
8. 其餘多餘鍵忽略。布林與數字字串不可冒充動作的整數欄位。

AI 子集不是整個 Blockly 語言。Blockly 比較的數字積木會輸出 `{command:"math_number",number:20}`，韌體可求值；AI 直接輸出常數 `20`。兩者在韌體中等價，但 Blockly 延伸程式不必通過 AI 子集驗證。

## Blockly 延伸與必要舊格式

韌體另接受以下 `command` 形狀，供 Blockly 使用：

| 指令／表達式 | 欄位與行為 |
|---|---|
| `pinMode` | pin、mode（INPUT／OUTPUT／INPUT_PULLUP） |
| `digitalWrite` / `analogWrite` | pin + state（HIGH／LOW）或 value（0..255） |
| `delay`（舊） | delayTime；新 Blockly 輸出 cmd:delay/ms |
| `motor_control`（舊） | motor、direction（F/B/R）、speed（0..255）；（Blockly 舊「馬達」積木已刪除，此格式僅供舊 JSON 相容） |
| `servo_control`（舊） | servo、angle；新格式為 cmd:servo/ch/deg |
| `serial_println` / `message_print` | content 數值表達式；分別輸出序列／網頁訊息 |
| `plot_print` | series、unit、value 數值表達式 |
| `variable_declare` / `variable_set` / `math_change` | variableName；後兩者帶 value |
| `math_number` / `variable_get` | number / variableName |
| `math_arithmetic` | operator（ADD/MINUS/MULTIPLY/DIVIDE/MODULO）、left、right；整數運算，除以 0 得 0，餘數正負號跟左邊 |
| `math_abs` | value；絕對值 |
| `math_random` | from、to；含兩端的隨機整數（from > to 自動對調），每次求值重抽 |
| `math_constrain` | value、low、high；夾在 low–high 之間（low > high 自動對調） |
| `math_map` | value、fromLow、fromHigh、toLow、toHigh；同 Arduino `map()` 的整數線性換算，不夾限；原範圍寬度為 0 時回傳 toLow |
| `logic_boolean` / `logic_negate` | value 布林 / content 表達式 |
| `logic_operation` | operator（AND／OR）、left、right；短路求值（AND 左邊不成立、OR 左邊成立就不讀右邊） |
| `logic_compare` | operator、left、right；可巢狀數值表達式 |
| `digitalRead` / `analogRead` / `legoButton` | pin |
| `arduinoUltrasonic` / `arduino_millis` | trigPin、echoPin / 無參數 |

韌體保留舊數字字串與預設值相容性，並非完整的 AI 嚴格驗證器。未知動作、非法馬達／舵機 ID、缺欄位的迴圈會拒絕整份 PROG（`unsupported_or_invalid_program_command`）；巢狀超過 8 層回 `nesting_too_deep`；副程式錯誤回 `unknown_procedure` / `recursive_procedure` / `duplicate_procedure`；以上都不取代正在執行的程式。JSON 解析深度由 `platformio.ini` 的 `ARDUINOJSON_DEFAULT_NESTING_LIMIT=32` 放寬（預設 10 只夠 3 層積木）。缺 setup/loop 陣列回 `invalid_program_arrays`。若需要停止舊程式，送出完整空 PROG。

setup、if 分支與 repeat／while 迴圈同步執行；delay 與每圈迴圈都經 `programYield()` 讓出並更新控制。新 PROG 到達時跳出等待、迴圈與剩餘分支／setup，下一安全點套用新程式。這不等於即時硬體急停，實際延遲仍需實機驗證。

照度／色溫公式參考 [ams DN40](https://www.mouser.com/pdfDocs/ColorSensors_AN000166_1-00-2.pdf)，GA=1，未做光學校正。

## AMB82 色彩追蹤

模式切換是敘述積木 `{"command":"amb82_set_mode","mode":"color"}`，其餘合法值為 `apriltag` 與 `objects`。需能力 `amb82_mode_switch` 與雙向 UART：I²C 版經主控轉送；開啟 AMB82 直連（能力 `amb82_direct`）時由本板 GPIO26 直接送出，同一模式每秒最多重送一次。支援物件模式的相機在 RAM 切換辨識，開機預設由相機手動儲存。指令非同步，同一輪尚未送出的多個要求以最後一個為準。建議放在 setup 或流程轉場，取得新模式觀測後再使用讀值。

物件積木輸出 `{"command":"amb82_vision","field":"objFound","classId":39}`，需 `amb82_objects` 能力。classId 為 COCO 0–79 或 -1（全部）。每個 NPU 結果最多傳信心最高的七項。objFresh 不受類別篩選；objCount 是符合的數量。objFound 為 0／1；objClass、objScore（%）、objX、objY（畫面中心位置 0–100%，右、下為正）回傳符合類別且信心最高的一項。未找到、不同模式或逾時 350 ms 時，class/X/Y 回 -1，其餘回 0。新鮮但無目標時 objFresh 仍為 1。主控遙測為 `data.amb82.objects.{fresh,items}`。

AprilTag 積木共用 `amb82_vision` 指令，需 `amb82_apriltag` 能力。欄位 `tagFresh`、`tagFound`、`tagPoseValid` 為 1／0。`tagId` 回傳第一個標籤 ID（0 也是有效 ID），未找到或 700 ms 未更新回 -1（AprilTag 辨識較慢，門檻比色標與物件的 350 ms 長）。平移 `tagXmm/tagYmm/tagZmm` 單位 mm，旋轉 `tagRoll10/tagPitch10/tagYaw10` 單位 0.1°，姿態無效時皆回 0。主控遙測對應 `data.amb82.aprilTag`。

數值表達式 `{"command":"amb82_vision","field":"found"}` 讀取最近的色標觀測：I2C 版來自主控轉送；開啟 AMB82 直連時來自本板 UART2（RX GPIO32），桌上版也可使用。直連時 `capabilities` 另回 `amb82_direct:true`、`amb82_rx_pin`、`amb82_tx_pin`，且程式不得使用這兩支腳（錯誤 `amb82_uart_conflict`）。
`found` 為 1 或 0，`bearing10` 為水平角（0.1°，右正），`distanceMm` 為由目標寬度估算的毫米。
視覺板回報未找到，或本板 350 ms 未收到更新時，依序回傳 0、0、-1。
使用範例「觀察 AMB82 色標」可在繪圖頁看到三個數值。經主控轉送時與 OLED／TCS34725 共用的對下角色互斥；直連時不互斥。

## Blockly 通用通訊錄

載入「對外 I2C」的「Blockly 通用通訊錄」後執行。主控網頁的自主腳本編輯器會依板位址列出三項功能。將「設定顯示值」設成 42，再等待「顯示值已更新」，最後檢查「目前顯示值」等於 42。每次示範請選擇與目前值不同的數字。命令寫入回條表示副板已接收設定，事件由執行程式在更新後發出。

`functions` 每筆保留本板功能槽 `idx`、`analog` 和 `readable`。通訊錄增加 `id`（同板唯一，1–255）、`name`（最多 24 個 UTF-8 位元組）、`role`（1 查詢、2 命令、3 事件）與 `unit`（0 無、1 mm、2 cm、3 度、4 ms、5 %、6 次）。本板槽位自 0 連續編號，上限 16 個。主控用板位址與固定 ID 綁定步驟。調整本板槽位時也要調整程式內引用該槽的積木。若改變功能用途，請給它新的固定 ID。舊版宣告維持原有格式與槽位綁定。

查詢由本板更新，命令由主控寫入最新設定值。執行 `{"command":"blockly_emit_event","idx":2}` 會讓指定事件的 16 位元計數加一並自然回捲。主控在任務開始前取得事件計數基準，後續每個等待步驟消耗一次事件。因此命令和等待步驟之間收到的事件也能計入。

I²C 功能表 0x64 的型態位元 0、1 分別代表類比與可回讀，位元 2–3 是分類，位元 4–7 是單位。遇到通訊錄項目，主控依序送 `[0x6D, idx, page]` 讀第 0、1 頁。回應為 `[gen, idx, page, type, id, 12 bytes of name]`，UTF-8 名稱補零至 24 bytes 後才分頁。數值仍走 0x66／0x67。對通訊錄命令寫入時在 0x65 的旗標及兩位元組序號後加上 `id,type`，副板於入列及套用時核對綁定。舊版功能沿用原封包。
