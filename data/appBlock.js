/********************************************
 * (1) 定義積木 (block definitions)
 ********************************************/

// Arduino 設定區塊
for (const [type, label] of [['match_auto','當自主開始'], ['match_manual','遙控期間重複執行']]) {
  Blockly.Blocks[type] = {init() {
    this.appendDummyInput().appendField(label);
    this.appendStatementInput('DO');
    this.setColour(25);
  }};
}
Blockly.Blocks.match_ps4_button = {init() {
  this.appendDummyInput().appendField('PS4 按住').appendField(new Blockly.FieldDropdown(
    ['↑','↓','←','→','△','×','□','○','L1','R1'].map((name,i)=>[name,String(i)])), 'KEY');
  this.setOutput(true,'Boolean'); this.setColour(25);
  this.setTooltip('三板正式賽的遙控階段有效。放在「遙控期間重複執行」判斷配件動作。');
}};
Blockly.Blocks.match_drive = {init() {
  this.appendDummyInput().appendField('自主底盤 ‰');
  for (const [key,label] of [['f','前進'],['l','左移'],['w','逆時針']]) {
    this.appendDummyInput().appendField(label).appendField(new Blockly.FieldNumber(0,-1000,1000,1),key);
  }
  this.setPreviousStatement(true); this.setNextStatement(true); this.setColour(25);
}};
Blockly.Blocks['arduino_setup'] = {
  init: function () {
    this.appendDummyInput().appendField("setup");
    this.appendStatementInput("SETUP_BODY").setCheck(null);
    this.setNextStatement(true, null);
    this.setColour(20);
    this.setTooltip("Arduino setup function");
    this.setHelpUrl("");
  }
};

// 自訂 Arduino loop 積木定義
Blockly.Blocks['arduino_loop'] = {
  init: function () {
    this.appendDummyInput().appendField("loop");
    this.appendStatementInput("LOOP_BODY").setCheck(null);
    this.setPreviousStatement(true, null);
    this.setColour(20);
    this.setTooltip("Arduino loop function");
    this.setHelpUrl("");
  }
};

Blockly.Blocks['arduino_pinMode'] = {
  init: function () {
    this.appendDummyInput()
      .appendField("設定腳位")
      .appendField(new Blockly.FieldTextInput("15"), "PIN")
      .appendField("模式")
      .appendField(new Blockly.FieldDropdown([
        ["INPUT", "INPUT"],
        ["INPUT_PULLUP（內建上拉）", "INPUT_PULLUP"],
        ["OUTPUT", "OUTPUT"]
      ]), "MODE");
    this.setPreviousStatement(true, null);
    this.setNextStatement(true, null);
    this.setColour(120);
    this.setTooltip("設定腳位模式。開關一端接腳位、一端接 GND 時選 INPUT_PULLUP：沒按讀到 1，按下讀到 0。");
    this.setHelpUrl("");
  }
};

Blockly.Blocks['arduino_digitalWrite'] = {
  init: function () {
    this.appendDummyInput()
      .appendField("數位寫入腳位")
      .appendField(new Blockly.FieldTextInput("2"), "PIN")
      .appendField("值")
      .appendField(new Blockly.FieldDropdown([
        ["HIGH", "HIGH"],
        ["LOW", "LOW"]
      ]), "VALUE");
    this.setPreviousStatement(true, null);
    this.setNextStatement(true, null);
    this.setColour(120);
    this.setTooltip("將指定腳位寫入 HIGH 或 LOW");
    this.setHelpUrl("");
  }
};

Blockly.Blocks['arduino_digitalRead'] = {
  init: function () {
    this.appendDummyInput()
      .appendField("數位讀取腳位")
      .appendField(new Blockly.FieldTextInput("15"), "PIN");
    this.setOutput(true, null);
    this.setColour(120);
    this.setTooltip("讀取指定腳位的數位值；預設 GPIO15，避開 M3/M4 編碼器腳位");
    this.setHelpUrl("");
  }
};

Blockly.Blocks['arduino_analogWrite'] = {
  init: function () {
    this.appendDummyInput()
      .appendField("類比寫入腳位")
      .appendField(new Blockly.FieldTextInput("26"), "PIN")
      .appendField("值")
      .appendField(new Blockly.FieldTextInput("128"), "VALUE");
    this.setPreviousStatement(true, null);
    this.setNextStatement(true, null);
    this.setColour(65);
    this.setTooltip("對指定腳位輸出類比值 (0-255)");
    this.setHelpUrl("");
  }
};

