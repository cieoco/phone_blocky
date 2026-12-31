/********************************************
 * (2) 定義 IR Node 類別 (中間表示)
 ********************************************/

// 所有 IR Node 的基底類別
class BaseNode {
    toJson() {
        throw new Error("BaseNode: toJson() must be implemented by subclass");
    }
}

class arduino_setupNode extends BaseNode {
    constructor(body = []) {
        super();
        this.body = body;
    }
    toJson() {
        return {
            command: "arduino_setup",
            body: this.body.map(cmd => cmd.toJson())
        };
    }
}

class arduino_loopNode extends BaseNode {
    constructor(body = []) {
        super();
        this.body = body;
    }
    toJson() {
        return {
            command: "arduino_loop",
            body: this.body.map(cmd => cmd.toJson())
        };
    }
}


class PinModeNode extends BaseNode {
    constructor(pin, mode) {
        super();
        this.pin = pin;
        this.mode = mode;
    }
    toJson() {
        return {
            command: "pinMode",
            pin: this.pin,
            mode: this.mode
        };
    }
}

// DigitalWriteNode: 代表 「digitalWrite」 的 IR
class DigitalWriteNode extends BaseNode {
    constructor(pin, state) {
        super();
        this.pin = pin;
        this.state = state; // "HIGH" or "LOW"
    }
    toJson() {
        return {
            command: "digitalWrite",
            pin: this.pin,
            state: this.state
        };
    }
}

// AnalogWriteNode: 代表 「analogWrite」 的 IR
class AnalogWriteNode extends BaseNode {
    constructor(pin, value) {
        super();
        this.pin = pin;
        this.value = value;
    }
    toJson() {
        return {
            command: "analogWrite",
            pin: this.pin,
            value: this.value
        };
    }
}

class DigitalReadNode extends BaseNode {
    constructor(pin) {
        super();
        this.pin = pin;
    }
    toJson() {
        return {
            command: "digitalRead",
            pin: this.pin
        };
    }
}

class LegoButtonNode extends BaseNode {
    constructor(pin) {
        super();
        this.pin = pin;
    }
    toJson() {
        return {
            command: "legoButton",
            pin: this.pin
        };
    }
}



class AnalogReadNode extends BaseNode {
    constructor(pin) {
        super();
        this.pin = pin;
    }
    toJson() {
        return {
            command: "analogRead",
            pin: this.pin
        };
    }
}

// 編碼器讀值（M3/M4）。read: deg | ticks | rpm —— 與韌體 ENCODER_READ_* 對應。
class EncoderReadNode extends BaseNode {
    constructor(motor, read) {
        super();
        this.motor = motor;
        this.read = read;
    }
    toJson() {
        const motor = parseInt(this.motor, 10);
        if (motor !== 3 && motor !== 4) throw new Error("只有 M3／M4 有編碼器");
        const read = ["deg", "ticks", "rpm"].includes(this.read) ? this.read : "deg";
        return {
            command: "encoderRead",
            motor: motor,
            read: read
        };
    }
}

class ArduinoUltrasonicNode extends BaseNode {
    constructor(trig, echo) {
        super();
        this.trig = trig;
        this.echo = echo;
    }
    toJson() {
        return {
            command: "arduinoUltrasonic",
            trigPin: this.trig,
            echoPin: this.echo
        };
    }
}

// ------------------------------------------------------------
// 數值插槽共用：常數 → 數字（維持舊 JSON 形狀並檢查範圍）；
// 接了變數／感測器／算式 → 表達式物件，交給韌體執行時求值（韌體負責夾限）。
// ------------------------------------------------------------
function isExprArg(v) {
    return v !== null && typeof v === "object" && typeof v.toJson === "function";
}

// 表達式 × 常數（例：角度 ×100 轉成 centi-degree、反轉方向 ×-1）
function scaleExprJson(node, factor) {
    return { command: "math_arithmetic", operator: "MULTIPLY", left: node.toJson(), right: factor };
}

// 檢查常數參數範圍，超出時給出看得懂的錯誤
function checkConstRange(value, min, max, label) {
    const n = Number(value);
    if (!Number.isFinite(n) || n < min || n > max) {
        throw new Error(`${label}必須介於 ${min}–${max}（目前：${value}）`);
    }
    return n;
}

class DelayNode extends BaseNode {
    constructor(delayTime) {
        super();
        this.delayTime = delayTime;
    }
    toJson() {
        if (isExprArg(this.delayTime)) {
            return { cmd: "delay", ms: this.delayTime.toJson() };   // 韌體：負值視為 0
        }
        const ms = Number(this.delayTime);
        if (!Number.isInteger(ms) || ms < 0 || ms > 10000) {
            throw new Error("延遲必須是 0–10000 毫秒的整數；較長等待請拆成多個積木。");
        }
        return {
            cmd: "delay",
            ms
        };
    }
}

class SerialPrintlnNode extends BaseNode {
    constructor(content) {
        super();
        this.content = content;
    }
    toJson() {
        return {
            command: "serial_println",
            content: (this.content && typeof this.content.toJson === "function") ?
                this.content.toJson() :
                this.content
        };
    }
}


class MessageNode extends BaseNode {
    constructor(content) {
        super();
        this.content = content;
    }
    toJson() {
        return {
            command: "message_print",
            content: (this.content && typeof this.content.toJson === "function") ?
            this.content.toJson() :
            this.content
        };
    }
}

class PlotNode extends BaseNode {
    constructor(series, unit, value) { super(); this.series = series; this.unit = unit; this.value = value; }
    toJson() {
        return { command: "plot_print", series: this.series, unit: this.unit,
            value: (this.value && typeof this.value.toJson === "function") ? this.value.toJson() : this.value };
    }
}

class IfNode extends BaseNode {
    constructor(condition, thenBranch = [], elseBranch = []) {
        super();
        this.condition = condition;
        this.thenBranch = thenBranch;
        this.elseBranch = elseBranch;
    }
    toJson() {
        return {
            command: "if",
            condition: (this.condition && typeof this.condition.toJson === "function") ?
                this.condition.toJson() : this.condition,
            then: this.thenBranch.map(node => node.toJson()),
            else: this.elseBranch.map(node => node.toJson())
        };
    }
}



// 重複 N 次 → {"command":"repeat","times":<值>,"do":[...]}；次數於進入迴圈時求值一次
class RepeatNode extends BaseNode {
    constructor(times, doCommands = []) {
        super();
        this.times = times;
        this.doCommands = doCommands;
    }
    toJson() {
        return {
            command: "repeat",
            times: (this.times && typeof this.times.toJson === "function") ?
                this.times.toJson() : this.times,
            do: this.doCommands.map(node => node.toJson())
        };
    }
}

// 當／直到重複 → {"command":"while","mode":"WHILE"|"UNTIL","condition":<值>,"do":[...]}
class WhileNode extends BaseNode {
    constructor(condition, doCommands = [], mode = "WHILE") {
        super();
        this.condition = condition;
        this.doCommands = doCommands;
        this.mode = mode === "UNTIL" ? "UNTIL" : "WHILE";
    }
    toJson() {
        return {
            command: "while",
            mode: this.mode,
            condition: (this.condition && typeof this.condition.toJson === "function") ?
                this.condition.toJson() : this.condition,
            do: this.doCommands.map(node => node.toJson())
        };
    }
}

// 且／或 → {"command":"logic_operation","operator":"AND"|"OR","left":...,"right":...}
class LogicOperationNode extends BaseNode {
    constructor(operator, left, right) {
        super();
        this.operator = operator === "OR" ? "OR" : "AND";
        this.left = left;
        this.right = right;
    }
    toJson() {
        return { command: "logic_operation", operator: this.operator,
                 left: this.left.toJson(), right: this.right.toJson() };
    }
}

class ArduinoMillisNode extends BaseNode {
    constructor() {
        super();
    }
    toJson() {
        return {
            command: "arduino_millis"
        };
    }
}

class MathNumberNode extends BaseNode {
    constructor(number) {
        super();
        this.number = number;
    }
    toJson() {
        return {
            command: "math_number",
            number: this.number
        };
    }
}

class MathArithmeticNode extends BaseNode {
    constructor(operator, leftOperand, rightOperand) {
        super();
        this.operator = operator;
        this.leftOperand = leftOperand;
        this.rightOperand = rightOperand;
    }
    toJson() {
        return {
            command: "math_arithmetic",
            operator: this.operator,
            left: (this.leftOperand && typeof this.leftOperand.toJson === "function") ? this.leftOperand.toJson() : this.leftOperand,
            right: (this.rightOperand && typeof this.rightOperand.toJson === "function") ? this.rightOperand.toJson() : this.rightOperand
        };
    }
}

// 副程式定義 → PROG 頂層 procedures 陣列的一項：{"name","params":[變數名稱…],"body":[…]}
class ProcedureDefNode extends BaseNode {
    constructor(name, params, body) {
        super();
        this.name = name;
        this.params = params;
        this.body = body;
    }
    toJson() {
        return { name: this.name, params: this.params, body: this.body.map(node => node.toJson()) };
    }
}

// 呼叫副程式 → {"command":"call","name","args":[值…]}（參數值依定義順序）
class ProcedureCallNode extends BaseNode {
    constructor(name, args) {
        super();
        this.name = name;
        this.args = args;
    }
    toJson() {
        return { command: "call", name: this.name, args: this.args.map(arg => arg.toJson()) };
    }
}