Blockly.Blocks['arduino_analogRead'] = {
  init: function () {
    this.appendDummyInput()
      .appendField("類比讀取腳位")
      .appendField(new Blockly.FieldTextInput("32"), "PIN");
    this.setOutput(true, null);
    this.setColour(65);
    this.setTooltip("讀取指定腳位的類比值；預設 GPIO32，避開 M3/M4 編碼器腳位");
    this.setHelpUrl("");
  }
};
Blockly.Blocks['lego_button'] = {
  init: function () {
    this.appendDummyInput()
      .appendField("Lego按鈕")
      .appendField(new Blockly.FieldTextInput("4"), "PIN")
      .appendField("腳位");
    this.setOutput(true, null);
    this.setColour(120);
    this.setTooltip("按鈕輸入");
    this.setHelpUrl("");
  }
};

// 具名的感測器積木：紅外線（數位 / 類比）。
//
// 為什麼不要學生直接用「數位讀取腳位 15」：那是通用的 GPIO 積木，名字裡沒有任何
// 關於「這在量什麼」的資訊，放進感測器分類也還是看起來像 Arduino 的東西。接在板子上
// 的就是紅外線模組（硬體檢測頁的 GPIO15 / GPIO32 兩項測的也是它），所以直接給它
// 一個講得出名字的積木。產生的 JSON 與 digitalRead / analogRead 完全相同，韌體不必改。
Blockly.Blocks['ir_digital'] = {
  init: function () {
    this.appendDummyInput()
      .appendField("紅外線感測器(數位) 腳位")
      .appendField(new Blockly.FieldTextInput("15"), "PIN");
    this.setOutput(true, null);
    this.setColour(65);
    this.setTooltip("回 0 或 1（有沒有偵測到）。哪一個代表「偵測到」依模組而定，" +
                    "可先用硬體檢測頁的『數位讀值』看一次。");
    this.setHelpUrl("");
  }
};

Blockly.Blocks['ir_analog'] = {
  init: function () {
    this.appendDummyInput()
      .appendField("紅外線感測器(類比) 腳位")
      .appendField(new Blockly.FieldTextInput("32"), "PIN");
    this.setOutput(true, "Number");
    this.setColour(65);
    this.setTooltip("回 0–4095 的 ADC 值，可判斷遠近。越近是越大還是越小依模組而定，" +
                    "可先用硬體檢測頁的『類比讀值』看一次。");
    this.setHelpUrl("");
  }
};

// 編碼器讀值：M3/M4 才有（A=35/B=34、A=36/B=39）。
// 在此之前，學生可以用 move_to 把馬達轉到某個角度，卻沒有任何積木能「讀回」
// 目前角度來做判斷 —— 撞到東西停住、或被外力推走都看不出來。
Blockly.Blocks['encoder_read'] = {
  init: function () {
    this.appendDummyInput()
      .appendField("馬達")
      .appendField(new Blockly.FieldDropdown([
        ["3", "3"], ["4", "4"]
      ]), "MOTOR")
      .appendField("編碼器")
      .appendField(new Blockly.FieldDropdown([
        ["角度 (°)", "deg"],
        ["計數 (ticks)", "ticks"],
        ["轉速 (RPM)", "rpm"]
      ]), "READ");
    this.setOutput(true, "Number");
    this.setColour(180);
    this.setTooltip("讀取 M3/M4 編碼器：角度（度，整數）、原始計數、或量測轉速。" +
                    "角度是相對「設目前位置為 0°」的那個零點。");
    this.setHelpUrl("");
  }
};

Blockly.Blocks['arduino_ultrasonic'] = {
  init: function () {
    this.appendDummyInput()
      .appendField("超音波感測器")
      .appendField(new Blockly.FieldTextInput("2"), "TRIG")
      .appendField("Trig")
      .appendField(new Blockly.FieldTextInput("33"), "ECHO")
      .appendField("Echo");
    this.setOutput(true, null);
    this.setColour(65);
    this.setTooltip("超音波感測器；預設 Trig=GPIO2、Echo=GPIO33，避開 M3/M4 編碼器腳位");
    this.setHelpUrl("");
  }
};

Blockly.Blocks['arduino_delay'] = {
  init: function () {
    // 數值插槽（可接數字、變數或算式）；舊存檔的 DELAY_TIME 格子由 app.js upgradeLegacyXml 轉換
    this.appendValueInput("DELAY_TIME").setCheck("Number").appendField("延遲");
    this.appendDummyInput().appendField("毫秒");
    this.setInputsInline(true);
    this.setPreviousStatement(true, null);
    this.setNextStatement(true, null);
    this.setColour(290);
    this.setTooltip("延遲毫秒。直接填數字時限 0–10000；接變數／算式時負值視為 0。");
    this.setHelpUrl("");
  }
};