// 數學函式：絕對值／隨機整數／限制／對應換算
// → {"command":"math_abs"|"math_random"|"math_constrain"|"math_map", <具名參數>: <值>...}
class MathFunctionNode extends BaseNode {
    constructor(command, args) {
        super();
        this.command = command;
        this.args = args;
    }
    toJson() {
        const json = { command: this.command };
        for (const [key, node] of Object.entries(this.args)) {
            json[key] = (node && typeof node.toJson === "function") ? node.toJson() : node;
        }
        return json;
    }
}

class LogicBooleanNode extends BaseNode {
    constructor(boolStr) {
        super();
        // 將字串 "TRUE" 轉換為 true，其餘視為 false
        this.value = (boolStr === "TRUE");
    }
    toJson() {
        return {
            command: "logic_boolean",
            value: this.value
        };
    }
}


class LogicCompareNode extends BaseNode {
    constructor(operator, leftOperand, rightOperand) {
        super();
        this.operator = operator;
        this.leftOperand = leftOperand;
        this.rightOperand = rightOperand;
    }
    toJson() {
        return {
            command: "logic_compare",
            operator: this.operator,
            left: (this.leftOperand && typeof this.leftOperand.toJson === "function") ? this.leftOperand.toJson() : this.leftOperand,
            right: (this.rightOperand && typeof this.rightOperand.toJson === "function") ? this.rightOperand.toJson() : this.rightOperand
        };
    }
}

//
class LogicNegateNode extends BaseNode {
    constructor(content) {
        super();
        this.content = content;
    }
    toJson() {
        return {
            command: "logic_negate",
            content: (this.content && typeof this.content.toJson === "function") ?
            this.content.toJson() : this.content
        };
    }
}

class VariableDeclareNode extends BaseNode {
    constructor(variableName) {
        super();
        this.variableName = variableName;
    }
    toJson() {
        return {
            command: "variable_declare",
            variableName: this.variableName
        };
    }
}

class VariableSetNode extends BaseNode {
    constructor(variableName, value) {
      super();
      this.variableName = variableName;
      this.value = value;  // 儲存變數的設定值（可能是其他積木的 IR 節點）
    }
    toJson() {
      return {
        command: "variable_set",
        variableName: this.variableName,
        value: (this.value && typeof this.value.toJson === "function")
                 ? this.value.toJson()
                 : this.value
      };
    }
  }
  

  class MathChangeNode extends BaseNode {
    constructor(variableName, value) {
        super();
        this.variableName = variableName;
        this.value = value; // 儲存變數的設定值（可能是其他積木的 IR 節點）
    }
    toJson() {
        return {
            command: "math_change",
            variableName: this.variableName,  // 加上逗號
            value: (this.value && typeof this.value.toJson === "function")
                 ? this.value.toJson()
                 : this.value
        };
    }
}

class VariableGetNode extends BaseNode {
    constructor(variableName) {
        super();
        this.variableName = variableName;
    }
    toJson() {
        return {
            command: "variable_get",
            variableName: this.variableName
        };
    }
}

// ============================================================
// 新格式 IR Nodes — cmd 風格，與 motorControl 對齊
// ============================================================

class MotorPwmNode extends BaseNode {
    constructor(motor, direction, pwm) {
        super();
        this.motor = motor;
        this.direction = direction;
        this.pwm = pwm;
    }
    toJson() {
        if (this.direction === 'STOP') {
            return { cmd: 'stop', motor: parseInt(this.motor) };
        }
        if (isExprArg(this.pwm)) {
            return {
                cmd: 'pwm',
                motor: parseInt(this.motor),
                duty: this.direction === 'BACKWARD' ? scaleExprJson(this.pwm, -1) : this.pwm.toJson()
            };
        }
        const duty = Math.round(checkConstRange(this.pwm, 0, 100, "馬達動力"));
        if (duty === 0) {
            return { cmd: 'stop', motor: parseInt(this.motor) };
        }
        return {
            cmd: 'pwm',
            motor: parseInt(this.motor),
            duty: this.direction === 'BACKWARD' ? -duty : duty
        };
    }
}

class MotorStopNode extends BaseNode {
    constructor(motor) {
        super();
        this.motor = motor;
    }
    toJson() {
        const m = parseInt(this.motor);
        const obj = { cmd: "stop" };
        if (m > 0) obj.motor = m;
        return obj;
    }
}

class MotorSpeedNode extends BaseNode {
    constructor(motor, rpm) {
        super();
        this.motor = motor;
        this.rpm = rpm;
    }
    toJson() {
        return {
            cmd: "speed",
            motor: parseInt(this.motor),
            rpm: isExprArg(this.rpm) ? this.rpm.toJson()
                : Math.round(checkConstRange(this.rpm, 60, 250, "轉速 RPM"))
        };
    }
}

class MotorMoveByNode extends BaseNode {
    constructor(motor, deg) {
        super();
        this.motor = motor;
        this.deg = deg;
    }
    toJson() {
        return {
            cmd: "move_by",
            motor: parseInt(this.motor),
            deg: isExprArg(this.deg) ? scaleExprJson(this.deg, 100)
                : Math.round(checkConstRange(this.deg, -36000, 36000, "角度") * 100)
        };
    }
}