Blockly.Blocks['arduino_serial_println'] = {
  init: function () {
    this.appendValueInput("CONTENT")
      .setCheck(null)
      .appendField("serialPrintln");
    this.setPreviousStatement(true, null);
    this.setNextStatement(true, null);
    this.setColour(160);
    this.setTooltip("Prints to serial monitor");
    this.setHelpUrl("");
  }
};


Blockly.Blocks['message_print'] = {
  init: function () {
    this.appendValueInput("TEXT")
      .setCheck(null)
      .appendField("顯示訊息");
    this.setPreviousStatement(true, null);
    this.setNextStatement(true, null);
    this.setColour(160);
    this.setTooltip("顯示訊息");
    this.setHelpUrl("");
  }
};

Blockly.Blocks['plot_print'] = {
  init: function () {
    this.appendValueInput("VALUE").setCheck(null)
      .appendField("繪圖 名稱")
      .appendField(new Blockly.FieldTextInput("距離"), "SERIES")
      .appendField("數值");
    this.appendDummyInput()
      .appendField("單位")
      .appendField(new Blockly.FieldTextInput("cm"), "UNIT");
    this.setPreviousStatement(true, null);
    this.setNextStatement(true, null);
    this.setColour(20);
    this.setTooltip("將指定數值送到 Plotter；建議同一張圖使用相同單位");
  }
};

// 控制流程積木：if
Blockly.Blocks['controls_if'] = {
  init: function () {
    this.appendValueInput("IF0").setCheck(["Boolean", "Number"]).appendField("if");
    this.appendStatementInput("DO0").setCheck(null).appendField("do");
    this.appendStatementInput("ELSE").setCheck(null).appendField("else");
    this.setPreviousStatement(true, null);
    this.setNextStatement(true, null);
    this.setColour(210);
    this.setTooltip("如果條件為 true 則執行 do 區塊");
  }
};

// 流程次數積木：重複 N 次（輸入名稱 TIMES / DO 不可改，舊存檔 XML 依賴）
Blockly.Blocks['controls_repeat_ext'] = {
  init: function () {
    this.appendValueInput("TIMES").setCheck("Number").appendField("重複");
    this.appendDummyInput().appendField("次");
    this.appendStatementInput("DO").setCheck(null).appendField("執行");
    this.setInputsInline(true);
    this.setPreviousStatement(true, null);
    this.setNextStatement(true, null);
    this.setColour(210);
    this.setTooltip("把裡面的積木重複指定次數。次數在開始時決定；裡面的指令會連續執行，需要間隔請自行加延遲。可巢狀，最多 8 層。");
    this.setHelpUrl("");
  }
};

// 條件迴圈：當條件成立時重複／重複直到條件成立（欄位 MODE / BOOL / DO 不可改）
Blockly.Blocks['controls_whileUntil'] = {
  init: function () {
    this.appendValueInput("BOOL").setCheck("Boolean").appendField(new Blockly.FieldDropdown([
      ["當條件成立時重複", "WHILE"],
      ["重複直到條件成立", "UNTIL"]
    ]), "MODE");
    this.appendStatementInput("DO").setCheck(null).appendField("執行");
    this.setPreviousStatement(true, null);
    this.setNextStatement(true, null);
    this.setColour(210);
    this.setTooltip("每圈重新判斷條件。條件一直不變時會一直重複，按「停止」可中止；迴圈後面的積木要等迴圈結束才會執行。可巢狀，最多 8 層。");
  }
};

Blockly.Blocks['arduino_millis'] = {
  init: function () {
    this.appendDummyInput().appendField("millis");
    this.setOutput(true, "Number");
    this.setColour(290);
    this.setTooltip("取得系統運行時間");
  }
};

Blockly.Blocks['math_number'] = {
  init: function () {
    this.appendDummyInput().appendField(new Blockly.FieldNumber(0), "NUM");
    this.setOutput(true, "Number");
    this.setColour(230);
    this.setTooltip("A number.");
  }
};

Blockly.Blocks['math_arithmetic'] = {
  init: function () {
    this.appendValueInput("A").setCheck("Number");
    this.appendDummyInput().appendField(new Blockly.FieldDropdown([
      ["+", "ADD"],
      ["−", "MINUS"],
      ["×", "MULTIPLY"],
      ["÷", "DIVIDE"],
      ["餘數", "MODULO"]
    ]), "OP");
    this.appendValueInput("B").setCheck("Number");
    this.setInputsInline(true);
    this.setOutput(true, "Number");
    this.setColour(230);
    this.setTooltip("兩數運算（整數）。÷ 會捨去小數；餘數的正負號跟左邊；除以 0 得 0。");
  }
};