class MotorPositionNode extends BaseNode {
    constructor(motor, deg) {
        super();
        this.motor = motor;
        this.deg = deg;
    }
    toJson() {
        return {
            cmd: "move_to",
            motor: parseInt(this.motor),
            deg: isExprArg(this.deg) ? scaleExprJson(this.deg, 100)
                : Math.round(checkConstRange(this.deg, -36000, 36000, "角度") * 100)
        };
    }
}

class MotorZeroNode extends BaseNode {
    constructor(motor) {
        super();
        this.motor = motor;
    }
    toJson() {
        return {
            cmd: "zero",
            motor: parseInt(this.motor)
        };
    }
}

class ServoSetNode extends BaseNode {
    constructor(ch, deg) {
        super();
        this.ch = ch;
        this.deg = deg;
    }
    toJson() {
        return {
            cmd: "servo",
            ch: parseInt(this.ch),
            deg: isExprArg(this.deg) ? this.deg.toJson()   // 韌體夾 0–180
                : Math.round(checkConstRange(this.deg, 0, 180, "舵機角度"))
        };
    }
}

/********************************************
 * (3) 定義「翻譯器」：每個積木如何轉成 IR Node
 ********************************************/

/**共用函數，解析積木鏈 
 * 取得積木指定輸入的值，如果有連接則用該連接的翻譯器處理，
 * 否則直接從欄位讀取。
 * @param {Object} block - 當前積木
 * @param {string} inputName - 輸入連接或欄位名稱
 * @returns 轉換後的值或欄位值
 */

function getBlockValue(block, inputName) {
    const connectedBlock = block.getInputTargetBlock(inputName);
    if (connectedBlock) {
        const translator = getTranslator(connectedBlock.type);
        if (translator) {
            return translator(connectedBlock);
        }
    }
    return block.getFieldValue(inputName);
}



function translateArduinoSetup(block) {
    // 取得 SETUP_BODY 輸入的積木鏈
    const bodyBlock = block.getInputTargetBlock("SETUP_BODY");
    let body = bodyBlock ? parseBlockChain(bodyBlock) : [];
    return new arduino_setupNode(body);
}

function translateArduinoLoop(block) {
    // 取得 LOOP_BODY 輸入的積木鏈
    const bodyBlock = block.getInputTargetBlock("LOOP_BODY");
    let body = bodyBlock ? parseBlockChain(bodyBlock) : [];
    return new arduino_loopNode(body);
}


function translatePinMode(block) {
    const pin = block.getFieldValue("PIN");
    const mode = block.getFieldValue("MODE");
    return new PinModeNode(pin, mode);
}

function translateDigitalWrite(block) {
    const pin = block.getFieldValue("PIN");
    const state = block.getFieldValue("VALUE");
    return new DigitalWriteNode(pin, state);
}
function translateLegoButton(block) {
    const pin = block.getFieldValue("PIN");
    return new LegoButtonNode(pin);
}

function translateAnalogWrite(block) {
    const pin = block.getFieldValue("PIN");
    const val = parseInt(block.getFieldValue("VALUE"), 10);
    return new AnalogWriteNode(pin, val);
}

function translateDigitalRead(block) {
    const pin = block.getFieldValue("PIN");
    return new DigitalReadNode(pin);
}

function translateAnalogRead(block) {
    const pin = block.getFieldValue("PIN");
    return new AnalogReadNode(pin);
}

function translateEncoderRead(block) {
    return new EncoderReadNode(block.getFieldValue("MOTOR"), block.getFieldValue("READ"));
}

function translateArduinoUltrasonic(block) {
    const trig = block.getFieldValue("TRIG");
    const echo = block.getFieldValue("ECHO");
    return new ArduinoUltrasonicNode(trig, echo);
}

// 讀數值插槽：接數字積木 → 數字；接其他積木 → 表達式 Node；空的 → 錯誤
function translateNumberInput(block, inputName, label) {
    const target = block.getInputTargetBlock(inputName);
    if (!target) throw new Error(`「${label}」沒有放數值`);
    if (target.type === "math_number") return Number(target.getFieldValue("NUM"));
    return getTranslator(target.type)(target);
}

function translateDelay(block) {
    return new DelayNode(translateNumberInput(block, "DELAY_TIME", "延遲毫秒"));
}

function translateSerialPrintln(block) {
    // 使用共用輔助函式取得 "CONTENT" 的值
    let content = getBlockValue(block, "CONTENT");
    return new SerialPrintlnNode(content);
}


function translateMessage(block) {
    let content = getBlockValue(block, "TEXT");
    return new MessageNode(content);
}

function translatePlot(block) {
    return new PlotNode(block.getFieldValue("SERIES"), block.getFieldValue("UNIT"), getBlockValue(block, "VALUE"));
}

function translateIf(block) {
    // 取得 IF 條件區塊 (這裡只示範單一 if 分支)
    const conditionBlock = block.getInputTargetBlock("IF0");
    let condition = conditionBlock ? getTranslator(conditionBlock.type)(conditionBlock) : null;

    // 解析 then 區塊，僅解析線性連結
    const doBlock = block.getInputTargetBlock("DO0");
    let thenBranch = doBlock ? parseBlockChain(doBlock) : [];

    // 解析 else 區塊
    const elseBlock = block.getInputTargetBlock("ELSE");
    let elseBranch = elseBlock ? parseBlockChain(elseBlock) : [];

    return new IfNode(condition, thenBranch, elseBranch);
}


function translateRepeat(block) {
    const timesBlock = block.getInputTargetBlock("TIMES");
    if (!timesBlock) throw new Error("「重複」積木缺少次數");
    const times = getTranslator(timesBlock.type)(timesBlock);
    const doBlock = block.getInputTargetBlock("DO");
    return new RepeatNode(times, doBlock ? parseBlockChain(doBlock) : []);
}

function translateWhile(block) {
    const condBlock = block.getInputTargetBlock("BOOL");
    if (!condBlock) throw new Error("「當／直到」積木缺少條件");
    const condition = getTranslator(condBlock.type)(condBlock);
    const doBlock = block.getInputTargetBlock("DO");
    return new WhileNode(condition, doBlock ? parseBlockChain(doBlock) : [],
                         block.getFieldValue("MODE"));
}

function translateMillis(block) {
    return new ArduinoMillisNode();
}

function translateMathNumber(block) {
    const number = block.getFieldValue("NUM");
    return new MathNumberNode(number);
}

// 讀必填的數值插槽（接任何數值積木）；空的就報錯，不再默默當成 0
function requireValueInput(block, inputName, label) {
    const target = block.getInputTargetBlock(inputName);
    if (!target) throw new Error(`「${label}」積木有空的插槽，請放入數值`);
    return getTranslator(target.type)(target);
}

function translateMathArithmetic(block) {
    const operator = block.getFieldValue("OP");
    const leftOperand = requireValueInput(block, "A", "運算");
    const rightOperand = requireValueInput(block, "B", "運算");
    return new MathArithmeticNode(operator, leftOperand, rightOperand);
  }

function translateProcedureDef(block) {
    const name = block.getFieldValue("NAME");
    // 參數在 Blockly 裡是變數
    // 參數用變數「名稱」：副程式內的「取得變數」積木（readVariableName）輸出的是名稱，
    // 用 ID 的話呼叫時寫入的鍵與本體讀取的鍵對不上，參數永遠是 0。
    const params = block.getVarModels().map(v =>
        (typeof v.getName === "function" && v.getName()) || v.name || v.getId());
    const stack = block.getInputTargetBlock("STACK");
    return new ProcedureDefNode(name, params, stack ? parseBlockChain(stack) : []);
}

function translateProcedureCall(block) {
    const name = block.getProcedureCall();
    const args = block.getVars().map((paramName, i) =>
        requireValueInput(block, "ARG" + i, `呼叫「${name}」的參數 ${paramName}`));
    return new ProcedureCallNode(name, args);
}

function translateProcedureWithReturn(block) {
    throw new Error("副程式目前不支援回傳值，請改用沒有回傳值的副程式");
}

function translateMathAbs(block) {
    return new MathFunctionNode("math_abs", { value: requireValueInput(block, "VALUE", "絕對值") });
}

function translateMathRandomInt(block) {
    return new MathFunctionNode("math_random", {
        from: requireValueInput(block, "FROM", "隨機整數"),
        to: requireValueInput(block, "TO", "隨機整數")
    });
}

function translateMathConstrain(block) {
    return new MathFunctionNode("math_constrain", {
        value: requireValueInput(block, "VALUE", "限制"),
        low: requireValueInput(block, "LOW", "限制"),
        high: requireValueInput(block, "HIGH", "限制")
    });
}

function translateMathMap(block) {
    return new MathFunctionNode("math_map", {
        value: requireValueInput(block, "VALUE", "對應換算"),
        fromLow: requireValueInput(block, "FROM_LOW", "對應換算"),
        fromHigh: requireValueInput(block, "FROM_HIGH", "對應換算"),
        toLow: requireValueInput(block, "TO_LOW", "對應換算"),
        toHigh: requireValueInput(block, "TO_HIGH", "對應換算")
    });
}


function translateLogicBoolean(block) {
    const boolStr = block.getFieldValue("BOOL");
    return new LogicBooleanNode(boolStr);
}

function translateLogicCompare(block) {
    const operator = block.getFieldValue("OP");
    const leftOperand = requireValueInput(block, "A", "比較");
    const rightOperand = requireValueInput(block, "B", "比較");
    return new LogicCompareNode(operator, leftOperand, rightOperand);
}