// 絕對值
Blockly.Blocks['math_abs'] = {
  init: function () {
    this.appendValueInput("VALUE").setCheck("Number").appendField("絕對值");
    this.setOutput(true, "Number");
    this.setColour(230);
    this.setTooltip("去掉負號，例如 -5 → 5");
  }
};

// 隨機整數（含兩端）
Blockly.Blocks['math_random_int'] = {
  init: function () {
    this.appendValueInput("FROM").setCheck("Number").appendField("隨機整數 從");
    this.appendValueInput("TO").setCheck("Number").appendField("到");
    this.setInputsInline(true);
    this.setOutput(true, "Number");
    this.setColour(230);
    this.setTooltip("每次執行到時，產生一個介於兩數之間（含兩端）的整數");
  }
};

// 限制範圍（Arduino constrain）
Blockly.Blocks['math_constrain'] = {
  init: function () {
    this.appendValueInput("VALUE").setCheck("Number").appendField("限制");
    this.appendValueInput("LOW").setCheck("Number").appendField("在");
    this.appendValueInput("HIGH").setCheck("Number").appendField("到");
    this.appendDummyInput().appendField("之間");
    this.setInputsInline(true);
    this.setOutput(true, "Number");
    this.setColour(230);
    this.setTooltip("小於下限就用下限、大於上限就用上限，例如把動力限制在 0–100");
  }
};

// 對應換算（Arduino map）：直式排列，手機上比較好看
Blockly.Blocks['math_map'] = {
  init: function () {
    this.appendValueInput("VALUE").setCheck("Number").appendField("對應換算");
    this.appendValueInput("FROM_LOW").setCheck("Number").setAlign(Blockly.ALIGN_RIGHT).appendField("原範圍 從");
    this.appendValueInput("FROM_HIGH").setCheck("Number").setAlign(Blockly.ALIGN_RIGHT).appendField("到");
    this.appendValueInput("TO_LOW").setCheck("Number").setAlign(Blockly.ALIGN_RIGHT).appendField("新範圍 從");
    this.appendValueInput("TO_HIGH").setCheck("Number").setAlign(Blockly.ALIGN_RIGHT).appendField("到");
    this.setInputsInline(false);
    this.setOutput(true, "Number");
    this.setColour(230);
    this.setTooltip("按比例把數值從原範圍換到新範圍，例如距離 0–100 cm → 舵機 0–180°。超出原範圍時結果也會超出，需要時外面再包「限制」。");
  }
};

Blockly.Blocks['logic_boolean'] = {
  init: function () {
    this.appendDummyInput().appendField(new Blockly.FieldDropdown([
      ["true", "TRUE"],
      ["false", "FALSE"]
    ]), "BOOL");
    this.setOutput(true, "Boolean");
    this.setColour(270);
    this.setTooltip("邏輯布林值");
  }
};


Blockly.Blocks['logic_compare'] = {
  init: function () {
    this.appendValueInput("A").setCheck(null);
    this.appendDummyInput().appendField(new Blockly.FieldDropdown([
      ["==", "EQ"],
      ["!=", "NEQ"],
      ["<", "LT"],
      ["<=", "LTE"],
      [">", "GT"],
      [">=", "GTE"]
    ]), "OP");
    this.appendValueInput("B").setCheck(null);
    this.setOutput(true, "Boolean");
    this.setColour(270);
    this.setTooltip("比較兩個值");
  }
};

// 且／或：兩個條件都成立／任一成立（韌體短路求值）
Blockly.Blocks['logic_operation'] = {
  init: function () {
    this.appendValueInput("A").setCheck("Boolean");
    this.appendValueInput("B").setCheck("Boolean").appendField(new Blockly.FieldDropdown([
      ["且", "AND"],
      ["或", "OR"]
    ]), "OP");
    this.setInputsInline(true);
    this.setOutput(true, "Boolean");
    this.setColour(270);
    this.setTooltip("且：兩邊條件都成立才成立；或：任一邊成立就成立");
  }
};

Blockly.Blocks['logic_negate'] = {
  init: function () {
    this.appendValueInput("BOOL").setCheck("Boolean").appendField("not");
    this.setOutput(true, "Boolean");
    this.setColour(270);
    this.setTooltip("邏輯否定");
  }
};

// 移除重複定義的標準積木 (variables_get, variables_set, math_change)
// 這些積木在 blockly.min.js 中已有定義，重新定義會導致 v12 的序列化錯誤。

// ============================================================
// 新格式積木 — 與 motorControl 語意對齊 (Phase A)
// ============================================================

Blockly.Blocks['motor_pwm'] = {
  init: function () {
    this.appendDummyInput()
      .appendField("馬達")
      .appendField(new Blockly.FieldDropdown([
        ["1", "1"], ["2", "2"], ["3", "3"], ["4", "4"]
      ]), "MOTOR")
      .appendField("方向")
      .appendField(new Blockly.FieldDropdown([
        ["Forward", "FORWARD"],
        ["Backward", "BACKWARD"],
        ["Stop", "STOP"]
      ]), "DIRECTION");
    this.appendValueInput("PWM").setCheck("Number").appendField("動力");
    this.appendDummyInput().appendField("%");
    this.setInputsInline(true);
    this.setPreviousStatement(true, null);
    this.setNextStatement(true, null);
    this.setColour(180);
    this.setTooltip("控制馬達動力 (0–100%)，方向由下拉選單決定。可接變數或算式，超出範圍時韌體會夾在 ±100。");
    this.setHelpUrl("");
  }
};

Blockly.Blocks['motor_stop'] = {
  init: function () {
    this.appendDummyInput()
      .appendField("停止馬達")
      .appendField(new Blockly.FieldDropdown([
        ["全部", "0"], ["1", "1"], ["2", "2"], ["3", "3"], ["4", "4"]
      ]), "MOTOR");
    this.setPreviousStatement(true, null);
    this.setNextStatement(true, null);
    this.setColour(180);
    this.setTooltip("停止指定馬達或全部馬達");
    this.setHelpUrl("");
  }
};

Blockly.Blocks['motor_position'] = {
  init: function () {
    this.appendDummyInput()
      .appendField("馬達")
      .appendField(new Blockly.FieldDropdown([
        ["3", "3"], ["4", "4"]
      ]), "MOTOR")
      .appendField("移動到角度");
    this.appendValueInput("DEG").setCheck("Number");
    this.appendDummyInput().appendField("°");
    this.setInputsInline(true);
    this.setPreviousStatement(true, null);
    this.setNextStatement(true, null);
    this.setColour(180);
    this.setTooltip("控制有編碼器的馬達移動到指定角度 (M3/M4)");
    this.setHelpUrl("");
  }
};

Blockly.Blocks['motor_zero'] = {
  init: function () {
    this.appendDummyInput()
      .appendField("馬達")
      .appendField(new Blockly.FieldDropdown([
        ["3", "3"], ["4", "4"]
      ]), "MOTOR")
      .appendField("設目前位置為 0°");
    this.setPreviousStatement(true, null);
    this.setNextStatement(true, null);
    this.setColour(180);
    this.setTooltip("將有編碼器的馬達目前位置設為角度 0° (M3/M4)");
    this.setHelpUrl("");
  }
};

Blockly.Blocks['motor_speed'] = {
  init: function () {
    this.appendDummyInput()
      .appendField("馬達")
      .appendField(new Blockly.FieldDropdown([
        ["3", "3"], ["4", "4"]
      ]), "MOTOR")
      .appendField("轉速");
    this.appendValueInput("RPM").setCheck("Number");
    this.appendDummyInput().appendField("RPM");
    this.setInputsInline(true);
    this.setPreviousStatement(true, null);
    this.setNextStatement(true, null);
    this.setColour(180);
    this.setTooltip("以閉迴路 RPM 驅動 M3/M4（60–250 RPM，有編碼器）");
    this.setHelpUrl("");
  }
};

Blockly.Blocks['motor_move_by'] = {
  init: function () {
    this.appendDummyInput()
      .appendField("馬達")
      .appendField(new Blockly.FieldDropdown([
        ["3", "3"], ["4", "4"]
      ]), "MOTOR")
      .appendField("相對旋轉");
    this.appendValueInput("DEG").setCheck("Number");
    this.appendDummyInput().appendField("°");
    this.setInputsInline(true);
    this.setPreviousStatement(true, null);
    this.setNextStatement(true, null);
    this.setColour(180);
    this.setTooltip("M3/M4 從目前位置相對旋轉指定角度（有編碼器）");
    this.setHelpUrl("");
  }
};

Blockly.Blocks['servo_set'] = {
  init: function () {
    this.appendDummyInput()
      .appendField("舵機")
      .appendField(new Blockly.FieldDropdown([
        ["1", "1"], ["2", "2"]
      ]), "CH")
      .appendField("角度");
    this.appendValueInput("DEG").setCheck("Number");
    this.setInputsInline(true);
    this.setPreviousStatement(true, null);
    this.setNextStatement(true, null);
    this.setColour(40);
    this.setTooltip("控制舵機角度 (0–180°)。可接變數或算式，超出範圍時韌體會夾在 0–180。");
    this.setHelpUrl("");
  }
};