function translateLogicOperation(block) {
    const a = block.getInputTargetBlock("A");
    const b = block.getInputTargetBlock("B");
    if (!a || !b) throw new Error("「且／或」積木兩邊都要放條件");
    return new LogicOperationNode(block.getFieldValue("OP"),
        getTranslator(a.type)(a), getTranslator(b.type)(b));
}

function translateLogicNegate(block) {
    const boolBlock = block.getInputTargetBlock("BOOL");
    const content = boolBlock ? getTranslator(boolBlock.type)(boolBlock) : null;
    return new LogicNegateNode(content);
}

// Blockly 的 getFieldValue("VAR") 在新版回傳的是變數的**內部 ID**（像
// `7w+/q)~FI-Nb^hQC^ZSZ`），不是使用者取的名稱。直接用它當 variableName 的後果是
// 顯示訊息積木會印出 `7w+/q)~FI-Nb^hQC^ZSZ=112` 而不是 `dis=112`，幾乎沒法讀。
//
// 韌體端只把 variableName 當成執行期變數表的鍵（getRuntimeVariable /
// setRuntimeVariable），用名稱或 ID 都能運作，所以改成名稱是安全的 —— 而且
// Blockly 保證同一個 workspace 內變數名稱唯一，不會撞鍵。
function readVariableName(block) {
    const field = block.getField("VAR");
    // 優先問欄位自己的顯示文字；不同 Blockly 版本的 API 不一致，逐層退回。
    if (field) {
        if (typeof field.getText === "function") {
            const text = field.getText();
            if (text) return text;
        }
        if (typeof field.getVariable === "function") {
            const v = field.getVariable();
            if (v && v.name) return v.name;
        }
    }
    const raw = block.getFieldValue("VAR");
    // 最後手段：拿 ID 去 workspace 查名稱；查不到就用 ID（至少還能跑）。
    try {
        const ws = block.workspace;
        if (ws && typeof ws.getVariableById === "function") {
            const v = ws.getVariableById(raw);
            if (v && v.name) return v.name;
        }
    } catch (e) { /* 舊版 API 沒有就算了 */ }
    return raw;
}

function translateVariableDeclare(block) {
    const variableName = readVariableName(block);
    return new VariableDeclareNode(variableName);
}

function translateVariableSet(block) {
    const variableName = readVariableName(block);
    const valueBlock = block.getInputTargetBlock("VALUE");
    let value = valueBlock ? getTranslator(valueBlock.type)(valueBlock) : null;
    return new VariableSetNode(variableName, value);
  }

function translateMathChange(block) {
    const variableName = readVariableName(block);
    const valueBlock = block.getInputTargetBlock("DELTA");
    let value = valueBlock ? getTranslator(valueBlock.type)(valueBlock) : null;
    return new MathChangeNode(variableName, value);
}

function translateVariableGet(block) {
    const variableName = readVariableName(block);
    return new VariableGetNode(variableName);
}

// New format translators
function translateMotorPwm(block) {
    const motor = block.getFieldValue("MOTOR");
    const direction = block.getFieldValue("DIRECTION");
    const pwm = translateNumberInput(block, "PWM", "馬達動力");
    return new MotorPwmNode(motor, direction, pwm);
}

function translateMotorStop(block) {
    const motor = block.getFieldValue("MOTOR");
    return new MotorStopNode(motor);
}

function translateMotorSpeed(block) {
    const motor = block.getFieldValue("MOTOR");
    const rpm = translateNumberInput(block, "RPM", "轉速");
    return new MotorSpeedNode(motor, rpm);
}

function translateMotorMoveBy(block) {
    const motor = block.getFieldValue("MOTOR");
    const deg = translateNumberInput(block, "DEG", "旋轉角度");
    return new MotorMoveByNode(motor, deg);
}

function translateMotorPosition(block) {
    const motor = block.getFieldValue("MOTOR");
    const deg = translateNumberInput(block, "DEG", "目標角度");
    return new MotorPositionNode(motor, deg);
}

function translateMotorZero(block) {
    const motor = block.getFieldValue("MOTOR");
    return new MotorZeroNode(motor);
}

function translateServoSet(block) {
    const ch = block.getFieldValue("CH");
    const deg = translateNumberInput(block, "DEG", "舵機角度");
    return new ServoSetNode(ch, deg);
}

/********************************************
 * 對外功能 IR（Blockly 模組功能契約 D1）
 ********************************************/

// 宣告節點。注意：宣告**不會**進 setup 指令陣列——payload 組裝時會把它們
// 「拉高」到 PROG JSON 的頂層 `functions`（見 app.js 的 buildProgJson）。
// 這樣主機一套用新程式就能立刻讀到功能表，不必等 setup 跑完。
class BlocklyFuncDeclareNode extends BaseNode {
    constructor(idx, analog, readable) {
        super();
        this.idx = idx;
        this.analog = analog;
        this.readable = readable;
    }
    toJson() {
        return {
            command: "blockly_func_declare",
            idx: this.idx,
            analog: this.analog,
            readable: this.readable
        };
    }
}