/********************************************
 * 對外功能（Blockly 模組功能契約 D1）
 *
 * 契約：robot repo 的 docs/architecture/blockly_module_contract_sdd.md
 * 核心原則是「模組只報結構，主機管呈現」——這裡只讓學生決定「有幾個功能、
 * 各是什麼型態、可不可以回讀」。**名稱、單位、數值範圍一律不上 I2C**，
 * 那些是主機儀表板的事（學生在儀表板上自己命名，widget title 本來就可編輯）。
 * 理由見 SDD §2.1：兩端命名慣例相反（儀表板全英文、Blockly 全中文），
 * 而名稱一旦上線，20 bytes 的單次請求上限立刻變成主要約束。
 ********************************************/

// 上限 16：0x64 的回應是 [STATUS][ECHO][n_func][type × 16] = 19 bytes，
// 加 CRC8 正好 20，貼齊單次 I2C 請求硬上限。與韌體 BlocklyFunctions::
// kMaxFunctions 必須一致。
const BLOCKLY_FUNC_INDEX_OPTIONS = Array.from({ length: 16 }, (_, i) => [String(i), String(i)]);

Blockly.Blocks['blockly_func_declare'] = {
  init: function () {
    this.appendDummyInput()
      .appendField("宣告對外功能")
      .appendField(new Blockly.FieldDropdown(BLOCKLY_FUNC_INDEX_OPTIONS), "IDX")
      .appendField("型態")
      .appendField(new Blockly.FieldDropdown([
        ["數位（開關）", "DIGITAL"],
        ["類比（數值）", "ANALOG"]
      ]), "KIND")
      .appendField("可回讀")
      .appendField(new Blockly.FieldCheckbox("TRUE"), "READABLE");
    this.setPreviousStatement(true, null);
    this.setNextStatement(true, null);
    this.setColour(60);
    this.setTooltip(
      "向主機宣告這支程式提供的一個對外功能，主機儀表板會自動長出對應元件。\n" +
      "「可回讀」勾起來，表示程式自己會改動這個值、希望主機讀回去同步顯示；" +
      "純粹由主機單向下令的功能不必勾。");
    this.setHelpUrl("");
  }
};

Blockly.Blocks['blockly_directory_entry'] = {
  init: function () {
    this.appendDummyInput().appendField('通訊錄')
      .appendField(new Blockly.FieldDropdown([['查詢','1'],['命令','2'],['事件','3']]), 'ROLE')
      .appendField('名稱').appendField(new Blockly.FieldTextInput('我的功能'), 'NAME');
    this.appendDummyInput().appendField('固定 ID').appendField(new Blockly.FieldNumber(1,1,255,1),'ID')
      .appendField('本板功能槽').appendField(new Blockly.FieldDropdown(BLOCKLY_FUNC_INDEX_OPTIONS),'IDX');
    this.appendDummyInput().appendField('資料').appendField(new Blockly.FieldDropdown([['數值','ANALOG'],['開關','DIGITAL']]),'KIND')
      .appendField('單位').appendField(new Blockly.FieldDropdown([['無','0'],['毫米','1'],['公分','2'],['度','3'],['毫秒','4'],['百分比','5'],['次','6']]),'UNIT');
    this.setPreviousStatement(true); this.setNextStatement(true); this.setColour(60);
    this.setTooltip('主控依板位址與固定 ID 辨認功能。查詢由本板更新，命令供主控寫入，事件固定使用發生次數。');
  }
};

Blockly.Blocks['blockly_emit_event'] = {
  init: function () {
    this.appendDummyInput().appendField('發出事件・功能槽').appendField(new Blockly.FieldDropdown(BLOCKLY_FUNC_INDEX_OPTIONS),'IDX');
    this.setPreviousStatement(true); this.setNextStatement(true); this.setColour(60);
    this.setTooltip('執行一次，事件計數加一。請接在事件發生時執行的分支。');
  }
};

Blockly.Blocks['blockly_func_get'] = {
  init: function () {
    this.appendDummyInput()
      .appendField("對外功能")
      .appendField(new Blockly.FieldDropdown(BLOCKLY_FUNC_INDEX_OPTIONS), "IDX")
      .appendField("的值");
    this.setOutput(true, null);
    this.setColour(60);
    this.setTooltip("讀取主機下達給這個功能的值。數位功能為 0/1，類比功能為 -32768~32767。");
    this.setHelpUrl("");
  }
};

Blockly.Blocks['blockly_func_set'] = {
  init: function () {
    this.appendValueInput("VALUE")
      .setCheck(null)
      .appendField("設定對外功能")
      .appendField(new Blockly.FieldDropdown(BLOCKLY_FUNC_INDEX_OPTIONS), "IDX")
      .appendField("的值為");
    this.setPreviousStatement(true, null);
    this.setNextStatement(true, null);
    this.setColour(60);
    this.setTooltip(
      "把值寫回這個功能，讓主機讀得到（例如跑完自動關閉、或回報感測結果）。\n" +
      "只有宣告時勾了「可回讀」的功能，主機才讀得到這個值。");
    this.setHelpUrl("");
  }
};

Blockly.Blocks['tcs34725_rgb'] = {
  init: function () {
    this.appendDummyInput().appendField('讀取 RGB').appendField(new Blockly.FieldDropdown([
      ['紅 R','r'], ['綠 G','g'], ['藍 B','b']
    ]), 'CHANNEL').appendField('（0～255）');
    this.setOutput(true,'Number');
    this.setColour(190);
    this.setTooltip('依總光量換算 RGB 分量。準備中或通訊失敗回 -1。');
  }
};

Blockly.Blocks['amb82_vision'] = {
  init: function () {
    this.appendDummyInput().appendField('AMB82 色標追蹤').appendField(new Blockly.FieldDropdown([
      ['找到目標（1／0）','found'], ['收到新色標資料（1／0）','colorFresh'], ['水平角（0.1°，右為正）','bearing10'], ['估計距離（mm）','distanceMm']
    ]), 'FIELD');
    this.setOutput(true, 'Number');
    this.setColour(190);
    this.setTooltip('收到新色標資料表示最近 350 ms 有收到色標封包，即使沒找到目標仍為 1。其他模式或逾時回 0。');
  }
};

Blockly.Blocks['amb82_set_mode'] = {
  init: function () {
    this.appendDummyInput().appendField('AMB82 切換辨識模式').appendField(new Blockly.FieldDropdown([
      ['色標追蹤', 'color'], ['AprilTag', 'apriltag'], ['物件辨識', 'objects']
    ]), 'MODE');
    this.setPreviousStatement(true);
    this.setNextStatement(true);
    this.setColour(190);
    this.setTooltip('搭配支援物件的新版相機可在 RAM 切換。放在設定或流程轉場，等待新模式回傳資料。');
  }
};

const amb82ObjectLabels = [
  '人 自行車 汽車 機車 飛機 巴士 火車 卡車 船 紅綠燈',
  '消防栓 停車標誌 停車計時器 長椅 鳥 貓 狗 馬 羊 牛',
  '大象 熊 斑馬 長頸鹿 背包 雨傘 手提包 領帶 行李箱 飛盤',
  '滑雪板 滑雪單板 運動球 風箏 棒球棒 棒球手套 滑板 衝浪板 網球拍 水瓶',
  '酒杯 杯子 叉子 刀 湯匙 碗 香蕉 蘋果 三明治 橘子',
  '花椰菜 胡蘿蔔 熱狗 披薩 甜甜圈 蛋糕 椅子 沙發 盆栽 床',
  '餐桌 馬桶 電視 筆電 滑鼠 遙控器 鍵盤 手機 微波爐 烤箱',
  '烤麵包機 水槽 冰箱 書 時鐘 花瓶 剪刀 玩具熊 吹風機 牙刷'
].join(' ').split(' ');

Blockly.Blocks['amb82_objects'] = {
  init: function () {
    const categories = [['全部', '-1'], ...amb82ObjectLabels.map((name, id) => [name, String(id)])];
    this.appendDummyInput().appendField('AMB82 物件辨識')
      .appendField(new Blockly.FieldDropdown(categories), 'CLASS')
      .appendField(new Blockly.FieldDropdown([
        ['找到（1／0）','objFound'], ['資料新鮮（1／0）','objFresh'], ['數量','objCount'],
        ['類別 ID','objClass'], ['信心（%）','objScore'],
        ['中心 X（%）','objX'], ['中心 Y（%）','objY'],
        ['寬度（%）','objW'], ['高度（%）','objH']
      ]), 'FIELD');
    this.setOutput(true, 'Number');
    this.setColour(190);
    this.setTooltip('最多回傳信心最高的七個物件。指定類別時會鎖定同一個目標，選「全部」則取信心最高的。寬度和高度是框佔畫面的比例，讀不到是 -1（相機程式較舊也是 -1）。');
  }
};