class BlocklyFuncGetNode extends BaseNode {
    constructor(idx) {
        super();
        this.idx = idx;
    }
    toJson() {
        return { command: "blockly_func_get", idx: this.idx };
    }
}

class BlocklyFuncSetNode extends BaseNode {
    constructor(idx, value) {
        super();
        this.idx = idx;
        this.value = value;
    }
    toJson() {
        return {
            command: "blockly_func_set",
            idx: this.idx,
            value: (this.value && typeof this.value.toJson === "function")
                     ? this.value.toJson()
                     : this.value
        };
    }
}

function translateBlocklyFuncDeclare(block) {
    return new BlocklyFuncDeclareNode(
        Number(block.getFieldValue("IDX")),
        block.getFieldValue("KIND") === "ANALOG",
        block.getFieldValue("READABLE") === "TRUE"
    );
}

function translateBlocklyFuncGet(block) {
    return new BlocklyFuncGetNode(Number(block.getFieldValue("IDX")));
}

function translateBlocklyFuncSet(block) {
    const valueBlock = block.getInputTargetBlock("VALUE");
    const translator = valueBlock ? getTranslator(valueBlock.type) : null;
    const value = translator ? translator(valueBlock) : null;
    return new BlocklyFuncSetNode(Number(block.getFieldValue("IDX")), value);
}

// 用一個小小的 getTranslator() 來集中管理
class Tcs34725ReadNode extends BaseNode {
    constructor(channel, kind = 'tcs34725_read') { super(); this.channel = channel; this.kind = kind; }
    toJson() {
        if (!(this.kind === 'tcs34725_rgb' ? ['r','g','b'] : ['r','g','b','c']).includes(this.channel)) throw new Error('顏色感測器通道必須是 R／G／B／C');
        return {command:this.kind, channel:this.channel};
    }
}

class Tcs34725ExtendedNode extends BaseNode {
    constructor(block) { super(); this.kind = block.type; this.field = name => block.getFieldValue(name); }
    toJson() {
        const json = {command:this.kind};
        const spec = {
            tcs34725_gain:['gain','GAIN',[1,4,16,60]],
            tcs34725_time:['cycles','CYCLES',[1,10,21,42,64,256]],
            tcs34725_is_color:['color','COLOR',[0,1,2,3,4]]
        }[this.kind];
        if (spec) {
            const raw = this.field(spec[1]);
            const value = Number(raw);
            if (raw == null || raw === '' || !spec[2].includes(value)) throw new Error('顏色感測器設定值錯誤');
            json[spec[0]] = value;
        }
        return json;
    }
}

class OledNode extends BaseNode {
    constructor(block) {
        super();
        this.kind = block.type;
        this.address = Number(block.getFieldValue('ADDRESS'));
        this.row = Number(block.getFieldValue('ROW') || 0);
        this.text = block.getFieldValue('TEXT');
        if (this.kind === 'oled_value') this.value = requireValueInput(block, 'VALUE', 'OLED 數值');
    }
    toJson() {
        if (![60,61].includes(this.address) || ![0,1,2,3].includes(this.row)) throw new Error('OLED 位址或行數錯誤');
        const json = {command:this.kind, address:this.address};
        if (this.kind !== 'oled_clear') json.row = this.row;
        if (this.kind === 'oled_text') {
            if (!/^[\x20-\x7e]{0,21}$/.test(this.text)) throw new Error('OLED 每行最多 21 個英數符號，目前不支援中文');
            json.text = this.text;
        }
        if (this.kind === 'oled_value') json.value = isExprArg(this.value) ? this.value.toJson() : this.value;
        return json;
    }
}