Blockly.Blocks['amb82_apriltag'] = {
  init: function () {
    this.appendDummyInput().appendField('AMB82 AprilTag').appendField(new Blockly.FieldDropdown([
      ['標籤 ID', 'tagId'], ['資料新鮮（1／0）', 'tagFresh'], ['找到標籤（1／0）', 'tagFound'],
      ['姿態有效（1／0）', 'tagPoseValid'], ['X（mm）', 'tagXmm'], ['Y（mm）', 'tagYmm'],
      ['Z（mm）', 'tagZmm'], ['Roll（0.1°）', 'tagRoll10'], ['Pitch（0.1°）', 'tagPitch10'],
      ['Yaw（0.1°）', 'tagYaw10']
    ]), 'FIELD');
    this.setOutput(true, 'Number');
    this.setColour(190);
    this.setTooltip('主控經 I²C 傳入的第一個標籤。未找到或逾時回 ID -1，姿態有效才使用 XYZ、RPY。');
  }
};

Blockly.Blocks['tcs34725_read'] = {
  init: function () {
    this.appendDummyInput().appendField('讀取原始 RGBC')
      .appendField(new Blockly.FieldDropdown([
        ['紅 R', 'r'], ['綠 G', 'g'], ['藍 B', 'b'], ['總光量 C', 'c']
      ]), 'CHANNEL');
    this.setOutput(true, 'Number');
    this.setColour(190);
    this.setTooltip('TCS34725，SDA21/SCL22、0x29；預設24ms、1倍增益。自動初始化，讀取原始 RGBC，準備中或失敗回 -1。可與 OLED 共用，與對上主控互斥。');
  }
};

// SSD1306 0.91 inch, 128x32. First use initializes automatically.
for (const kind of ['text', 'value', 'clear']) {
  Blockly.Blocks['oled_' + kind] = {
    init: function () {
      const input = this.appendDummyInput().appendField('OLED ' +
        ({text:'顯示文字', value:'顯示數值', clear:'清除畫面'}[kind]));
      input.appendField('位址').appendField(new Blockly.FieldDropdown([
        ['0x3C', '60'], ['0x3D', '61']]), 'ADDRESS');
      if (kind !== 'clear') input.appendField('第').appendField(new Blockly.FieldDropdown([
        ['1','0'], ['2','1'], ['3','2'], ['4','3']]), 'ROW').appendField('行');
      if (kind === 'text') this.appendDummyInput().appendField(
        new Blockly.FieldTextInput('Hello!'), 'TEXT');
      if (kind === 'value') this.appendValueInput('VALUE').setCheck('Number').appendField('數值');
      this.setPreviousStatement(true, null);
      this.setNextStatement(true, null);
      this.setColour(190);
      this.setTooltip('SSD1306 128×32，SDA=21 / SCL=22；自動初始化。每行 21 個英數符號，不支援中文。與對上主控互斥，使用前請移除主控接線。');
    }
  };
}

// Optional exposure settings; initialization remains automatic.
for (const [kind, label, options, field] of [
  ['lux','估算照度（lux）'], ['cct','估算色溫（K）'], ['color','顏色代碼'],
  ['is_color','是否為', [['未知','0'],['紅色','1'],['黃色','2'],['藍色','3'],['綠色','4']], 'COLOR'],
  ['gain','設定增益', [['1 倍','1'],['4 倍','4'],['16 倍','16'],['60 倍','60']], 'GAIN'],
  ['time','設定積分時間', [['24 ms','10'],['2.4 ms','1'],['50.4 ms','21'],['100.8 ms','42'],['153.6 ms','64'],['614.4 ms','256']], 'CYCLES']
]) {
  Blockly.Blocks['tcs34725_' + kind] = {init: function() {
    const input = this.appendDummyInput().appendField('顏色感測器 ' + label);
    if (options) input.appendField(new Blockly.FieldDropdown(options), field);
    if (kind === 'gain' || kind === 'time') { this.setPreviousStatement(true); this.setNextStatement(true); }
    else this.setOutput(true, kind === 'is_color' ? 'Boolean' : 'Number');
    this.setColour(190);
    if (kind === 'color') {
      this.setCommentText('顏色代碼對照\n1：紅色\n2：黃色\n3：藍色\n4：綠色\n0：未知顏色\n-1：尚未取得可用結果（準備中、讀取失敗或過曝）');
    }
    this.setTooltip('SDA21/SCL22。設定建議放 setup；每次執行預設 1 倍、24ms。照度與色溫為估算；顏色代碼 0未知/1紅/2黃/3藍/4綠，受光源與距離影響。準備中、失敗或曝光飽和回 -1；是否為顏色回 false。');
  }};
}