function getTranslator(blockType) {
    switch (blockType) {
        case 'tcs34725_lux': case 'tcs34725_cct': case 'tcs34725_color':
        case 'tcs34725_is_color': case 'tcs34725_gain': case 'tcs34725_time':
            return block => new Tcs34725ExtendedNode(block);
        case 'tcs34725_rgb': return block => new Tcs34725ReadNode(block.getFieldValue('CHANNEL'), block.type);
        case 'amb82_set_mode':
            return block => {
                const mode = block.getFieldValue('MODE');
                if (!['color', 'apriltag', 'objects'].includes(mode)) throw new Error('未知的 AMB82 模式');
                return {toJson: () => ({command:'amb82_set_mode', mode})};
            };
        case 'amb82_objects':
            return block => {
                const field = block.getFieldValue('FIELD');
                const value = block.getFieldValue('CLASS');
                const classId = Number(value);
                if (!['objFresh','objCount','objFound','objClass','objScore','objX','objY','objW','objH'].includes(field) ||
                    !/^(?:-1|[0-9]|[1-7][0-9])$/.test(value)) throw new Error('未知的 AMB82 物件欄位或類別');
                return {toJson: () => ({command:'amb82_vision', field, classId})};
            };
        case 'amb82_apriltag':
        case 'amb82_vision':
            return block => {
                const field = block.getFieldValue('FIELD');
                const fields = blockType === 'amb82_apriltag'
                    ? ['tagId','tagFresh','tagFound','tagPoseValid','tagXmm','tagYmm','tagZmm','tagRoll10','tagPitch10','tagYaw10']
                    : ['found','bearing10','distanceMm','colorFresh'];
                if (!fields.includes(field)) throw new Error('未知的 AMB82 欄位');
                return {toJson: () => ({command:'amb82_vision', field})};
            };
        case 'tcs34725_read':
            return block => new Tcs34725ReadNode(block.getFieldValue('CHANNEL'));
        case 'oled_text': case 'oled_value': case 'oled_clear':
            return block => new OledNode(block);
        case "match_ps4_button":
            return block => ({toJson: () => ({command:'ps4_button',key:Number(block.getFieldValue('KEY'))})});
        case "match_auto":
        case "match_manual":
            return block => ({phase: block.type, body: parseBlockChain(block.getInputTargetBlock('DO'))});
        case "match_drive":
            return block => ({toJson: () => ({
                command: 'match_drive', f: Number(block.getFieldValue('f')),
                l: Number(block.getFieldValue('l')), w: Number(block.getFieldValue('w'))
            })});
        case "arduino_setup":
            return translateArduinoSetup;
        case "arduino_loop":
            return translateArduinoLoop;
        case "arduino_pinMode":
            return translatePinMode;
        case "arduino_digitalWrite":
            return translateDigitalWrite;
        case "arduino_analogWrite":
            return translateAnalogWrite;
        case "arduino_digitalRead":
            return translateDigitalRead;
        case "arduino_analogRead":
            return translateAnalogRead;
        // 紅外線積木只是「具名版」的數位／類比讀取：欄位名相同（PIN），
        // 直接共用同一個翻譯器，產生的 JSON 也完全一樣，韌體不必認識新指令。
        case "ir_digital":
            return translateDigitalRead;
        case "ir_analog":
            return translateAnalogRead;
        case "lego_button":
            return translateLegoButton;
        case "arduino_ultrasonic":
            return translateArduinoUltrasonic;
        case "encoder_read":
            return translateEncoderRead;
        case "arduino_delay":
            return translateDelay;
        case "arduino_serial_println":
            return translateSerialPrintln;
        case "message_print":
            return translateMessage;
        case "plot_print":
            return translatePlot;
        case "controls_if":
            return translateIf;
        case "controls_repeat_ext":
            return translateRepeat;
        case "controls_whileUntil":
            return translateWhile;
        case "arduino_millis":
            return translateMillis;
        case "math_number":
            return translateMathNumber;
        case "math_arithmetic":
            return translateMathArithmetic;
        case "math_abs":
            return translateMathAbs;
        case "procedures_defnoreturn":
            return translateProcedureDef;
        case "procedures_callnoreturn":
            return translateProcedureCall;
        case "procedures_defreturn":
        case "procedures_callreturn":
        case "procedures_ifreturn":
            return translateProcedureWithReturn;
        case "math_random_int":
            return translateMathRandomInt;
        case "math_constrain":
            return translateMathConstrain;
        case "math_map":
            return translateMathMap;
        case "logic_boolean":
            return translateLogicBoolean;
        case "logic_compare":
            return translateLogicCompare;
        case "logic_negate":
            return translateLogicNegate;
        case "logic_operation":
            return translateLogicOperation;
        case "variables_declare":
            return translateVariableDeclare;
        case "variables_set":
            return translateVariableSet;
        case "math_change":
            return translateMathChange;
        case "variables_get":
            return translateVariableGet;
        case "motor_speed":
            return translateMotorSpeed;
        case "motor_move_by":
            return translateMotorMoveBy;
        case "motor_pwm":
            return translateMotorPwm;
        case "motor_stop":
            return translateMotorStop;
        case "motor_position":
            return translateMotorPosition;
        case "motor_zero":
            return translateMotorZero;
        case "servo_set":
            return translateServoSet;
        case "blockly_emit_event":
            return block => ({toJson: () => ({command:"blockly_emit_event", idx:Number(block.getFieldValue("IDX"))})});
        case "blockly_directory_entry":
        case "blockly_func_declare":
            return translateBlocklyFuncDeclare;
        case "blockly_func_get":
            return translateBlocklyFuncGet;
        case "blockly_func_set":
            return translateBlocklyFuncSet;
        default:
            // 不認得的積木：明確報錯，不再默默略過（以前只在 console 留警告，程式少一段也不知道）
            return (block) => { throw new Error(`不支援的積木「${block.type}」，請移除後再執行`); };
    }
}
