#ifndef COMMAND_PROCESSOR_H
#define COMMAND_PROCESSOR_H

#include <Arduino.h>
#include <freertos/semphr.h>
#include <vector>
#include <memory>
#include <ArduinoJson.h>
#include <Preferences.h>
#include "AccessoryOwner.h"
#include "PWMManager.h"
#include "MotorController.h"
#include "ServoController.h"
#include "EncoderHandler.h"
#include "HardwareConfig.h"
#include "CommandTranslator.h"
#include "BlocklyFunctions.h"
#include "LocalPanelInputs.h"
#include "CommChannel.h"
#include "ProgramStore.h"
#include "config.h"
#include "OledDisplay.h"
#include "Tcs34725Sensor.h"
#include "VisionObservation.h"
#include "Amb82Direct.h"
#include "ControlTiming.h"

// --- 效能優化：定義指令的枚舉和結構體 ---
enum CommandType {
  CMD_NONE,
  CMD_PIN_MODE,
  CMD_DIGITAL_WRITE,
  CMD_ANALOG_WRITE,
  CMD_DELAY,
  CMD_MOTOR,
  CMD_MOTOR_POSITION,
  CMD_MOTOR_ZERO,
  CMD_MOTOR_SPEED,
  CMD_SERVO,
  CMD_PRINT,
  CMD_PLOT,
  CMD_AMB82_SET_MODE,
  CMD_OLED,
  CMD_TCS_CONFIG,
  CMD_VARIABLE_DECLARE,
  CMD_VARIABLE_SET,
  CMD_MATH_CHANGE,
  CMD_IF,
  CMD_REPEAT,     // 重複 N 次：valueExpr = 次數，nested_commands_then = 迴圈本體
  CMD_WHILE,      // 當／直到：valueExpr = 條件，direction 'W'/'U'，nested_commands_then = 迴圈本體
  CMD_CALL,       // 呼叫副程式：value = 副程式索引，argExprs = 參數值
  CMD_MATCH_DRIVE,
  CMD_EMIT_EVENT,
  CMD_FUNC_SET,   // 對外功能：把值寫回去讓主機讀得到（契約 §6.2）
};

// 積木巢狀上限（if / repeat / while 互相包的層數）。前端 app.js 的 MAX_BLOCK_DEPTH 需一致。
// 每層執行時是一層遞迴（約數百 bytes 堆疊），jsonTask 堆疊見 main.cpp。
static const int PROG_MAX_BLOCK_DEPTH = 8;

// 編碼器讀值積木的「讀取項目」。與 data/appIr.js 的 EncoderReadNode 對應：
// deg = 角度（度，整數）、ticks = 原始計數、rpm = 量測轉速。
static const int ENCODER_READ_DEG = 0;
static const int ENCODER_READ_TICKS = 1;
static const int ENCODER_READ_RPM = 2;

// 積木的超音波量不到回波（前方太遠、斜面、沒接）時回傳的距離（cm）。
// 舊版回 -1，結果「距離 < 20 就停」在前方空曠時反而成立；改回一個比量程（約 4 m）
// 大的值，語意變成「很遠」。硬體檢測頁走另一條路徑，仍回 -1 表示沒有回波。
static const int ULTRASONIC_NO_ECHO_CM = 999;

// Blockly value 積木的執行期表示；可遞迴組成算術與邏輯運算式。
struct BlocklyValueExpression {
  String kind;
  String op;
  String variableName;
  int value = 0;
  int pin = -1;
  int auxPin = -1;
  int funcIdx = -1;   // kind == "func_get" 時的對外功能索引
  std::shared_ptr<BlocklyValueExpression> left;
  std::shared_ptr<BlocklyValueExpression> right;
  // 多參數函式（math_random / math_constrain / math_map）依固定順序存放的參數
  std::vector<std::shared_ptr<BlocklyValueExpression>> args;
};

#include "KitPhaseLease.h"

struct BlocklyCommand {
  int16_t axes[3]{};
  CommandType type = CMD_NONE;
  int oledAddress = OLED_DEFAULT_ADDRESS; // Independent of value-source GPIO metadata.
  int pin = -1;
  int value = 0;
  int motor_id = 0;
  char direction = 0;
  int speed = 0;   // signed when direction=='P' (PWM ±100)
  int servo_id = 0;
  int angle = 0;
  int delay_ms = 0;
  String message;
  String plotSeries;
  String plotUnit;
  String variableName;
  int funcIdx = -1;   // CMD_FUNC_SET / 對外功能索引
  std::shared_ptr<BlocklyValueExpression> valueExpr;

  std::vector<BlocklyCommand> nested_commands_then;   // if.then；repeat / while 的迴圈本體
  std::vector<BlocklyCommand> nested_commands_else;
  std::vector<std::shared_ptr<BlocklyValueExpression>> argExprs;   // CMD_CALL 的參數
};

// 副程式（Blockly「副程式」積木）。參數是全域變數名（Blockly 變數 ID），
// 呼叫時先求出所有參數值再寫入，之後執行 body。不支援回傳值；禁止遞迴（解析時檢查）。
struct BlocklyProcedure {
  String name;
  std::vector<String> params;
  std::vector<BlocklyCommand> body;
};
// --- 效能優化結束 ---


class CommandProcessor
{
private:
  // AMB82 觀測：從機版由主控經 I2C 轉送，開啟直連時改由 UART2 直接寫入（Amb82Direct.h）。
  portMUX_TYPE visionMux = portMUX_INITIALIZER_UNLOCKED;
  VisionObservation vision;
  uint8_t requestedVisionMode = 0;
  uint32_t modeRequestedAt = 0;
#if I2C_SLAVE_MODE
  std::atomic<uint32_t> networkReloadAt{0};
#endif
  enum MotorRunMode {
    MOTOR_MODE_IDLE,
    MOTOR_MODE_PWM,
    MOTOR_MODE_SPEED,
    MOTOR_MODE_POSITION,
  };

  enum PositionPhase {
    POSITION_PHASE_DRIVE,
    POSITION_PHASE_BRAKE,
    POSITION_PHASE_SETTLE,
    POSITION_PHASE_HOLD,   // 到位後持續輕力修正，維持角度
  };

  struct MotorRuntimeState {
    MotorRunMode mode = MOTOR_MODE_IDLE;
    PositionPhase positionPhase = POSITION_PHASE_DRIVE;
    bool positionHold = false; // 到位後是否進入角度保持（joy 角度模式 + move_to/move_by）
    float rpmCmd = 0.0f;
    float rampedRpmCmd = 0.0f; // 斜坡後的速度參考（避免階躍指令讓前饋瞬間全開衝過頭）
    float rpmMeas = 0.0f;
    long targetTicks = 0;
    int duty = 0; // signed PWM percent, -100..100
    long lastTicks = 0;
    long positionWatchTicks = 0;
    long positionDriveStartTicks = 0;
    unsigned long lastSampleMs = 0;
    unsigned long positionStartMs = 0;
    unsigned long positionLastMoveMs = 0;
    unsigned long positionPhaseStartMs = 0;
    int positionBrakeDuty = 0;
    float speedIntegral = 0.0f;
    float speedLastError = 0.0f;
    float positionIntegral = 0.0f;
    float positionLastError = 0.0f;
  };

  PeripheralI2cBus peripheralBus;
  OledDisplay oledDisplay{peripheralBus};
  Tcs34725Sensor colorSensor{peripheralBus};
  bool colorErrorReported = false;
  bool downstreamMode = false;
  bool pendingDownstreamMode = false;
  bool oledErrorReported = false;
  void (*i2cOwnershipHook)(bool downstream) = nullptr;
  MotorController &motorCtrl;
  ServoController &servoCtrl;
  EncoderHandler *encoder;
  PWMManager &pwmMgr;
  void (*i2cStatsProvider)(JsonObject &out) = nullptr;

  int x1Value, y1Value, x2Value, y2Value;
  int S1_value, S2_value;
  int Button1_value, Button2_value, Action3_value, Action4_value;
  int M3_value, M4_value, M5_value, M6_value;
  int M3A_value, M4A_value;
  int joyM3TargetCentiDeg = 0;
  int joyM4TargetCentiDeg = 0;
  bool joyServoFieldsPresent = true;

  bool waitingForResponse = false;
  unsigned long lastMsgPrintTime = 0;
  // 繪圖節流「每條曲線各自」50ms。舊版所有曲線共用一個冷卻，兩個繪圖積木相鄰時第二條會被默默丟掉。
  // 最多記 kPlotSeriesSlots 條，超過的曲線共用最後一格（仍節流，不會洪水）。每套用新程式清空。
  static const int kPlotSeriesSlots = 8;
  struct PlotSeriesClock { String series; unsigned long lastMs = 0; };
  PlotSeriesClock plotClocks[kPlotSeriesSlots];
  int plotClockCount = 0;
  uint32_t lastPIDTime = 0;
  unsigned long lastTelemetryTime = 0;
  unsigned long lastPositionLogMs[NUM_MOTORS + 1] = {0};
  uint8_t telemetryChannels = 0;   // 哪些通道訂閱了 telemetry（bitmask，精準路由）
  uint8_t replyChannel = Comm::CH_WS; // 當前指令的回應通道（processCommands 進入時設定）
  Preferences configPrefs;         // 參數持久化（NVS "motor" 命名空間）

  // 速度環：目標斜坡率與積分抗飽和上限（對齊 motorControl 的 RAMP / INTEGRAL_LIMIT 設計）
  static constexpr float SPEED_RAMP_RPM_S = 500.0f;        // 速度參考每秒最大變化量
  static constexpr float SPEED_INTEGRAL_DUTY_LIMIT = 60.0f; // 限制 |ki*積分| 的 duty 貢獻上限

  static constexpr unsigned long POSITION_TIMEOUT_MS = 3000;
  static constexpr unsigned long POSITION_STALL_MS = 500;
  static constexpr unsigned long POSITION_BRAKE_MS = 120;
  static constexpr unsigned long POSITION_SETTLE_MS = 80;
  static constexpr long POSITION_STALL_TICKS = 2;
  static constexpr long POSITION_BRAKE_MIN_TRAVEL_TICKS = 24;
  static constexpr float POSITION_TOLERANCE_DEG = 5.0f;
  static constexpr float POSITION_DONE_DEG = 1.5f;
  static constexpr float POSITION_BRAKE_WINDOW_DEG = 14.0f;
  static constexpr int POSITION_BRAKE_DUTY = 35;

  // 角度保持（hold）：主動式（伺服）P + 積分創爬。
  // 小誤差時 P 出力不足以破靜摩擦會卡住，靠積分慢慢加力把軸推進死區，進死區即放鬆並歸零積分。
  // 以下三項可由 set.html 即時調整 / 存 NVS；其餘為程式內固定值。
  float holdSettleDeg = DEFAULT_HOLD_SETTLE_DEG; // 進入此誤差內 → 放鬆、歸零積分（死區）
  float holdKi = DEFAULT_HOLD_KI;                // I：卡住時的創爬速率（每 deg·s 增加的 duty）
  int holdMaxDuty = DEFAULT_HOLD_MAX_DUTY;       // 夾持力上限 PWM%
  static constexpr float POSITION_HOLD_REENGAGE_MARGIN = 1.0f; // 重啟門檻 = settle + 此邊際（遲滯）
  static constexpr int POSITION_HOLD_MIN_DUTY = 18;            // 出力時的最小力道
  static constexpr float POSITION_HOLD_GAIN = 3.0f;            // P：每度誤差增加的 duty

  float kp = DEFAULT_PID_KP;
  float ki = DEFAULT_PID_KI;
  float kd = DEFAULT_PID_KD;
  int minSpeed = DEFAULT_MIN_SPEED;
  int maxSpeed = DEFAULT_MAX_SPEED;
  bool speedFFEnabled = DEFAULT_SPEED_FF_ENABLED;
  float speedFFkS = DEFAULT_SPEED_FF_KS;
  float speedFFkV = DEFAULT_SPEED_FF_KV;
  float speedFFkA = DEFAULT_SPEED_FF_KA;
  float gearRatio = GEAR_RATIO;
  float encoderPPR = ENCODER_PPR;
  int encoderPos = DEFAULT_ENCODER_POS;
  int posCtrlMode = DEFAULT_POS_CTRL_MODE;
  float posKp = DEFAULT_POS_KP;
  float posKi = DEFAULT_POS_KI;
  float posKd = DEFAULT_POS_KD;
  int posMaxDuty = DEFAULT_POS_MAX_DUTY;
  float posToleranceDeg = DEFAULT_POS_TOLERANCE_DEG;

  float m3_integral = 0;
  float m3_lastError = 0;
  float m4_integral = 0;
  float m4_lastError = 0;

  // HTTP posts the request; the motor loop checks ownership again before enabling PWM.
  struct SysIdRequest { int16_t duty; uint8_t motor; bool stop; };
  std::atomic<SysIdRequest> pendingSysId{SysIdRequest{}};
  bool sysIdActive = false;
  int sysIdMotor = 0;
  int sysIdVoltage = 0;
  unsigned long sysIdStartTime = 0;
  unsigned long lastSysIdLogTime = 0;

  struct SysIdPoint {
    unsigned long time;
    long ticks;
  };
  static const int MAX_SYSID_POINTS = 50;
  SysIdPoint sysIdBuffer[MAX_SYSID_POINTS];
  int sysIdPointCount = 0;

  // 高速擷取緩存（autotune 用）：10Hz telemetry 量不到馬達上升段（τ 被低估成地板值），
  // 改用韌體端在控制迴圈（~100Hz）裡以固定間隔（預設 20ms / 50Hz）擷取，停掃後一次回傳。
  // 與 motorControl/motor_control_v4 的 chart_buffer_* 協議對齊。
  struct ChartSample {
    uint32_t t_ms;
    float rpm_meas;
    float rpm_cmd;
    long deg_centi;
    int duty;
  };
  static constexpr size_t kMaxChartSamples = 400;
  ChartSample chartBuffer[kMaxChartSamples];
  size_t chartBufferCount = 0;
  bool chartBufferActive = false;        // 取樣中（由 motor task 擁有）
  bool chartBufferOverflow = false;
  bool chartBufferDumping = false;       // 回傳中（分批送，避免塞爆 async WS 佇列）
  size_t chartBufferDumpIdx = 0;
  uint32_t chartBufferStartMs = 0;
  uint32_t chartBufferLastMs = 0;
  uint32_t chartBufferIntervalMs = 20;
  int chartBufferMotor = 3;
  uint8_t chartBufferChannel = Comm::CH_WS;
  // 跨任務請求旗標：start/stop 在 AsyncTCP（WS）情境設定，實際緩存存取一律由 motor task 消化，
  // 確保 chartBuffer / 計數器只被單一任務讀寫，無資料競爭。
  volatile bool chartBufferStartReq = false;
  volatile bool chartBufferStopReq = false;
  volatile uint32_t chartBufferReqInterval = 20;
  volatile int chartBufferReqMotor = 3;
  volatile uint8_t chartBufferReqChannel = Comm::CH_WS;

  std::vector<BlocklyCommand> setupCommands;
  std::vector<BlocklyCommand> loopCommands;
  std::vector<BlocklyProcedure> procedures;
  // controlTickDuringProgram() 的控制節拍時間戳（約每 10ms 跑一次角度/速度控制）
  unsigned long lastProgramYieldControlMs = 0;

  // 程式執行中的週期性外部服務（例：I2C 從機的佇列落地與看門狗），由 main.cpp 注入。
  // 長 delay / 迴圈期間 jsonTask 回不到頂層，沒有這個掛鉤主機的 STOP_ALL 會被延後到 delay 結束。
  // 必須在 jsonTask 情境執行，且不得動到 setupCommands / loopCommands / procedures。
  void (*programServiceHook)() = nullptr;

  // PROG 程式跨任務交接：WS / 序列任務把解析結果放進 staging，jsonTask 在迴圈安全點
  // swap 套用。如此「執行中（含長 delay）的 active 向量」永遠只被 jsonTask 單一任務動到，
  // 杜絕「另一核心 clear/realloc 向量 → 執行端持有的參考懸空（use-after-free）」。
  // I²C 配件板與桌上版面板各自注入本板的公開功能表。
  BlocklyFunctions *externalFunctions_ = nullptr;
  bool panelDirectoryCurrent_ = true;
  static bool appendDirectoryEntry(JsonObjectConst o, int idx, std::vector<BlocklyFunctions::Declaration> &rows) {
    BlocklyFunctions::Declaration d{};
    d.idx = idx;
    d.type = (o["analog"] | false) ? 1 : 0;
    if (o["readable"] | false) d.type |= 2;
    if (o.containsKey("role")) {
      int role = o["role"] | -1, id = o["id"] | 0, unit = o["unit"] | -1;
      const char *name = o["name"] | "";
      if (role < 1 || role > 3 || id < 1 || id > 255 || unit < 0 || unit > 6 ||
          !*name || strlen(name) > 24 || (role == 3 && (unit != 6 || d.type != 3)) ||
          ((role != 2) != bool(d.type & 2))) return false;
      d.type |= (role << 2) | (unit << 4);
      d.id = id;
      strcpy(d.name, name);
    }
    for (const auto &row : rows)
      if (row.idx == idx || (d.id && row.id == d.id)) return false;
    rows.push_back(d);
    return true;
  }
  static bool readDirectory(JsonVariantConst list, std::vector<BlocklyFunctions::Declaration> &rows) {
    if (list.isNull()) return true;
    if (!list.is<JsonArrayConst>() || list.size() > BlocklyFunctions::kMaxFunctions) return false;
    bool typed = false;
    for (JsonObjectConst row : list.as<JsonArrayConst>()) {
      const int idx = parseIntOrString(row["idx"], -1);
      if (idx < 0 || idx >= BlocklyFunctions::kMaxFunctions || !appendDirectoryEntry(row, idx, rows)) return false;
      typed |= rows.back().id != 0;
    }
    if (typed) for (const auto &row : rows) if (row.idx >= rows.size()) return false;
    return true;
  }
  std::vector<BlocklyFunctions::Declaration> pendingDeclarations;
  bool pendingDeclarationsValid = false;

  std::vector<BlocklyCommand> pendingSetupCommands;
  std::vector<BlocklyCommand> pendingLoopCommands;
  std::vector<BlocklyProcedure> pendingProcedures;
  bool phased = false, pendingPhased = false;
  bool phaseCancelled = false, autoPending = false;
  KitPhaseLease lease;
  bool threeBoardPhase = false, manualPractice = false;
  uint16_t ps4Buttons = 0;
  uint32_t ps4ButtonsAt = 0;
  int phaseZeroMask = -1; // Configured by the host before autonomous starts.
  bool readUnsetAccessory = false;
  int16_t axes[3]{};
  portMUX_TYPE phaseMux = portMUX_INITIALIZER_UNLOCKED;
  int16_t phasePage[8]{};
  void publishPhase() {
    portENTER_CRITICAL(&phaseMux);
    memcpy(phasePage, axes, sizeof(axes));
    phasePage[3] = static_cast<uint16_t>(phasePage[3])+1;
    phasePage[4] = phased ? 0x4d31 : 0;
    phasePage[5] = lease.word;
    phasePage[6] = phaseZeroMask < 0 ? 0x5b00 : threeBoardPhase ? (manualPractice ? 0x5d00 : 0x5c00) : 0x5a00 | phaseZeroMask;
    phasePage[7] = 0x3350; // Three-board phase receiver with PS4 button input.
    portEXIT_CRITICAL(&phaseMux);
  }
  volatile bool pendingProgram = false;
  bool pendingReleaseServos = false; // 搖桿頁緊急停止／積木頁停止：停程式並放鬆舵機，不回 90°（progMutex 保護）
  uint32_t pendingRunId = 0;
  std::atomic<bool> phoneDriving{false}, phoneDriveHalt{false}, otherPageClosed{false}, setupRunning{false};
  std::atomic<uint8_t> programState{0}; // idle, running, armed for match
  SemaphoreHandle_t progMutex = nullptr;
  MotorRuntimeState motorState[NUM_MOTORS + 1];
  int servoDeg[NUM_SERVOS + 1] = {0, 90, 90};
  // 程式用「設定腳位」選了 INPUT_PULLUP 的腳位；digitalRead 讀之前照這張表設定輸入模式。
  // 每套用一支新程式就清空，舊程式的設定不會帶到下一支。
  static const int kUserPinCount = 40;
  bool pullupPins[kUserPinCount] = {};
  bool isPullupPin(int pin) const { return pin >= 0 && pin < kUserPinCount && pullupPins[pin]; }

  struct RuntimeVariable { String name; int value; };
  std::vector<RuntimeVariable> runtimeVariables;

  void (*sendJsonResponseCallback)(const DynamicJsonDocument &doc,
                                   uint8_t channels) = nullptr;

  float effectivePPR() const
  {
    return (encoderPos == ENCODER_POS_BEFORE_REDUCER)
        ? encoderPPR * gearRatio
        : encoderPPR;
  }

  float ticksPerDegree() const
  {
    return (effectivePPR() * ENCODER_MODE) / 360.0f;
  }

  float ticksPerRevolution() const
  {
    return effectivePPR() * ENCODER_MODE;
  }

  long centiDegToTicks(long centiDeg) const
  {
    return (long)((centiDeg / 100.0f) * ticksPerDegree());
  }

  long ticksToCentiDeg(long ticks) const
  {
    float tpd = ticksPerDegree();
    if (tpd <= 0.0f) return 0;
    return (long)((ticks * 100.0f) / tpd);
  }

  long getMotorTicks(int motor) const
  {
    if (!encoder) return 0;
    if (motor == 3) return encoder->getM3Ticks();
    if (motor == 4) return encoder->getM4Ticks();
    return 0;
  }

  const char *motorModeName(MotorRunMode mode) const
  {
    switch (mode) {
      case MOTOR_MODE_PWM:
        return "pwm";
      case MOTOR_MODE_SPEED:
        return "speed";
      case MOTOR_MODE_POSITION:
        return "position";
      case MOTOR_MODE_IDLE:
      default:
        return "idle";
    }
  }

  int speedLimitToDuty(int speed255) const
  {
    return constrain((int)(speed255 * 100L / 255L), 0, 100);
  }

  // I2C 狀態回報用：線上欄位是 int16，超界必須飽和而非回捲
  static int16_t clampToInt16(long v)
  {
    if (v > 32767L) return 32767;
    if (v < -32768L) return -32768;
    return (int16_t)v;
  }

  void resetMotorControlState(int motor)
  {
    if (motor < 1 || motor > NUM_MOTORS) return;
    motorState[motor].rpmCmd = 0.0f;
    motorState[motor].rampedRpmCmd = 0.0f;
    motorState[motor].targetTicks = getMotorTicks(motor);
    motorState[motor].positionWatchTicks = motorState[motor].targetTicks;
    motorState[motor].positionDriveStartTicks = motorState[motor].targetTicks;
    motorState[motor].speedIntegral = 0.0f;
    motorState[motor].speedLastError = 0.0f;
    motorState[motor].positionIntegral = 0.0f;
    motorState[motor].positionLastError = 0.0f;
    motorState[motor].positionStartMs = 0;
    motorState[motor].positionLastMoveMs = 0;
    motorState[motor].positionPhaseStartMs = 0;
    motorState[motor].positionBrakeDuty = 0;
    motorState[motor].positionPhase = POSITION_PHASE_DRIVE;
    motorState[motor].positionHold = false;
    lastPositionLogMs[motor] = 0;
  }

  void clearManualControlState()
  {
    x1Value = y1Value = x2Value = y2Value = 0;
    Button1_value = Button2_value = 0;
    Action3_value = Action4_value = 0;
    M3_value = M4_value = M5_value = M6_value = 0;
    M3A_value = M4A_value = 0;
    joyM3TargetCentiDeg = joyM4TargetCentiDeg = 0;
    m3_integral = m4_integral = 0.0f;
    m3_lastError = m4_lastError = 0.0f;
  }

  void setMotorDuty(int motor, int duty, MotorRunMode mode)
  {
    if (motor < 1 || motor > NUM_MOTORS) return;
    duty = constrain(duty, -100, 100);
    // 閉迴路（位置/速度）即使瞬間輸出 0 也要保留其控制模式，否則 updateAngleControl
    // 的 mode==POSITION 閘門會在輸出 0 的當下變成 idle，使控制迴路從此不再被呼叫，
    // 造成保持/驅動被永久鎖死（log 實證：mode=idle、duty=0、誤差一路放大）。
    if (duty == 0 && mode != MOTOR_MODE_POSITION && mode != MOTOR_MODE_SPEED) {
      motorState[motor].mode = MOTOR_MODE_IDLE;
    } else {
      motorState[motor].mode = mode;
    }
    motorState[motor].duty = duty;
    motorCtrl.pwmSigned(motor, duty);
  }

  void stopMotorRuntime(int motor)
  {
    if (motor < 1 || motor > NUM_MOTORS) return;
    motorCtrl.stopMotor(motor);
    motorState[motor].mode = MOTOR_MODE_IDLE;
    motorState[motor].duty = 0;
    resetMotorControlState(motor);
  }

  void releaseMotorOutput(int motor)
  {
    if (motor < 1 || motor > NUM_MOTORS) return;
    motorCtrl.stopMotor(motor);
    motorState[motor].duty = 0;
  }

  void stopAllRuntime()
  {
    motorCtrl.stopAll();
    for (int motor = 1; motor <= NUM_MOTORS; motor++) {
      motorState[motor].mode = MOTOR_MODE_IDLE;
      motorState[motor].duty = 0;
      resetMotorControlState(motor);
    }
  }

  bool zeroMotorPosition(int motor)
  {
    if (motor < 1 || motor > NUM_MOTORS || !MOTOR_CAPS[motor - 1].has_encoder || !encoder) {
      return false;
    }

    motorCtrl.stopMotor(motor);
    if (motor == 3) {
      encoder->resetM3();
      m3_integral = 0.0f;
      m3_lastError = 0.0f;
    } else if (motor == 4) {
      encoder->resetM4();
      m4_integral = 0.0f;
      m4_lastError = 0.0f;
    }

    motorState[motor].mode = MOTOR_MODE_IDLE;
    motorState[motor].duty = 0;
    resetMotorControlState(motor);
    Serial.printf("[CTRL] M%d zeroed current position as 0 deg\n", motor);
    return true;
  }

  // move_by 的基準點：馬達正在定位或保持（POSITION 模式）時用「上一次的目標」，
  // 否則用目前實際位置。舊版一律用實際位置，每步停下的殘差會一路累積
  // （分度盤轉 8 次不會剛好一圈），上一步還沒走完就下一道也會少走。
  long moveByBaseTicks(int motor)
  {
    if (motorState[motor].mode == MOTOR_MODE_POSITION) return motorState[motor].targetTicks;
    return getMotorTicks(motor);
  }

  void startMotorPositionMove(int motor, long targetTicks, const char *source,
                              bool hold = false)
  {
    if (motor < 1 || motor > NUM_MOTORS || !MOTOR_CAPS[motor - 1].has_encoder || !encoder) {
      return;
    }

    unsigned long now = millis();
    long currentTicks = getMotorTicks(motor);
    MotorRuntimeState &state = motorState[motor];
    state.mode = MOTOR_MODE_POSITION;
    state.targetTicks = targetTicks;
    state.positionIntegral = 0.0f;
    state.positionLastError = 0.0f;
    state.positionStartMs = now;
    state.positionLastMoveMs = now;
    state.positionPhaseStartMs = now;
    state.positionWatchTicks = currentTicks;
    state.positionDriveStartTicks = currentTicks;
    state.positionBrakeDuty = 0;
    state.positionPhase = POSITION_PHASE_DRIVE;
    state.positionHold = hold;
    lastPositionLogMs[motor] = 0;
    Serial.printf("[%s] move_to M%d current=%ld target=%ld hold=%d\n",
                  source, motor, currentTicks, targetTicks, hold ? 1 : 0);
  }

  // 到位處理：hold=true（joy 角度模式 / move_to / move_by）進入角度保持，其餘維持原本停止行為。
  void finishOrHoldPosition(int motor, long currentTicks)
  {
    MotorRuntimeState &state = motorState[motor];
    if (!state.positionHold) {
      stopMotorRuntime(motor);
      return;
    }
    releaseMotorOutput(motor);             // 放鬆輸出（duty=0），但維持 POSITION 模式
    state.positionPhase = POSITION_PHASE_HOLD;
    state.positionStartMs = 0;             // hold 期間關閉到位逾時
    state.positionLastMoveMs = 0;          // hold 期間關閉失速保護
    state.positionWatchTicks = currentTicks;
    state.positionIntegral = 0.0f;
    state.positionLastError = 0.0f;
    Serial.printf("[HOLD] M%d entering hold at ticks=%ld\n", motor, currentTicks);
  }

  // 角度保持（主動/伺服式）：持續通電。誤差在死區內不出力（避免齒隙抖動），
  // 超出死區即依比例施力把軸夾回目標。靠的是持續閉迴路修正，不需馬驅板硬體保持功能。
  void updateMotorPositionHold(int motor, float dt)
  {
    MotorRuntimeState &state = motorState[motor];
    float tpd = ticksPerDegree();
    if (tpd <= 0.0f) return;
    if (dt <= 0.0f) dt = 0.01f;

    long currentTicks = getMotorTicks(motor);
    float errorDeg = (float)(state.targetTicks - currentTicks) / tpd;
    float absErrorDeg = fabs(errorDeg);
    bool engaged = state.duty != 0;

    // 遲滯：出力中 → 進 settle 內才放鬆；放鬆中 → 偏離超過 reengage 才出力。
    float settleBand = holdSettleDeg;
    float reengageBand = holdSettleDeg + POSITION_HOLD_REENGAGE_MARGIN;
    float exitBand = engaged ? settleBand : reengageBand;
    if (absErrorDeg <= exitBand) {
      if (engaged) releaseMotorOutput(motor);
      state.positionIntegral = 0.0f;   // anti-windup：到位即清積分
      return;
    }

    // anti-windup：誤差跨越目標（換邊）時清積分，避免反向殘留把它推過頭
    if (errorDeg * state.positionIntegral < 0.0f) {
      state.positionIntegral = 0.0f;
    }
    state.positionIntegral += errorDeg * dt;
    // 積分項限幅，使其最多能把 duty 推到上限（anti-windup）
    float ki = holdKi > 0.001f ? holdKi : 0.001f;
    float iLimit = (float)holdMaxDuty / ki;
    state.positionIntegral = constrain(state.positionIntegral, -iLimit, iLimit);

    // P 比例 + I 創爬：卡住不動時 I 持續累加，慢慢把力道頂到能破靜摩擦
    float mag = POSITION_HOLD_MIN_DUTY + POSITION_HOLD_GAIN * absErrorDeg +
                holdKi * fabs(state.positionIntegral);
    int duty = constrain((int)mag, POSITION_HOLD_MIN_DUTY, holdMaxDuty);
    int signedDuty = errorDeg > 0 ? duty : -duty;
    setMotorDuty(motor, signedDuty, MOTOR_MODE_POSITION);
  }

  void updateJoyPositionTarget(int motor, int button, int action,
                               int targetDeg, int prevButton, int prevAction,
                               int &lastTargetCentiDeg)
  {
    if (!encoder || action != 2 || button != 1) return;

    int targetCentiDeg = targetDeg * 100;
    bool justStarted = prevAction != 2 || prevButton != 1;
    bool targetChanged = targetCentiDeg != lastTargetCentiDeg;
    if (!justStarted && !targetChanged) return;

    if (justStarted) {
      zeroMotorPosition(motor);
    }
    lastTargetCentiDeg = targetCentiDeg;
    startMotorPositionMove(motor, centiDegToTicks(targetCentiDeg), "JOY", true);
  }

  void updateMeasuredRpm(int motor, unsigned long now)
  {
    if (motor < 1 || motor > NUM_MOTORS || !MOTOR_CAPS[motor - 1].has_encoder) {
      return;
    }

    long ticks = getMotorTicks(motor);
    MotorRuntimeState &state = motorState[motor];
    if (state.lastSampleMs == 0) {
      state.lastSampleMs = now;
      state.lastTicks = ticks;
      state.rpmMeas = 0.0f;
      return;
    }

    float dt = (now - state.lastSampleMs) / 1000.0f;
    if (dt < 0.02f) return;

    float tpr = ticksPerRevolution();
    if (tpr <= 0.0f) return;

    long delta = ticks - state.lastTicks;
    state.rpmMeas = (delta / tpr) * (60.0f / dt);
    state.lastTicks = ticks;
    state.lastSampleMs = now;
  }

  void updateMotorAngle(int motor, long currentTicks, long targetTicks,
                        float &integral, float &lastError, float dt)
  {
    float tpd = ticksPerDegree();
    if (tpd <= 0.0f) return;

    float errorTicks = (float)(targetTicks - currentTicks);
    float errorDeg = errorTicks / tpd;
    float absErrorDeg = fabs(errorDeg);

    // Position control needs a gentle ramp. The shared PID defaults are tuned
    // too aggressively for angle targets and can overshoot around the setpoint.
    integral = 0.0f;
    lastError = errorDeg;

    if (absErrorDeg <= 2.0f) {
      if (lastPositionLogMs[motor] != 0) {
        Serial.printf("[CTRL] M%d reached current=%ld target=%ld error=%.1f deg\n",
                      motor, currentTicks, targetTicks, errorDeg);
      }
      stopMotorRuntime(motor);
      return;
    }

    int duty = constrain((int)(10.0f + absErrorDeg * 1.4f), 10, 65);
    unsigned long now = millis();
    if (now - lastPositionLogMs[motor] >= 250) {
      lastPositionLogMs[motor] = now;
      Serial.printf("[CTRL] M%d current=%ld target=%ld error=%.1f deg duty=%d\n",
                    motor, currentTicks, targetTicks, errorDeg,
                    errorDeg > 0 ? duty : -duty);
    }
    setMotorDuty(motor, errorDeg > 0 ? duty : -duty, MOTOR_MODE_POSITION);
  }

  int positionDutyForError(float absErrorDeg) const
  {
    if (absErrorDeg > 180.0f) return 55;
    if (absErrorDeg > 90.0f) return 45;
    if (absErrorDeg > 45.0f) return 35;
    if (absErrorDeg > 18.0f) return 26;
    if (absErrorDeg > 8.0f) return 22;
    return 18;
  }

  void beginPositionBrake(int motor, unsigned long now, long currentTicks,
                          float errorDeg)
  {
    MotorRuntimeState &state = motorState[motor];
    int travelDir = state.duty > 0 ? 1 : (state.duty < 0 ? -1 : (errorDeg > 0 ? 1 : -1));
    state.positionPhase = POSITION_PHASE_BRAKE;
    state.positionPhaseStartMs = now;
    state.positionBrakeDuty = -travelDir * POSITION_BRAKE_DUTY;
    Serial.printf("[CTRL] M%d counter-brake current=%ld target=%ld error=%.1f deg duty=%d\n",
                  motor, currentTicks, state.targetTicks, errorDeg, state.positionBrakeDuty);
    setMotorDuty(motor, state.positionBrakeDuty, MOTOR_MODE_POSITION);
  }

  void updateMotorPositionMovePID(int motor, unsigned long now, float dt)
  {
    MotorRuntimeState &state = motorState[motor];
    float tpd = ticksPerDegree();
    if (tpd <= 0.0f) return;

    long currentTicks = getMotorTicks(motor);
    float errorTicks = (float)(state.targetTicks - currentTicks);
    float errorDeg = errorTicks / tpd;
    float absErrorDeg = fabs(errorDeg);

    if (state.positionStartMs != 0 && now - state.positionStartMs >= POSITION_TIMEOUT_MS) {
      Serial.printf("[PID] M%d timeout error=%.1f deg\n", motor, errorDeg);
      finishOrHoldPosition(motor, currentTicks);
      return;
    }

    if (labs(currentTicks - state.positionWatchTicks) >= POSITION_STALL_TICKS) {
      state.positionWatchTicks = currentTicks;
      state.positionLastMoveMs = now;
    } else if (state.positionLastMoveMs != 0 &&
               now - state.positionLastMoveMs >= POSITION_STALL_MS) {
      Serial.printf("[PID] M%d stalled error=%.1f deg\n", motor, errorDeg);
      finishOrHoldPosition(motor, currentTicks);
      return;
    }

    if (absErrorDeg <= posToleranceDeg) {
      Serial.printf("[PID] M%d reached error=%.1f deg\n", motor, errorDeg);
      finishOrHoldPosition(motor, currentTicks);
      return;
    }

    if (dt <= 0.0f) dt = 0.01f;
    float derivative = 0.0f;
    if (state.positionLastError != 0.0f) {
      derivative = (errorDeg - state.positionLastError) / dt;
    }
    state.positionLastError = errorDeg;
    state.positionIntegral += errorDeg * dt;

    float output = posKp * errorDeg + posKi * state.positionIntegral + posKd * derivative;
    int duty = constrain((int)fabs(output), 0, posMaxDuty);
    setMotorDuty(motor, output >= 0.0f ? duty : -duty, MOTOR_MODE_POSITION);

    if (now - lastPositionLogMs[motor] >= 250) {
      lastPositionLogMs[motor] = now;
      Serial.printf("[PID] M%d error=%.1f deg out=%.1f duty=%d\n",
                    motor, errorDeg, output, output >= 0.0f ? duty : -duty);
    }
  }

  void updateMotorPositionMove(int motor, unsigned long now, float dt)
  {
    // 角度保持與控制模式無關，兩種馬達（樂高 / 一般 PID）共用
    if (motorState[motor].positionPhase == POSITION_PHASE_HOLD) {
      updateMotorPositionHold(motor, dt);
      return;
    }
    if (posCtrlMode == POS_CTRL_LEGO) {
      updateMotorPositionMoveLego(motor, now);
    } else {
      updateMotorPositionMovePID(motor, now, dt);
    }
  }

  void updateMotorPositionMoveLego(int motor, unsigned long now)
  {
    MotorRuntimeState &state = motorState[motor];
    float tpd = ticksPerDegree();
    if (tpd <= 0.0f) return;

    long currentTicks = getMotorTicks(motor);
    float errorTicks = (float)(state.targetTicks - currentTicks);
    float errorDeg = errorTicks / tpd;
    float absErrorDeg = fabs(errorDeg);

    if (state.positionPhase == POSITION_PHASE_BRAKE) {
      if (now - state.positionPhaseStartMs < POSITION_BRAKE_MS) {
        setMotorDuty(motor, state.positionBrakeDuty, MOTOR_MODE_POSITION);
        return;
      }

      releaseMotorOutput(motor);
      state.positionPhase = POSITION_PHASE_SETTLE;
      state.positionPhaseStartMs = now;
      Serial.printf("[CTRL] M%d settle current=%ld target=%ld error=%.1f deg\n",
                    motor, currentTicks, state.targetTicks, errorDeg);
      return;
    }

    if (state.positionPhase == POSITION_PHASE_SETTLE) {
      if (now - state.positionPhaseStartMs < POSITION_SETTLE_MS) return;

      if (absErrorDeg <= POSITION_TOLERANCE_DEG) {
        Serial.printf("[CTRL] M%d reached current=%ld target=%ld error=%.1f deg\n",
                      motor, currentTicks, state.targetTicks, errorDeg);
        finishOrHoldPosition(motor, currentTicks);
        return;
      }

      state.positionPhase = POSITION_PHASE_DRIVE;
      state.positionPhaseStartMs = now;
      state.positionLastMoveMs = now;
      state.positionWatchTicks = currentTicks;
      state.positionDriveStartTicks = currentTicks;
      lastPositionLogMs[motor] = 0;
      state.positionLastError = errorDeg;
      Serial.printf("[CTRL] M%d correct current=%ld target=%ld error=%.1f deg\n",
                    motor, currentTicks, state.targetTicks, errorDeg);
    }

    if (absErrorDeg <= POSITION_DONE_DEG) {
      if (state.duty != 0) {
        beginPositionBrake(motor, now, currentTicks, errorDeg);
        return;
      }
      Serial.printf("[CTRL] M%d reached current=%ld target=%ld error=%.1f deg\n",
                    motor, currentTicks, state.targetTicks, errorDeg);
      finishOrHoldPosition(motor, currentTicks);
      return;
    }

    if (absErrorDeg <= POSITION_TOLERANCE_DEG) {
      Serial.printf("[CTRL] M%d reached current=%ld target=%ld error=%.1f deg\n",
                    motor, currentTicks, state.targetTicks, errorDeg);
      finishOrHoldPosition(motor, currentTicks);
      return;
    }

    if (state.positionStartMs != 0 && now - state.positionStartMs >= POSITION_TIMEOUT_MS) {
      Serial.printf("[CTRL] M%d timeout current=%ld target=%ld error=%.1f deg\n",
                    motor, currentTicks, state.targetTicks, errorDeg);
      finishOrHoldPosition(motor, currentTicks);
      return;
    }

    if (labs(currentTicks - state.positionWatchTicks) >= POSITION_STALL_TICKS) {
      state.positionWatchTicks = currentTicks;
      state.positionLastMoveMs = now;
    } else if (state.positionLastMoveMs != 0 &&
               now - state.positionLastMoveMs >= POSITION_STALL_MS) {
      Serial.printf("[CTRL] M%d stalled current=%ld target=%ld error=%.1f deg duty=%d\n",
                    motor, currentTicks, state.targetTicks, errorDeg, state.duty);
      finishOrHoldPosition(motor, currentTicks);
      return;
    }

    bool crossedTarget = state.duty != 0 &&
                         state.positionLastError != 0.0f &&
                         ((state.positionLastError > 0.0f && errorDeg < 0.0f) ||
                          (state.positionLastError < 0.0f && errorDeg > 0.0f));
    bool movingTowardTarget = state.duty != 0 &&
                              ((state.duty > 0 && errorDeg > 0.0f) ||
                               (state.duty < 0 && errorDeg < 0.0f));
    bool hasDrivenEnough = labs(currentTicks - state.positionDriveStartTicks) >=
                           POSITION_BRAKE_MIN_TRAVEL_TICKS;
    if (crossedTarget ||
        (movingTowardTarget && hasDrivenEnough && absErrorDeg <= POSITION_BRAKE_WINDOW_DEG)) {
      beginPositionBrake(motor, now, currentTicks, errorDeg);
      state.positionLastError = errorDeg;
      return;
    }

    int duty = positionDutyForError(absErrorDeg);
    int signedDuty = errorDeg > 0 ? duty : -duty;
    if (now - lastPositionLogMs[motor] >= 250) {
      lastPositionLogMs[motor] = now;
      Serial.printf("[CTRL] M%d current=%ld target=%ld error=%.1f deg duty=%d\n",
                    motor, currentTicks, state.targetTicks, errorDeg, signedDuty);
    }
    state.positionLastError = errorDeg;
    setMotorDuty(motor, signedDuty, MOTOR_MODE_POSITION);
  }

  void updateMotorSpeed(int motor, float dt)
  {
    MotorRuntimeState &state = motorState[motor];
    if (fabs(state.rpmCmd) < 0.01f) {
      stopMotorRuntime(motor);
      return;
    }

    // 目標斜坡：把階躍指令平滑成有限加速度的參考，前饋與 PID 都用斜坡值，
    // 避免前饋瞬間全開把馬達衝過頭（settle 拉長、超調）。
    float maxStep = SPEED_RAMP_RPM_S * dt;
    float refDelta = state.rpmCmd - state.rampedRpmCmd;
    if (refDelta > maxStep) state.rampedRpmCmd += maxStep;
    else if (refDelta < -maxStep) state.rampedRpmCmd -= maxStep;
    else state.rampedRpmCmd = state.rpmCmd;
    float ref = state.rampedRpmCmd;

    float error = ref - state.rpmMeas;
    state.speedIntegral += error * dt;
    // 抗積分飽和：限制積分對 duty 的貢獻，階躍後不會長時間爬不回來。
    if (ki > 1e-6f) {
      float intLimit = SPEED_INTEGRAL_DUTY_LIMIT / ki;
      state.speedIntegral = constrain(state.speedIntegral, -intLimit, intLimit);
    }
    float derivative = (error - state.speedLastError) / dt;
    state.speedLastError = error;

    float output = (kp * error) + (ki * state.speedIntegral) + (kd * derivative);
    if (speedFFEnabled) {
      float ff = speedFFkS + (speedFFkV * fabs(ref));
      if (ff < 0.0f) ff = 0.0f; // 低參考時負截距會讓前饋反向；夾到 0 避免起步反踢
      output += (ref >= 0.0f ? 1.0f : -1.0f) * (ff * 100.0f);
    }
    int minDuty = speedLimitToDuty(minSpeed);
    int maxDuty = speedLimitToDuty(maxSpeed);
    int duty = constrain((int)fabs(output), minDuty, maxDuty);
    setMotorDuty(motor, output >= 0 ? duty : -duty, MOTOR_MODE_SPEED);
  }

  void updateClosedLoopMotor(int motor, unsigned long now, float dt)
  {
    if (motor < 1 || motor > NUM_MOTORS || !MOTOR_CAPS[motor - 1].has_encoder) {
      return;
    }

    updateMeasuredRpm(motor, now);
    MotorRuntimeState &state = motorState[motor];
    if (state.mode == MOTOR_MODE_SPEED) {
      updateMotorSpeed(motor, dt);
    } else if (state.mode == MOTOR_MODE_POSITION) {
      updateMotorPositionMove(motor, now, dt);
    }
  }

  void sendTelemetryIfDue(unsigned long now)
  {
    if (!telemetryChannels || !sendJsonResponseCallback) return;
    if (now - lastTelemetryTime < 100) return;
    lastTelemetryTime = now;

    DynamicJsonDocument resp(768);
    resp["type"] = "telemetry";
    resp["t"] = (uint32_t)now;

    JsonArray motors = resp.createNestedArray("motors");
    for (int motor = 1; motor <= NUM_MOTORS; motor++) {
      JsonObject m = motors.createNestedObject();
      m["i"] = motor;
      m["mode"] = motorModeName(motorState[motor].mode);
      m["duty"] = motorState[motor].duty;
      if (MOTOR_CAPS[motor - 1].has_encoder) {
        m["rpm_meas"] = motorState[motor].rpmMeas;
        if (motorState[motor].mode == MOTOR_MODE_SPEED) {
          m["rpm_cmd"] = motorState[motor].rpmCmd;
        } else {
          m["rpm_cmd"] = nullptr;
        }
        m["deg"] = ticksToCentiDeg(getMotorTicks(motor));
      } else {
        m["rpm_meas"] = nullptr;
        m["rpm_cmd"] = nullptr;
        m["deg"] = nullptr;
      }
    }

    JsonArray servos = resp.createNestedArray("servos");
    for (int servo = 1; servo <= NUM_SERVOS; servo++) {
      JsonObject s = servos.createNestedObject();
      s["i"] = servo;
      s["deg"] = servoDeg[servo];
    }

    sendJsonResponseCallback(resp, telemetryChannels);
  }

  // ---- 高速擷取緩存 ----
  // 命令處理（AsyncTCP/序列情境）：只設定請求旗標，不直接動緩存。
  void handleChartBufferStart(const JsonDocument &doc) {
    uint32_t interval = doc["interval_ms"] | 20;
    if (interval < 5) interval = 5;        // 控制迴圈 ~100Hz，低於 5ms 無意義
    int m = 3;
    if (doc.containsKey("motors")) {
      JsonArrayConst arr = doc["motors"].as<JsonArrayConst>();
      if (arr.size() > 0) m = arr[0].as<int>();
    } else if (doc.containsKey("motor")) {
      m = doc["motor"] | 3;
    }
    chartBufferReqInterval = interval;
    chartBufferReqMotor = m;
    chartBufferReqChannel = replyChannel;
    chartBufferStartReq = true;
    sendOk();
  }

  void handleChartBufferStop() {
    chartBufferStopReq = true;
    sendOk();
  }

  // 以下三個方法只在 motor task（updateAngleControl）情境呼叫，獨佔緩存存取。
  void serviceChartBuffer(unsigned long now) {
    if (chartBufferStartReq) {
      chartBufferStartReq = false;
      chartBufferActive = true;
      chartBufferDumping = false;
      chartBufferOverflow = false;
      chartBufferCount = 0;
      chartBufferDumpIdx = 0;
      chartBufferIntervalMs = chartBufferReqInterval;
      chartBufferMotor = chartBufferReqMotor;
      chartBufferChannel = chartBufferReqChannel;
      chartBufferStartMs = now;
      chartBufferLastMs = now;
    }
    if (chartBufferStopReq) {
      chartBufferStopReq = false;
      if (chartBufferActive) {
        chartBufferActive = false;
        chartBufferDumping = true;
        chartBufferDumpIdx = 0;
      }
    }
    if (chartBufferDumping) {
      serviceChartBufferDump();
    }
  }

  void sampleChartBufferIfDue(unsigned long now) {
    if (!chartBufferActive) return;
    if (now - chartBufferLastMs < chartBufferIntervalMs) return;
    chartBufferLastMs = now;
    if (chartBufferCount >= kMaxChartSamples) {
      chartBufferOverflow = true;
      return;
    }
    int m = chartBufferMotor;
    ChartSample &s = chartBuffer[chartBufferCount++];
    s.t_ms = now - chartBufferStartMs;
    if (m >= 1 && m <= NUM_MOTORS && MOTOR_CAPS[m - 1].has_encoder) {
      s.rpm_meas = motorState[m].rpmMeas;
      s.rpm_cmd = (motorState[m].mode == MOTOR_MODE_SPEED) ? motorState[m].rpmCmd : 0.0f;
      s.deg_centi = ticksToCentiDeg(getMotorTicks(m));
      s.duty = motorState[m].duty;
    } else {
      s.rpm_meas = 0.0f;
      s.rpm_cmd = 0.0f;
      s.deg_centi = 0;
      s.duty = 0;
    }
  }

  void serviceChartBufferDump() {
    if (!sendJsonResponseCallback) {       // 無回傳通道 → 直接結束，別卡在 dumping
      chartBufferDumping = false;
      return;
    }
    const size_t BATCH = 8;                // 每個 ~10ms tick 最多送 8 筆，分攤 WS 佇列壓力
    size_t sent = 0;
    while (chartBufferDumpIdx < chartBufferCount && sent < BATCH) {
      ChartSample &s = chartBuffer[chartBufferDumpIdx];
      DynamicJsonDocument doc(192);
      doc["cmd"] = "chart_buffer_sample";
      doc["t_ms"] = s.t_ms;
      JsonArray motors = doc.createNestedArray("motors");
      JsonObject mo = motors.createNestedObject();
      mo["i"] = chartBufferMotor;
      mo["rpm_meas"] = s.rpm_meas;
      mo["rpm_cmd"] = s.rpm_cmd;
      mo["deg"] = s.deg_centi;
      mo["duty"] = s.duty;
      sendJsonResponseCallback(doc, chartBufferChannel);
      chartBufferDumpIdx++;
      sent++;
    }
    if (chartBufferDumpIdx >= chartBufferCount) {
      DynamicJsonDocument doc(96);
      doc["cmd"] = "chart_buffer_done";
      doc["count"] = (uint32_t)chartBufferCount;
      doc["overflow"] = chartBufferOverflow;
      sendJsonResponseCallback(doc, chartBufferChannel);
      chartBufferDumping = false;
    }
  }

  void sendOk() {
    if (!sendJsonResponseCallback) return;
    DynamicJsonDocument resp(64);
    resp["ok"] = true;
    sendJsonResponseCallback(resp, replyChannel);
  }

  void sendError(const char *err) {
    if (!sendJsonResponseCallback) return;
    DynamicJsonDocument resp(128);
    resp["ok"] = false;
    resp["err"] = err;
    sendJsonResponseCallback(resp, replyChannel);
  }

  void sendCapabilities() {
    if (!sendJsonResponseCallback) return;
    DynamicJsonDocument resp(1024);
    resp["type"] = "capabilities";
    resp["oled_ssd1306_128x32"] = true;
#if I2C_SLAVE_MODE
    const bool vision = !amb82direct::enabled() || amb82direct::ready();
#else
    const bool vision = amb82direct::ready();
#endif
    resp["amb82_vision"] = vision;
    resp["amb82_color_fresh"] = vision;
    resp["amb82_apriltag"] = vision;
    resp["amb82_objects"] = vision;
    resp["amb82_object_size"] = vision;
    resp["amb82_mode_switch"] = vision;
    resp["amb82_direct"] = amb82direct::enabled();
    if (amb82direct::enabled()) {
      resp["amb82_rx_pin"] = AMB82_UART_RX_PIN;
      resp["amb82_tx_pin"] = AMB82_UART_TX_PIN;
    }
    resp["tcs34725"] = true;
    resp["tcs34725_extended"] = true;
    resp["tcs34725_rgb"] = true;
    resp["i2c_role"] = downstreamMode ? "downstream" : (i2cOwnershipHook ? "upstream" : "idle");
    resp["schema"] = "phone_blocky/v1";
    JsonArray motors = resp.createNestedArray("motors");
    for (int i = 0; i < NUM_MOTORS; i++) {
      JsonObject m = motors.createNestedObject();
      m["id"] = i + 1;
      m["has_encoder"] = MOTOR_CAPS[i].has_encoder;
      m["label"] = String("M") + String(i + 1);
      if (MOTOR_CAPS[i].has_encoder) {
        m["ppr"] = encoderPPR;
        m["encoder_mode"] = ENCODER_MODE;
        m["ticks_per_degree"] = ticksPerDegree();
        m["gear_ratio"] = gearRatio;
      }
    }
    resp["num_servos"] = NUM_SERVOS;
    sendJsonResponseCallback(resp, replyChannel);
  }

  // 相機接線測試（USB 燒錄測試工具）。手機正在開車時只讀取，不插入測試用的駕駛值。
  void sendAmb82Link() {
    if (!sendJsonResponseCallback) return;
    if (!phoneDriving.load()) amb82direct::probe();
    driverelay::RecorderStatus camera;
    const bool online = amb82direct::recorder(camera);
    driverelay::AutoStatus autodrive;
    const bool canDrive = amb82direct::autodrive(autodrive);
    DynamicJsonDocument resp(384);
    resp["type"] = "amb82_link";
    resp["active"] = amb82direct::enabled();
    resp["stored"] = amb82direct::stored();
    resp["ready"] = amb82direct::ready();
    resp["camera"] = online;
    resp["card"] = camera.card;
    resp["drive"] = camera.drive;
    resp["fault"] = camera.error;
    resp["autodrive"] = canDrive;            // 相機程式有自動駕駛功能
    resp["auto_state"] = autodrive.state;
    resp["auto_error"] = autodrive.error;
    sendJsonResponseCallback(resp, replyChannel);
  }

  void sendMotorRead(int motor) {
    if (!sendJsonResponseCallback) return;
    if (motor < 1 || motor > NUM_MOTORS) {
      sendError("invalid_motor");
      return;
    }

    DynamicJsonDocument resp(256);
    resp["type"] = "motor_read";
    resp["motor"] = motor;
    resp["mode"] = motorModeName(motorState[motor].mode);
    resp["duty"] = motorState[motor].duty;
    if (motor >= 1 && motor <= NUM_MOTORS && MOTOR_CAPS[motor - 1].has_encoder) {
      resp["has_encoder"] = true;
      int pinA = motor == 3 ? ENCODER_M3_PIN_A : ENCODER_M4_PIN_A;
      int pinB = motor == 3 ? ENCODER_M3_PIN_B : ENCODER_M4_PIN_B;
      long ticks = getMotorTicks(motor);
      resp["pin_a"] = pinA;
      resp["pin_b"] = pinB;
      resp["a"] = digitalRead(pinA);
      resp["b"] = digitalRead(pinB);
      resp["ticks"] = ticks;
      resp["rpm_meas"] = motorState[motor].rpmMeas;
      resp["rpm_cmd"] = motorState[motor].mode == MOTOR_MODE_SPEED ? motorState[motor].rpmCmd : 0;
      resp["deg"] = (int)(ticks / ticksPerDegree());
      resp["deg_centi"] = ticksToCentiDeg(ticks);
    } else {
      resp["has_encoder"] = false;
      resp["rpm_meas"] = nullptr;
      resp["rpm_cmd"] = nullptr;
      resp["deg"] = nullptr;
      resp["deg_centi"] = nullptr;
    }
    sendJsonResponseCallback(resp, replyChannel);
  }

  bool ensureEncoderMotor(int motor)
  {
    if (motor < 1 || motor > NUM_MOTORS) {
      sendError("invalid_motor");
      return false;
    }
    if (!MOTOR_CAPS[motor - 1].has_encoder) {
      sendError("no_encoder");
      return false;
    }
    if (!encoder) {
      sendError("encoder_unavailable");
      return false;
    }
    return true;
  }

  // Direct command dispatch for new "cmd" verb format
  void executeDirectCommand(const JsonDocument &doc) {
    const char *cmd = doc["cmd"] | "";

    if (strcmp(cmd, "pwm") == 0) {
      int motor = doc["motor"] | 0;
      int duty = doc["duty"] | 0;
      if (motor >= 1 && motor <= NUM_MOTORS) {
        setMotorDuty(motor, duty, MOTOR_MODE_PWM);
        resetMotorControlState(motor);
        sendOk();
      } else {
        sendError("invalid_motor");
      }

    } else if (strcmp(cmd, "stop") == 0) {
      phoneDriveHalt.store(true);
      if (doc.containsKey("motor")) {
        int motor = doc["motor"] | 0;
        if (motor >= 1 && motor <= NUM_MOTORS) {
          stopMotorRuntime(motor);
        } else {
          stopAllRuntime();
        }
      } else {
        stopAllRuntime();
        // 搖桿頁「緊急停止」帶 program:true：連積木程式一起停，否則 loop 的下一個
        // 馬達指令會讓車子再動起來。舵機不回 90°，改為停止
        // 訊號（如同斷電），下一個角度指令才重新啟用。程式在跑時由 jsonTask 在安全點放鬆。
        if ((doc["program"] | false) && !requestProgramStop(false, true)) servoCtrl.disableOutputs();
      }
      sendOk();

    } else if (strcmp(cmd, "servo") == 0) {
      int ch = doc["ch"] | 0;
      int deg = doc["deg"] | 90;
      if (ch >= 1 && ch <= NUM_SERVOS) {
        servoDeg[ch] = constrain(deg, 0, 180);
        servoCtrl.controlServo(ch, servoDeg[ch]);
        sendOk();
      } else {
        sendError("invalid_servo");
      }

    } else if (strcmp(cmd, "ping") == 0) {
      if (!sendJsonResponseCallback) return;
      DynamicJsonDocument resp(64);
      resp["type"] = "pong";
      resp["t"] = (uint32_t)millis();
      sendJsonResponseCallback(resp, replyChannel);

    } else if (strcmp(cmd, "capabilities") == 0) {
      sendCapabilities();

    } else if (strcmp(cmd, "amb82_link") == 0) {
      sendAmb82Link();

    } else if (strcmp(cmd, "read") == 0) {
      sendMotorRead(doc["motor"] | 0);

    } else if (strcmp(cmd, "speed") == 0) {
      int motor = doc["motor"] | 0;
      if (!ensureEncoderMotor(motor)) return;
      float rpm = doc["rpm"] | 0.0f;
      if (fabs(rpm) < 0.01f) {
        stopMotorRuntime(motor);
      } else {
        MotorRuntimeState &state = motorState[motor];
        state.mode = MOTOR_MODE_SPEED;
        state.rpmCmd = rpm;
        state.rampedRpmCmd = state.rpmMeas; // 從目前實際轉速起斜坡，換速更平順
        state.speedIntegral = 0.0f;
        state.speedLastError = 0.0f;
        state.lastSampleMs = 0;
      }
      sendOk();

    } else if (strcmp(cmd, "move_to") == 0 || strcmp(cmd, "move_by") == 0) {
      int motor = doc["motor"] | 0;
      if (!ensureEncoderMotor(motor)) return;
      long centiDeg = doc["deg"] | 0;
      long targetCentiDeg = strcmp(cmd, "move_by") == 0
                                ? ticksToCentiDeg(moveByBaseTicks(motor)) + centiDeg
                                : centiDeg;
      startMotorPositionMove(motor, centiDegToTicks(targetCentiDeg), "CMD", true);
      updateAngleControl();
      sendOk();

    } else if (strcmp(cmd, "zero") == 0) {
      int motor = doc["motor"] | 0;
      if (!ensureEncoderMotor(motor)) return;
      zeroMotorPosition(motor);
      sendOk();

    } else if (strcmp(cmd, "pid") == 0 || strcmp(cmd, "apply_config") == 0) {
      // 套用參數到 RAM（不寫 NVS）。"pid" 為相容別名。
      applyConfigFromDoc(doc);
      sendOk();

    } else if (strcmp(cmd, "read_config") == 0) {
      sendConfig();

    } else if (strcmp(cmd, "write_config") == 0) {
      // 套用到 RAM 後寫入 NVS；NVS 失敗必須回報（規範 #5）
      applyConfigFromDoc(doc);
      if (saveConfigToNVS()) {
        sendOk();
      } else {
        sendError("nvs_write_failed");
      }

    } else if (strcmp(cmd, "reset_config") == 0) {
      // 還原 config.h 預設到 RAM（不動 NVS），回送新值讓介面回填
      resetConfigToDefaults();
      sendConfig();

    } else if (strcmp(cmd, "set_wifi") == 0) {
#if I2C_SLAVE_MODE
      if (const char *error = networkSettingsError()) { sendError(error); return; }
#endif
      if (const char *error = saveWifiCommand(doc)) {
        sendError(error);
      } else {
        sendOk();
#if I2C_SLAVE_MODE
        scheduleNetworkReload();
#else
        delay(500);
        ESP.restart();
#endif
      }

    } else if (strcmp(cmd, "set_name") == 0) {
#if I2C_SLAVE_MODE
      if (const char *error = networkSettingsError()) { sendError(error); return; }
#endif
      // 只寫控制板（AP）名稱後重啟
      if (strcmp(doc["adminPassword"] | "", CONFIG_ADMIN_PASSWORD) != 0) {
        sendError("bad_admin");
        return;
      }
      const char *apName = doc["apName"] | "";
      if (strlen(apName) == 0) {
        sendError("name_required");
        return;
      }
      Preferences wifiPrefs;
      if (!wifiPrefs.begin("wifi", false)) {
        sendError("nvs_open_failed");
        return;
      }
      bool ok = wifiPrefs.putString("apName", apName) != 0;
      wifiPrefs.end();
      if (ok) {
        sendOk();
#if I2C_SLAVE_MODE
        scheduleNetworkReload();
#else
        delay(500);
        ESP.restart();
#endif
      } else {
        sendError("nvs_write_failed");
      }

    } else if (strcmp(cmd, "subscribe") == 0) {
      bool on = doc["on"] | true;
      if (on) {
        telemetryChannels |= replyChannel;   // 只對訂閱來源的通道送遙測
      } else {
        telemetryChannels &= ~replyChannel;
      }
      lastTelemetryTime = 0;
      sendOk();

    } else if (strcmp(cmd, "chart_buffer_start") == 0) {
      handleChartBufferStart(doc);

    } else if (strcmp(cmd, "chart_buffer_stop") == 0) {
      handleChartBufferStop();

    } else {
      sendError("unknown_cmd");
    }
  }

public:
  // 主控經 I2C 轉送的觀測。開啟直連時只信 UART，避免兩個來源交錯覆寫。
  void receiveVision(const uint8_t *frame, int length) {
    if (amb82direct::enabled()) return;
    portENTER_CRITICAL(&visionMux);
    vision.receive(frame, length, millis());
    portEXIT_CRITICAL(&visionMux);
  }
  // AMB82 直連 UART 收到的觀測（AMB82Rx 任務呼叫）。
  void receiveDirectVision(const uint8_t *frame, int length) {
    if (!amb82direct::enabled()) return;
    portENTER_CRITICAL(&visionMux);
    vision.receive(frame, length, millis());
    portEXIT_CRITICAL(&visionMux);
  }
  uint8_t visionModeRequest() {
    portENTER_CRITICAL(&visionMux);
    if (millis() - modeRequestedAt >= 15000) requestedVisionMode = 0;
    const uint8_t mode = requestedVisionMode;
    portEXIT_CRITICAL(&visionMux);
    return mode;
  }
  void setVisionModeRequest(uint8_t mode) {
    portENTER_CRITICAL(&visionMux);
    requestedVisionMode = mode;
    modeRequestedAt = millis();
    portEXIT_CRITICAL(&visionMux);
  }
  void clearVision() {
    portENTER_CRITICAL(&visionMux);
    requestedVisionMode = 0;
    if (!amb82direct::enabled()) vision.clear();
    portEXIT_CRITICAL(&visionMux);
  }
  VisionObservation::Status visionStatus() {
    portENTER_CRITICAL(&visionMux);
    const auto status = vision.status(millis());
    portEXIT_CRITICAL(&visionMux);
    return status;
  }
  int readVision(int field, int classId) {
    portENTER_CRITICAL(&visionMux);
    int value = vision.read(field, millis(), classId);
    portEXIT_CRITICAL(&visionMux);
    return value;
  }
  CommandProcessor(MotorController &mc, ServoController &sc, PWMManager &pm)
      : motorCtrl(mc), servoCtrl(sc), encoder(nullptr), pwmMgr(pm)
  {
    x1Value = y1Value = x2Value = y2Value = 0;
    S1_value = S2_value = 90;
    Button1_value = Button2_value = 0;
    Action3_value = Action4_value = 0;
    M3_value = M4_value = M5_value = M6_value = 0;
    M3A_value = M4A_value = 0;
    if (!progMutex) progMutex = xSemaphoreCreateMutex();
  }

  CommandProcessor(MotorController &mc, ServoController &sc, EncoderHandler &eh, PWMManager &pm)
      : motorCtrl(mc), servoCtrl(sc), encoder(&eh), pwmMgr(pm)
  {
    x1Value = y1Value = x2Value = y2Value = 0;
    S1_value = S2_value = 90;
    Button1_value = Button2_value = 0;
    Action3_value = Action4_value = 0;
    M3_value = M4_value = M5_value = M6_value = 0;
    M3A_value = M4A_value = 0;
    if (!progMutex) progMutex = xSemaphoreCreateMutex();
  }

  void setSendJsonResponseCallback(void (*callback)(const DynamicJsonDocument &doc,
                                                    uint8_t channels))
  {
    sendJsonResponseCallback = callback;
  }

  // I2C 從機橋接的統計由 main.cpp 注入（CommandProcessor 不能 include
  // I2CSlaveBridge —— 後者建構時就吃 CommandProcessor&，互相 include 會循環）。
  // 沒注入（桌上模式韌體）時 hardwareTest 的 i2cStatus 會回 supported:false，
  // 網頁據此顯示「這支韌體沒有 I2C 從機功能」而不是假裝沒連上。
  void setI2cStatsProvider(void (*provider)(JsonObject &out))
  {
    i2cStatsProvider = provider;
  }

  // ── 配件控制權（AccessoryOwner.h）───────────────────────────────────
  // 會直接驅動輸出的本板網頁指令：搖桿、硬體測試的馬達／舵機／輸出、單一馬達指令。
  // 「stop」不在其中：停止永遠可以按。
  static bool localDirectCommand(const char *mode, const JsonDocument &doc)
  {
    if (strcmp(mode, "joy") == 0) return true;
    if (strcmp(mode, "hardwareTest") == 0) {
      const char *test = doc["test"] | "";
      const char *type = doc["type"] | "";
      for (const char *t : {"motorControl", "outputTest", "servoTest", "amb82Mode"}) {
        if (strcmp(test, t) == 0 || strcmp(type, t) == 0) return true;
      }
      return false;
    }
    if (*mode) return false;
    const char *cmd = doc["cmd"] | "";
    for (const char *c : {"pwm", "servo", "move_to", "move_by", "speed", "zero",
                          "digitalWrite", "analogWrite"}) {
      if (strcmp(cmd, c) == 0) return true;
    }
    return false;
  }

  // 搖桿頁每秒送很多筆，拒絕訊息每秒最多回一次，避免洗版。
  void noteDirectCommandRejected(const char *reason)
  {
    static uint32_t lastNotice = 0;
    const uint32_t now = millis();
    if (lastNotice && now - lastNotice < 1000) return;
    lastNotice = now;
    sendError(reason);
  }

  // 由 I2CSlaveBridge（主迴圈）在控制權換人時呼叫。
  void accessoryOwnerChanged(bool toHost)
  {
    panelInputs.reset(externalFunctions_);
    if (toHost) {
      pendingSysId.store(SysIdRequest{});
      if (sysIdActive) stopSysId();
      // 本板網頁的搖桿值歸零；沒有程式在跑時，停下本板網頁驅動中的馬達。
      x1Value = y1Value = x2Value = y2Value = 0;
      Button1_value = Button2_value = 0;
      Action3_value = Action4_value = 0;
      M3_value = M4_value = 0;
      M3A_value = M4A_value = 0;
      stopAllRuntime();
    } else {
      // 主控交還或失聯：停下主控驅動中的馬達；學生的程式照常執行，舵機維持角度。
      stopAllRuntime();
    }
    Serial.printf("[ACCESSORY] owner -> %s\n", toHost ? "host" : "local");
  }

  // ── I2C 從機橋接介面（docs/i2c_slave_sdd.md §8.1）─────────────────────
  // 這組方法一律由 jsonTask（主迴圈）呼叫，**不得**在 I2C callback 內執行——
  // 底層的 startMotorPositionMove / zeroMotorPosition 會 Serial.printf，而
  // callback 跑在會被 WiFi 搶佔的 i2c_slave_task 上（SDD §7.1）。
  // I2CSlaveBridge 負責在 callback 內解析並排隊，於此處落地執行。
  // 全部不產生 JSON 回應：I2C 的回應走 txBuffer_，與 WS/Serial 通道無關。

  void i2cSetPwm(int motor, int duty)
  {
    if (motor < 1 || motor > NUM_MOTORS) return;
    setMotorDuty(motor, duty, MOTOR_MODE_PWM);
    resetMotorControlState(motor);
  }

  void i2cSetSpeed(int motor, float rpm)
  {
    if (motor < 1 || motor > NUM_MOTORS) return;
    if (!MOTOR_CAPS[motor - 1].has_encoder || !encoder) return;
    if (fabs(rpm) < 0.01f) {
      stopMotorRuntime(motor);
      return;
    }
    // 與 executeDirectCommand 的 "speed" 分支保持同一組初始化，避免兩條
    // 入口對同一顆馬達產生不同的起步行為。
    MotorRuntimeState &state = motorState[motor];
    state.mode = MOTOR_MODE_SPEED;
    state.rpmCmd = rpm;
    state.rampedRpmCmd = state.rpmMeas;
    state.speedIntegral = 0.0f;
    state.speedLastError = 0.0f;
    state.lastSampleMs = 0;
  }

  void i2cMoveToDeg(int motor, float deg)
  {
    if (motor < 1 || motor > NUM_MOTORS) return;
    if (!MOTOR_CAPS[motor - 1].has_encoder || !encoder) return;
    // I2C 線上是 float 度；內部一律走「度×100」定點（SDD §5）。
    const long centiDeg = (long)lroundf(deg * 100.0f);
    startMotorPositionMove(motor, centiDegToTicks(centiDeg), "I2C", true);
    updateAngleControl();
  }

  void i2cSetMode(int motor, uint8_t mode)
  {
    if (motor < 1 || motor > NUM_MOTORS) return;
    switch (mode) {
      case 0: // IDLE
        stopMotorRuntime(motor);
        break;
      case 1: { // SPEED：備妥速度環，實際轉速由後續 0x11 給定
        if (!MOTOR_CAPS[motor - 1].has_encoder || !encoder) return;
        MotorRuntimeState &state = motorState[motor];
        state.mode = MOTOR_MODE_SPEED;
        state.rpmCmd = 0.0f;
        state.rampedRpmCmd = state.rpmMeas;
        state.speedIntegral = 0.0f;
        state.speedLastError = 0.0f;
        state.lastSampleMs = 0;
        break;
      }
      case 2: // POSITION：以當前角度為目標進入保持
        if (!MOTOR_CAPS[motor - 1].has_encoder || !encoder) return;
        startMotorPositionMove(motor, getMotorTicks(motor), "I2C", true);
        break;
      default:
        break;
    }
  }

  void i2cStopMotor(int motor)
  {
    if (motor < 1 || motor > NUM_MOTORS) return;
    stopMotorRuntime(motor);
  }

  // 主機的緊急停止：停致動器，並且連積木程式一起停掉（舊版只停馬達，
  // 程式的下一個動作指令會讓馬達再動起來）。
  void i2cStopAll() {
    stopAllRuntime();
    requestProgramStop();
  }

  // 要求停止積木程式：排入一支「空程式」，等同網頁按「停止」。各層 delay／迴圈看到
  // pendingProgram 立即跳出，jsonTask 安全點套用時走 resetActuators()（停致動器、舵機回 90°、
  // 清空程式）。不在此直接清向量——呼叫端可能正在程式執行中（programServiceHook）。
  // 沒有程式在跑、也沒有待套用的程式時不做事，避免舵機無故回 90°。
  // 對外功能表（pendingDeclarations）不動：停止程式不該讓主機看到功能表改版。
  // releaseServos：舵機不回 90°，改為停止訊號。回傳是否真的排入了停止。
  bool requestProgramStop(bool phaseOnly = false, bool releaseServos = false) {
    if (phaseOnly) {
      phaseCancelled = true;
      autoPending = false;
      stopAllRuntime();
      memset(axes, 0, sizeof(axes));
      return false;
    }
    if (progMutex) xSemaphoreTake(progMutex, portMAX_DELAY);
    const bool running = !setupCommands.empty() || !loopCommands.empty();
    const bool stopping = phased || running || pendingProgram;
    if (stopping) {
      pendingPhased = false;
      pendingRunId = 0;
      pendingSetupCommands.clear();
      pendingLoopCommands.clear();
      pendingProcedures.clear();
      pendingDeclarations.clear();
      pendingDeclarationsValid = false;
      pendingReleaseServos = releaseServos;
      pendingDownstreamMode = downstreamMode; // STOP preserves bus ownership; no surprise reconnection
      pendingProgram = true;
    }
    if (progMutex) xSemaphoreGive(progMutex);
    return stopping;
  }

  void i2cZero(int motor)
  {
    if (motor < 1 || motor > NUM_MOTORS) return;
    zeroMotorPosition(motor);
  }

  void i2cSetServo(int ch, int deg)
  {
    if (ch < 1 || ch > NUM_SERVOS) return;
    servoDeg[ch] = constrain(deg, 0, 180);
    servoCtrl.controlServo(ch, servoDeg[ch]);
  }

  // ── 唯讀快照（此組**允許**在 I2C callback 內呼叫）────────────────────
  // 純記憶體讀取，無 Serial、無 heap、無硬體 I/O。狀態回報命令
  // （0x26 / 0x27 / 0x62）需要同步回應，不能走延後佇列。

  struct I2CMotorSnapshot {
    uint8_t mode;      // 0=idle 1=speed 2=position（對齊 motorControl）
    int16_t posDeg;
    int16_t targetDeg;
    int16_t rpm;
    int16_t targetRpm;
    uint8_t flags;
  };

  bool i2cGetMotorSnapshot(int motor, I2CMotorSnapshot &out) const
  {
    if (motor < 1 || motor > NUM_MOTORS) return false;
    const MotorRuntimeState &state = motorState[motor];

    switch (state.mode) {
      case MOTOR_MODE_SPEED:    out.mode = 1; break;
      case MOTOR_MODE_POSITION: out.mode = 2; break;
      // motorControl 的 I2C 模式列舉只有 idle/speed/position 三態，
      // 本板的 PWM 模式在線上併入 idle 回報。
      default:                  out.mode = 0; break;
    }

    out.posDeg = clampToInt16(ticksToCentiDeg(getMotorTicks(motor)) / 100);
    out.targetDeg = clampToInt16(ticksToCentiDeg(state.targetTicks) / 100);
    out.rpm = clampToInt16((long)lroundf(state.rpmMeas));
    out.targetRpm = clampToInt16((long)lroundf(state.rpmCmd));
    // 本板無 estop / 堵轉偵測，旗標恆為 0（motorControl 用 bit0/bit1）。
    out.flags = 0;
    return true;
  }

  int i2cGetServoDeg(int ch) const
  {
    if (ch < 1 || ch > NUM_SERVOS) return 0;
    return servoDeg[ch];
  }

  // jsonTask 專用：在迴圈安全點套用 staging 程式。只有此任務會動 active 向量，
  // 因此 swap 後的執行（含長時間 delay）完全無跨任務競爭。
  uint8_t accessoryProgramState() const { return programState.load(); }

  // ── 手機開車頁（PhoneDriveSocket.h）─────────────────────────────────
  // 開車期間其他網頁與序列埠的直接操控暫停，停止命令照常有效。
  const char *phoneDriveBlockedBy(bool serialMode)
  {
    if (accessoryOwner().hostOwns() || hostPhaseOwnsOutputs()) return "host";
    if (pendingProgram || setupRunning.load() || programState.load()) return "program";
    if (serialMode) return "serial";
    return sysIdActive ? "tuning" : nullptr;
  }
  void setPhoneDriving(bool on) { phoneDriving.store(on); }
  // 開車時，別的網頁（積木、搖桿）關閉或逾時只停它自己開的馬達，不能把手機開的車停下。
  // 開車頁有自己的 0.5 秒斷線停車；別的網頁按下「停止」仍會停車。回傳 false 代表沒有人在開車。
  bool closeOtherPage()
  {
    if (!phoneDriving.load()) return false;
    otherPageClosed.store(true);
    return true;
  }
  bool takeOtherPageClosed() { return otherPageClosed.exchange(false); }
  bool takePhoneDriveHalt() { return phoneDriveHalt.exchange(false); }

  void applyPendingProgramIfAny()
  {
    if (!pendingProgram) return;

    std::vector<BlocklyCommand> incomingSetup, incomingLoop;
    std::vector<BlocklyProcedure> incomingProcedures;
    std::vector<BlocklyFunctions::Declaration> incomingDecls;
    bool haveDecls = false;
    bool incomingDownstream = false;
    if (progMutex) xSemaphoreTake(progMutex, portMAX_DELAY);
    if (!pendingProgram) {            // 上鎖後再確認一次（雙重檢查）
      if (progMutex) xSemaphoreGive(progMutex);
      return;
    }
    const uint32_t runId = pendingRunId;
    programState.store(0);
    panelInputs.reset(externalFunctions_);
    const bool wasPhased = phased;
    phased = pendingPhased;
    incomingSetup.swap(pendingSetupCommands);   // 快速搬出，鎖只持有極短時間
    incomingLoop.swap(pendingLoopCommands);
    incomingProcedures.swap(pendingProcedures);
    incomingDecls.swap(pendingDeclarations);
    haveDecls = pendingDeclarationsValid;
    incomingDownstream = pendingDownstreamMode;
    const bool releaseServos = pendingReleaseServos;
    pendingReleaseServos = false;
    pendingDeclarationsValid = false;
    pendingProgram = false;
    if (progMutex) xSemaphoreGive(progMutex);

    setVisionModeRequest(0);
    amb82direct::forgetMode();
    if (phased || wasPhased) {
      cancelPhaseOutputs();
      if (wasPhased && !phased && !haveDecls) haveDecls = true; // Retire system slots on editor STOP.
      lease = {};
      threeBoardPhase=manualPractice=false;
      phaseZeroMask = -1;
      publishPhase();
    }
    if (incomingDownstream != downstreamMode) {
      stopAllRuntime();
      if (downstreamMode) {
        oledDisplay.end();
        colorSensor.reset();
        peripheralBus.end();
      }
      if (i2cOwnershipHook) i2cOwnershipHook(incomingDownstream);
      downstreamMode = incomingDownstream;
      sendCapabilities();
    }
    if (!incomingSetup.empty() || !incomingLoop.empty()) colorSensor.defaults();
    oledErrorReported = false;
    colorErrorReported = false;

    // 對外功能表在安全點套用，I2C callback 讀取有版本的描述快照。
    if (haveDecls || !incomingSetup.empty() || !incomingLoop.empty()) panelDirectoryCurrent_ = haveDecls;
    if (haveDecls && externalFunctions_) {
      const uint8_t n = static_cast<uint8_t>(
          incomingDecls.size() > BlocklyFunctions::kMaxFunctions
              ? BlocklyFunctions::kMaxFunctions
              : incomingDecls.size());
      if (externalFunctions_->applyDeclarations(incomingDecls.data(), n)) {
        accessoryOwner().takeZeroOnLoss(); // 整張表已歸零，舊槽位的斷線清理不可套在新程式上。
        // 只有真的變了才寫 NVS，重跑同一支程式不會消耗寫入次數。
        ProgramStore::setGeneration(externalFunctions_->generation());
        Serial.printf("[PROG] 對外功能表更新: count=%u gen=%u\n",
                      externalFunctions_->count(),
                      externalFunctions_->generation());
      }
    }

    setupCommands.swap(incomingSetup);          // 舊程式落到 incoming*，離開作用域即釋放
    loopCommands.swap(incomingLoop);
    procedures.swap(incomingProcedures);
    runtimeVariables.clear();
    memset(pullupPins, 0, sizeof(pullupPins));
    plotClockCount = 0;
    clearManualControlState();
    if (phased) {
      programState.store(2);
    } else if (setupCommands.empty() && loopCommands.empty()) {
      resetActuators(releaseServos);            // 空程式 = 停止程式：停所有致動器
    } else {
      setupRunning.store(true);
      executeSetupCommands();
      setupRunning.store(false);
      if (!pendingProgram && !loopCommands.empty()) programState.store(1);
    }
    if (runId && !pendingProgram && sendJsonResponseCallback) {
      DynamicJsonDocument ack(192);
      ack["type"] = "program_applied";
      ack["run_id"] = runId;
      ack["state"] = accessoryProgramState();
      sendJsonResponseCallback(ack, Comm::CH_WS);
    }
  }

  void resetWaitingForResponse()
  {
    waitingForResponse = false;
  }

  // 開機時把「已存檔程式」的對外功能表載回來。
  //
  // **刻意不受 autorun 開關影響**（autorun 預設是關的）。功能表是「這支存好的
  // 程式對主機提供什麼」的宣告，屬於程式的一部分，不是「程式正在跑」的狀態。
  // 若綁在 autorun 上，學生存好檔、主機儀表板長出元件，之後只要一斷電，
  // 元件就全部消失、必須有人回到模組網頁按執行——那正好打死本契約的核心場景
  // （SDD §1「完全不用電腦」）。
  //
  // 直接套用而非走 staging：staging 會連 setup/loop 一起換掉（等於清空程式）。
  // 呼叫點在 setup() 內、jsonTask 尚未啟動，I2C callback 對這張表只做唯讀快照，
  // 因此直接寫入是安全的。
  void loadStoredFunctionTable() {
    if (!externalFunctions_) return;
    if (!ProgramStore::exists()) return;
    const String json = ProgramStore::loadJson();
    if (json.length() == 0) return;

    StaticJsonDocument<128> filter;
    filter["phaseKit"] = true;
    filter["functions"] = true;
    DynamicJsonDocument doc(8192);
    if (deserializeJson(doc, json, DeserializationOption::Filter(filter)) != DeserializationError::Ok) {
      Serial.println("[FUNC] 已存檔程式解析失敗，略過對外功能表");
      return;
    }
    // The phase program is always staged at boot, including its reserved table.
    if (doc["phaseKit"] == 1) return;
    if (!doc.containsKey("functions") || !doc["functions"].is<JsonArrayConst>()) {
      return; // 舊版存檔沒有這個欄位，正常
    }

    std::vector<BlocklyFunctions::Declaration> decls;
    if (!readDirectory(doc["functions"], decls)) return;

    const uint8_t n = static_cast<uint8_t>(
        decls.size() > BlocklyFunctions::kMaxFunctions
            ? BlocklyFunctions::kMaxFunctions
            : decls.size());
    // 表若與 NVS 還原的 gen 相符就不會 bump，主機的快取因此跨重開機仍然有效。
    if (externalFunctions_->applyDeclarations(decls.data(), n)) {
      ProgramStore::setGeneration(externalFunctions_->generation());
    }
    Serial.printf("[FUNC] 由已存檔程式還原：count=%u gen=%u\n",
                  externalFunctions_->count(), externalFunctions_->generation());
  }

  // 由 main.cpp 注入：程式執行中（delay、迴圈、頂層 loop 的指令之間）約每 10ms 呼叫一次。
  void setProgramServiceHook(void (*hook)()) { programServiceHook = hook; }

  // 由 main.cpp 注入 I2CSlaveBridge 的功能註冊表。
  // 用注入而非直接 include I2CSlaveBridge：後者建構時就吃 CommandProcessor&，
  // 反向 include 會造成循環相依。BlocklyFunctions.h 本身無依賴，可安全引用。
  void setI2cOwnershipHook(void (*hook)(bool)) { i2cOwnershipHook = hook; }

  LocalPanelInputs panelInputs;
  BlocklyFunctions *panelFunctions() { return externalFunctions_; }
  unsigned panelFunctionCount() const {
    if (!externalFunctions_ || !panelDirectoryCurrent_) return 0;
    const unsigned count = externalFunctions_->count();
    return phased && count > 8 ? 8 : count;
  }
  void setExternalFunctions(BlocklyFunctions *functions) {
    externalFunctions_ = functions;
    if (externalFunctions_) {
      // gen 是功能表的版本，而功能表持久化在 NVS，所以 gen 也要還原，
      // 否則每次重開機主機都會看到「改版了」而白讀一次 0x64。
      externalFunctions_->setGeneration(ProgramStore::generation());
    }
  }

  void setPIDGains(float p, float i, float d)
  {
    kp = p;
    ki = i;
    kd = d;
    m3_integral = m4_integral = 0;
    for (int motor = 1; motor <= NUM_MOTORS; motor++) {
      motorState[motor].speedIntegral = 0.0f;
      motorState[motor].speedLastError = 0.0f;
      motorState[motor].positionIntegral = 0.0f;
      motorState[motor].positionLastError = 0.0f;
    }
  }

  void setSpeedLimits(int minS, int maxS)
  {
    minSpeed = minS;
    maxSpeed = maxS;
  }

  void getPIDGains(float &p, float &i, float &d, int &minS, int &maxS)
  {
    p = kp;
    i = ki;
    d = kd;
    minS = minSpeed;
    maxS = maxSpeed;
  }

  void setSpeedFeedForward(bool enabled, float kS, float kV, float kA)
  {
    speedFFEnabled = enabled;
    speedFFkS = constrain(kS, 0.0f, 1.0f);
    speedFFkV = constrain(kV, 0.0f, 1.0f);
    speedFFkA = constrain(kA, 0.0f, 1.0f);
    resetControlIntegrals();
  }

  void getSpeedFeedForward(bool &enabled, float &kS, float &kV, float &kA)
  {
    enabled = speedFFEnabled;
    kS = speedFFkS;
    kV = speedFFkV;
    kA = speedFFkA;
  }

  void setMotorHardwareParams(float ratio, float ppr, int encPos)
  {
    gearRatio = ratio;
    encoderPPR = ppr;
    encoderPos = encPos;
  }

  void getMotorHardwareParams(float &ratio, float &ppr, int &encPos)
  {
    ratio = gearRatio;
    ppr = encoderPPR;
    encPos = encoderPos;
  }

  void setPosCtrlMode(int mode) { posCtrlMode = mode; }
  int getPosCtrlMode() const { return posCtrlMode; }

  void setPositionPIDParams(float pkp, float pki, float pkd, int maxDuty, float tolerance)
  {
    posKp = pkp; posKi = pki; posKd = pkd;
    posMaxDuty = maxDuty; posToleranceDeg = tolerance;
    for (int m = 1; m <= NUM_MOTORS; m++) {
      motorState[m].positionIntegral = 0.0f;
      motorState[m].positionLastError = 0.0f;
    }
  }

  void getPositionPIDParams(float &pkp, float &pki, float &pkd, int &maxDuty, float &tolerance)
  {
    pkp = posKp; pki = posKi; pkd = posKd;
    maxDuty = posMaxDuty; tolerance = posToleranceDeg;
  }

  // 角度保持參數（settle 死區 / 創爬 KI / 夾持上限）
  void setHoldParams(float settleDeg, float ki, int maxDuty)
  {
    holdSettleDeg = constrain(settleDeg, 0.2f, 10.0f);
    holdKi = constrain(ki, 0.0f, 50.0f);
    holdMaxDuty = constrain(maxDuty, 10, 100);
    for (int m = 1; m <= NUM_MOTORS; m++) {
      motorState[m].positionIntegral = 0.0f;
    }
  }

  void getHoldParams(float &settleDeg, float &ki, int &maxDuty)
  {
    settleDeg = holdSettleDeg; ki = holdKi; maxDuty = holdMaxDuty;
  }

  bool requestSysId(int motor, int voltage, bool start) {
    if (start && (accessoryOwner().hostOwns() || motor < 3 || motor > 4 || !encoder)) return false;
#if I2C_SLAVE_MODE
    pendingSysId.store({static_cast<int16_t>(constrain(voltage,-255,255)),
                        static_cast<uint8_t>(motor), !start});
#else
    if (start) startSysId(motor,voltage);
    else stopSysId();
#endif
    return true;
  }

  void startSysId(int motor, int voltage)
  {
    if (motor < 3 || motor > 4 || !encoder) return;
    sysIdActive = true;
    sysIdMotor = motor;
    sysIdVoltage = constrain(voltage, -255, 255);
    sysIdStartTime = millis();
    lastSysIdLogTime = 0;
    sysIdPointCount = 0;
    encoder->reset();
  }

  void stopSysId()
  {
    if (sysIdMotor >= 1 && sysIdMotor <= NUM_MOTORS) {
      stopMotorRuntime(sysIdMotor);
    }
    sysIdActive = false;
  }

  String getSysIdResultsJson()
  {
    DynamicJsonDocument doc(2048);
    JsonArray results = doc.createNestedArray("results");
    for (int i = 0; i < sysIdPointCount; i++) {
      JsonObject point = results.createNestedObject();
      point["t"] = sysIdBuffer[i].time;
      point["v"] = sysIdBuffer[i].ticks;
    }
    String output;
    serializeJson(doc, output);
    return output;
  }

  void handleHardwareTest(const JsonDocument &doc)
  {
    if (downstreamMode) {
      for (const char *key : {"gpio", "pin", "trig", "echo"}) {
        if (!doc[key].isNull()) {
          int pin = parseIntOrString(doc[key], -1);
          if (pin == I2C_SLAVE_SDA_PIN || pin == I2C_SLAVE_SCL_PIN) {
            sendError("i2c_role_conflict");
            return;
          }
        }
      }
    }
    const char *type = doc["type"] | "";
    const char *test = doc["test"] | "";
    // AMB82 直連開啟時，UART2 腳位（含類比讀取預設的 GPIO32）不能被檢測改成 GPIO。
    if (amb82direct::enabled()) {
      bool blocked = (strcmp(test, "analogReading") == 0 || strcmp(type, "analogReading") == 0) &&
                     doc["gpio"].isNull() && amb82direct::ownsPin(USER_ANALOG_INPUT_PIN);
      for (const char *key : {"gpio", "pin", "trig", "echo"})
        if (!doc[key].isNull() && amb82direct::ownsPin(parseIntOrString(doc[key], -1))) blocked = true;
      if (blocked) {
        sendError("amb82_uart_conflict");
        return;
      }
    }

    if (strcmp(test, "motorControl") == 0 || strcmp(type, "motorControl") == 0)
    {
      const char *motor = doc["motor"] | "";
      int speed = doc["speed"] | 0;
      if (strcmp(motor, "M1") == 0) {
        motorCtrl.controlMotor(1, speed > 0 ? 'F' : (speed < 0 ? 'B' : 'R'), abs(speed));
      } else if (strcmp(motor, "M2") == 0) {
        motorCtrl.controlMotor(2, speed > 0 ? 'F' : (speed < 0 ? 'B' : 'R'), abs(speed));
      } else if (strcmp(motor, "M3") == 0) {
        motorCtrl.controlMotor(3, speed > 0 ? 'F' : (speed < 0 ? 'B' : 'R'), abs(speed));
      } else if (strcmp(motor, "M4") == 0) {
        motorCtrl.controlMotor(4, speed > 0 ? 'F' : (speed < 0 ? 'B' : 'R'), abs(speed));
      }
    } else if (strcmp(test, "servoTest") == 0 || strcmp(type, "servoTest") == 0) {
      int ch = doc["servo"] | (doc["ch"] | 1);
      int angle = doc["angle"] | (doc["deg"] | 90);
      angle = constrain(angle, 0, 180);
      if (ch == 1 || ch == 2) {
        servoDeg[ch] = angle;
        servoCtrl.controlServo(ch, angle);
      }
      if (sendJsonResponseCallback) {
        DynamicJsonDocument responseDoc(256);
        responseDoc["type"] = "servoAck";
        responseDoc["servo"] = ch;
        responseDoc["angle"] = angle;
        responseDoc["timestamp"] = millis();
        sendJsonResponseCallback(responseDoc, replyChannel);
      }
    } else if (strcmp(test, "encoderReading") == 0 || strcmp(type, "encoderReading") == 0) {
      const char *motor = doc["motor"] | "M3";
      bool doReset = doc["reset"] | false;
      long ticks = 0;
      if (strcmp(motor, "M4") == 0) {
        if (doReset && encoder) encoder->resetM4();
        ticks = encoder ? encoder->getM4Ticks() : 0;
      } else {
        if (doReset && encoder) encoder->resetM3();
        ticks = encoder ? encoder->getM3Ticks() : 0;
      }
      if (sendJsonResponseCallback) {
        DynamicJsonDocument responseDoc(256);
        responseDoc["type"] = "encoderValue";
        responseDoc["motor"] = motor;
        responseDoc["ticks"] = ticks;
        responseDoc["deg"] = ticks / ticksPerDegree();
        responseDoc["timestamp"] = millis();
        sendJsonResponseCallback(responseDoc, replyChannel);
      }
    } else if (strcmp(test, "buttonReading") == 0 || strcmp(type, "buttonReading") == 0) {
      int gpio = doc["gpio"] | USER_LEGO_BUTTON_PIN;
      pinMode(gpio, INPUT_PULLUP);
      int value = digitalRead(gpio);
      if (sendJsonResponseCallback) {
        DynamicJsonDocument responseDoc(256);
        responseDoc["type"] = "buttonData";
        responseDoc["gpio"] = gpio;
        responseDoc["value"] = value;
        responseDoc["timestamp"] = millis();
        sendJsonResponseCallback(responseDoc, replyChannel);
      }
    } else if (strcmp(test, "digitalReading") == 0 || strcmp(type, "digitalReading") == 0) {
      int gpio = doc["gpio"] | USER_DIGITAL_INPUT_PIN;
      pinMode(gpio, INPUT);
      int value = digitalRead(gpio);
      if (sendJsonResponseCallback) {
        DynamicJsonDocument responseDoc(256);
        responseDoc["type"] = "digitalValue";
        responseDoc["gpio"] = gpio;
        responseDoc["value"] = value;
        responseDoc["timestamp"] = millis();
        sendJsonResponseCallback(responseDoc, replyChannel);
      }
    } else if (strcmp(test, "analogReading") == 0 || strcmp(type, "analogReading") == 0) {
      int gpio = doc["gpio"] | USER_ANALOG_INPUT_PIN;
      int value = analogRead(gpio);
      if (sendJsonResponseCallback) {
        DynamicJsonDocument responseDoc(256);
        responseDoc["type"] = "analogValue";
        responseDoc["gpio"] = gpio;
        responseDoc["value"] = value;
        responseDoc["timestamp"] = millis();
        sendJsonResponseCallback(responseDoc, replyChannel);
      }
    } else if (strcmp(test, "ultrasonicReading") == 0 || strcmp(type, "ultrasonicReading") == 0) {
      int trigPin = doc["trig"] | USER_ULTRASONIC_TRIG_PIN;
      int echoPin = doc["echo"] | USER_ULTRASONIC_ECHO_PIN;
      pinMode(trigPin, OUTPUT);
      pinMode(echoPin, INPUT);
      digitalWrite(trigPin, LOW);
      delayMicroseconds(2);
      digitalWrite(trigPin, HIGH);
      delayMicroseconds(10);
      digitalWrite(trigPin, LOW);
      long duration = pulseIn(echoPin, HIGH, 30000);
      float distance = duration == 0 ? -1.0f : (duration * 0.034f) / 2.0f;
      if (sendJsonResponseCallback) {
        DynamicJsonDocument responseDoc(256);
        responseDoc["type"] = "ultrasonicDistance";
        responseDoc["trig"] = trigPin;
        responseDoc["echo"] = echoPin;
        responseDoc["duration"] = duration;
        responseDoc["distance"] = distance;
        responseDoc["timestamp"] = millis();
        sendJsonResponseCallback(responseDoc, replyChannel);
      }
    } else if (strcmp(test, "outputTest") == 0 || strcmp(type, "outputTest") == 0) {
      // 數位輸出 / PWM 輸出。Blockly 的「數位寫入」(預設 GPIO2) 與「類比寫入」
      // (預設 GPIO26) 走的就是這條路徑，在此之前硬體檢測完全沒有驗證過輸出方向。
      int gpio = doc["gpio"] | USER_ULTRASONIC_TRIG_PIN;
      int value = doc["value"] | 0;
      const char *mode = doc["pinMode"] | "digital";
      const bool pwm = strcmp(mode, "pwm") == 0;

      if (!isUserOutputPin(gpio)) {
        // 板子自己佔用的腳位（AFMotor 595、馬達 PWM、舵機、編碼器）絕不能被
        // 這裡改寫：硬體檢測頁誤填一個腳位就讓馬達失控，是最糟的失敗模式。
        sendError("pin_not_allowed");
        return;
      }
      if (pwm) {
        pwmMgr.dynamicAnalogWrite(gpio, constrain(value, 0, 255));
      } else {
        pinMode(gpio, OUTPUT);
        CompetitionGate::noteDigitalOutput(gpio);
        digitalWrite(gpio, value ? HIGH : LOW);
      }
      if (sendJsonResponseCallback) {
        DynamicJsonDocument responseDoc(256);
        responseDoc["type"] = "outputAck";
        responseDoc["gpio"] = gpio;
        responseDoc["pinMode"] = pwm ? "pwm" : "digital";
        responseDoc["value"] = pwm ? constrain(value, 0, 255) : (value ? 1 : 0);
        responseDoc["timestamp"] = millis();
        sendJsonResponseCallback(responseDoc, replyChannel);
      }
    } else if (strcmp(test, "i2cStatus") == 0 || strcmp(type, "i2cStatus") == 0) {
      if (!sendJsonResponseCallback) return;
      DynamicJsonDocument responseDoc(384);
      responseDoc["type"] = "i2cStatus";
      responseDoc["timestamp"] = millis();
      if (i2cStatsProvider) {
        responseDoc["supported"] = true;
        JsonObject out = responseDoc.createNestedObject("stats");
        i2cStatsProvider(out);
      } else {
        responseDoc["supported"] = false;   // 桌上模式韌體沒有從機功能
      }
      sendJsonResponseCallback(responseDoc, replyChannel);
    } else if (strcmp(test, "amb82Status") == 0 || strcmp(type, "amb82Status") == 0) {
      sendAmb82Status();
    } else if (strcmp(test, "amb82Mode") == 0 || strcmp(type, "amb82Mode") == 0) {
      // 只切換相機的辨識模式，不動馬達。和積木「AMB82 切換辨識模式」走同一條路徑。
      const char *set = doc["set"] | "";
      const int wanted = strcmp(set, "color") == 0 ? 1 : strcmp(set, "apriltag") == 0 ? 2 :
                         strcmp(set, "objects") == 0 ? 3 : 0;
      if (!wanted) { sendError("invalid_mode"); return; }
      if (pendingProgram || setupRunning.load() || programState.load()) { sendError("program_running"); return; }
      switchVisionMode(uint8_t(wanted));
    }
  }

  // 直連時直接從 UART2 送給相機；從機版沒開直連時，登記給主控的 0x69 輪詢轉送。
  void switchVisionMode(uint8_t mode)
  {
    if (amb82direct::enabled()) amb82direct::requestMode(mode);
#if I2C_SLAVE_MODE
    else setVisionModeRequest(mode);
#endif
  }

  // 硬體檢測頁的「AMB82 相機」：來源、目前模式、有沒有看到目標和讀值。
  void sendAmb82Status()
  {
    if (!sendJsonResponseCallback) return;
    const auto status = visionStatus();
    driverelay::RecorderStatus recorder;
    driverelay::AutoStatus autodrive;
    DynamicJsonDocument out(512);
    out["type"] = "amb82Status";
    out["active"] = amb82direct::enabled();
    out["stored"] = amb82direct::stored();
    out["ready"] = amb82direct::ready();
#if I2C_SLAVE_MODE
    out["relay"] = !amb82direct::enabled();
#else
    out["relay"] = false;
#endif
    // 錄影與自動駕駛是另一支相機程式，不送辨識結果
    out["recorder"] = amb82direct::recorder(recorder);
    out["autodrive"] = amb82direct::autodrive(autodrive);
    out["found"] = status.found;
    switch (status.mode) {
      case VisionObservation::Mode::Waiting: out["mode"] = "waiting"; break;
      case VisionObservation::Mode::Stale: out["mode"] = "stale"; break;
      case VisionObservation::Mode::Color:
        out["mode"] = "color";
        out["bearing10"] = readVision(1, -1);
        out["mm"] = readVision(2, -1);
        break;
      case VisionObservation::Mode::Tag:
        out["mode"] = "apriltag";
        out["id"] = readVision(6, -1);
        break;
      case VisionObservation::Mode::Objects:
        out["mode"] = "objects";
        out["count"] = readVision(14, -1);
        out["class"] = readVision(16, -1);
        out["score"] = readVision(17, -1);
        out["width"] = readVision(21, -1);
        out["height"] = readVision(22, -1);
        break;
    }
    sendJsonResponseCallback(out, replyChannel);
  }

  // 可以讓硬體檢測頁輸出的腳位白名單。
  // 來源：docs/腳位.md「目前不可作為一般外接腳位」的補集，再扣掉 strapping 用的
  // GPIO0；34/35/36/39 是輸入專用腳，本來就不能輸出。
  static bool isUserOutputPin(int pin)
  {
    switch (pin) {
      case 2:   // 數位寫入預設（也是超音波 Trig）
      case 4:   // LEGO 按鈕腳，拔掉按鈕後可當輸出
      case 15:
      case 18:
      case 26:  // 類比寫入 / PWM 預設
      case 32:
      case 33:
#if !I2C_SLAVE_MODE
      case 21:  // 從機模式時這兩支是 I2C，絕不可當一般輸出
      case 22:
#endif
        return true;
      default:
        return false;
    }
  }

  void TASKmoveCar()
  {
    motorCtrl.controlMotor(1, y1Value > 0 ? 'F' : (y1Value < 0 ? 'B' : 'R'), abs(y1Value) * 25 / 10);
    motorCtrl.controlMotor(2, y2Value > 0 ? 'F' : (y2Value < 0 ? 'B' : 'R'), abs(y2Value) * 25 / 10);
  }

  void TASKdoAction()
  {
    if (Button1_value) {
      if (Action3_value == 1) {
        setMotorDuty(3, M3_value, MOTOR_MODE_PWM);
      }
    }

    if (Button2_value) {
      if (Action4_value == 1) {
        setMotorDuty(4, M4_value, MOTOR_MODE_PWM);
      }
    }

    if (joyServoFieldsPresent) {
      servoDeg[1] = constrain(S1_value, 0, 180);
      servoDeg[2] = constrain(S2_value, 0, 180);
      servoCtrl.controlServo(1, servoDeg[1]);
      servoCtrl.controlServo(2, servoDeg[2]);
    }
  }

  void updateAngleControl()
  {
    unsigned long now = millis();

    // 高速擷取緩存的 start/stop/回傳一律在此情境（motor task）消化，與取樣同一任務無競爭。
    serviceChartBuffer(now);

#if I2C_SLAVE_MODE
    const auto request = pendingSysId.exchange(SysIdRequest{});
    if (request.stop && sysIdActive) stopSysId();
    if (!request.stop && request.motor && !accessoryOwner().hostOwns())
      startSysId(request.motor,request.duty);
#endif
    if (sysIdActive) {
      if (now - sysIdStartTime < DEFAULT_SYSID_DURATION_MS) {
        motorCtrl.pwmSigned(sysIdMotor, sysIdVoltage);
        if (sysIdMotor >= 1 && sysIdMotor <= NUM_MOTORS) {
          motorState[sysIdMotor].mode = MOTOR_MODE_PWM;
          motorState[sysIdMotor].duty = constrain(sysIdVoltage, -100, 100);
        }
        if (encoder && now - lastSysIdLogTime >= 100 && sysIdPointCount < MAX_SYSID_POINTS) {
          long ticks = sysIdMotor == 3 ? encoder->getM3Ticks() : encoder->getM4Ticks();
          sysIdBuffer[sysIdPointCount++] = {now - sysIdStartTime, ticks};
          lastSysIdLogTime = now;
        }
      } else {
        stopSysId();
      }
      sendTelemetryIfDue(now);
      return;
    }

    if (!encoder) {
      sendTelemetryIfDue(now);
      return;
    }

    float dt;
    if (!ControlTiming::takeStep(now, lastPIDTime, dt)) return;

    updateMeasuredRpm(3, now);
    updateMeasuredRpm(4, now);

    // RPM 已更新 → 擷取一筆（僅取樣中且到間隔時）
    sampleChartBufferIfDue(now);

    if (Action3_value == 2 && Button1_value == 1) {
      if (motorState[3].mode == MOTOR_MODE_POSITION) {
        updateClosedLoopMotor(3, now, dt);
      }
    } else if (motorState[3].mode == MOTOR_MODE_SPEED ||
               motorState[3].mode == MOTOR_MODE_POSITION) {
      updateClosedLoopMotor(3, now, dt);
    } else if (Action3_value == 2) {
      stopMotorRuntime(3);
      m3_integral = 0;
      m3_lastError = 0;
    }

    if (Action4_value == 2 && Button2_value == 1) {
      if (motorState[4].mode == MOTOR_MODE_POSITION) {
        updateClosedLoopMotor(4, now, dt);
      }
    } else if (motorState[4].mode == MOTOR_MODE_SPEED ||
               motorState[4].mode == MOTOR_MODE_POSITION) {
      updateClosedLoopMotor(4, now, dt);
    } else if (Action4_value == 2) {
      stopMotorRuntime(4);
      m4_integral = 0;
      m4_lastError = 0;
    }

    sendTelemetryIfDue(now);
  }

  void resetActuators(bool releaseServos = false)
  {
    stopAllRuntime();
#if COMPETITION_COMPETITOR
    if (CompetitionGate::managed()) {
      servoCtrl.disableOutputs();
      pwmMgr.disableOutputs();
    } else
#endif
    if (releaseServos) {
      servoCtrl.disableOutputs();
    } else {
    servoDeg[1] = 90;
    servoDeg[2] = 90;
    servoCtrl.controlServo(1, servoDeg[1]);
    servoCtrl.controlServo(2, servoDeg[2]);
    }

    setupCommands.clear();
    loopCommands.clear();
    procedures.clear();
    Serial.println("Actuators reset and command queues cleared.");
  }

  // (4) 處理指令 (JSON) - 入口函式
  // --- 參數生命週期（read / apply-RAM / write-NVS / reset），cmd: 協定共用 ---

  // 從 doc 套用參數到 RAM（未給的鍵保留現值）。kp/ki/kd 一律讀（fallback 現值），
  // 其餘以 containsKey 判定，行為與舊 "pid" cmd 一致。
  void applyConfigFromDoc(const JsonDocument &doc) {
    kp = doc["kp"] | kp;
    ki = doc["ki"] | ki;
    kd = doc["kd"] | kd;
    if (doc.containsKey("minSpeed")) minSpeed = doc["minSpeed"] | minSpeed;
    if (doc.containsKey("maxSpeed")) maxSpeed = doc["maxSpeed"] | maxSpeed;
    if (doc.containsKey("speedFFEnabled")) speedFFEnabled = doc["speedFFEnabled"] | speedFFEnabled;
    if (doc.containsKey("speedFFkS")) speedFFkS = doc["speedFFkS"] | speedFFkS;
    if (doc.containsKey("speedFFkV")) speedFFkV = doc["speedFFkV"] | speedFFkV;
    if (doc.containsKey("speedFFkA")) speedFFkA = doc["speedFFkA"] | speedFFkA;
    if (doc.containsKey("encoderPos")) encoderPos = doc["encoderPos"] | encoderPos;
    if (doc.containsKey("gearRatio")) gearRatio = doc["gearRatio"] | gearRatio;
    if (doc.containsKey("encoderPPR")) encoderPPR = doc["encoderPPR"] | encoderPPR;
    if (doc.containsKey("posCtrlMode")) posCtrlMode = doc["posCtrlMode"] | posCtrlMode;
    if (doc.containsKey("posKp")) posKp = doc["posKp"] | posKp;
    if (doc.containsKey("posKi")) posKi = doc["posKi"] | posKi;
    if (doc.containsKey("posKd")) posKd = doc["posKd"] | posKd;
    if (doc.containsKey("posMaxDuty")) posMaxDuty = doc["posMaxDuty"] | posMaxDuty;
    if (doc.containsKey("posToleranceDeg")) posToleranceDeg = doc["posToleranceDeg"] | posToleranceDeg;
    if (doc.containsKey("holdSettleDeg")) holdSettleDeg = doc["holdSettleDeg"] | holdSettleDeg;
    if (doc.containsKey("holdKi")) holdKi = doc["holdKi"] | holdKi;
    if (doc.containsKey("holdMaxDuty")) holdMaxDuty = doc["holdMaxDuty"] | holdMaxDuty;
    resetControlIntegrals();
  }

  // 還原 config.h 預設值到 RAM（不動 NVS）
  void resetConfigToDefaults() {
    kp = DEFAULT_PID_KP;
    ki = DEFAULT_PID_KI;
    kd = DEFAULT_PID_KD;
    minSpeed = DEFAULT_MIN_SPEED;
    maxSpeed = DEFAULT_MAX_SPEED;
    speedFFEnabled = DEFAULT_SPEED_FF_ENABLED;
    speedFFkS = DEFAULT_SPEED_FF_KS;
    speedFFkV = DEFAULT_SPEED_FF_KV;
    speedFFkA = DEFAULT_SPEED_FF_KA;
    encoderPos = DEFAULT_ENCODER_POS;
    gearRatio = GEAR_RATIO;
    encoderPPR = ENCODER_PPR;
    posCtrlMode = DEFAULT_POS_CTRL_MODE;
    posKp = DEFAULT_POS_KP;
    posKi = DEFAULT_POS_KI;
    posKd = DEFAULT_POS_KD;
    posMaxDuty = DEFAULT_POS_MAX_DUTY;
    posToleranceDeg = DEFAULT_POS_TOLERANCE_DEG;
    holdSettleDeg = DEFAULT_HOLD_SETTLE_DEG;
    holdKi = DEFAULT_HOLD_KI;
    holdMaxDuty = DEFAULT_HOLD_MAX_DUTY;
    resetControlIntegrals();
  }

  void resetControlIntegrals() {
    for (int motor = 1; motor <= NUM_MOTORS; motor++) {
      motorState[motor].speedIntegral = 0.0f;
      motorState[motor].speedLastError = 0.0f;
      motorState[motor].positionIntegral = 0.0f;
      motorState[motor].positionLastError = 0.0f;
    }
  }

  // 回送目前所有參數（type:"config"）。鍵與 NVS / loadPIDSettings 一致。
  void sendConfig() {
    if (!sendJsonResponseCallback) return;
    DynamicJsonDocument resp(1024);
    resp["type"] = "config";
    resp["kp"] = kp;
    resp["ki"] = ki;
    resp["kd"] = kd;
    resp["minSpeed"] = minSpeed;
    resp["maxSpeed"] = maxSpeed;
    resp["speedFFEnabled"] = speedFFEnabled;
    resp["speedFFkS"] = speedFFkS;
    resp["speedFFkV"] = speedFFkV;
    resp["speedFFkA"] = speedFFkA;
    resp["encoderPos"] = encoderPos;
    resp["gearRatio"] = gearRatio;
    resp["encoderPPR"] = encoderPPR;
    resp["posCtrlMode"] = posCtrlMode;
    resp["posKp"] = posKp;
    resp["posKi"] = posKi;
    resp["posKd"] = posKd;
    resp["posMaxDuty"] = posMaxDuty;
    resp["posToleranceDeg"] = posToleranceDeg;
    resp["holdSettleDeg"] = holdSettleDeg;
    resp["holdKi"] = holdKi;
    resp["holdMaxDuty"] = holdMaxDuty;
    sendJsonResponseCallback(resp, replyChannel);
  }

  // 把目前 RAM 參數寫入 NVS。每筆都驗證回傳值（規範 #5），任一失敗回 false。
  // 鍵名與 WebServerHandler::loadPIDSettings 必須一致。
  bool saveConfigToNVS() {
    if (!configPrefs.begin("motor", false)) return false;
    bool ok = true;
    ok &= configPrefs.putFloat("kp", kp) != 0;
    ok &= configPrefs.putFloat("ki", ki) != 0;
    ok &= configPrefs.putFloat("kd", kd) != 0;
    ok &= configPrefs.putInt("minSpeed", minSpeed) != 0;
    ok &= configPrefs.putInt("maxSpeed", maxSpeed) != 0;
    ok &= configPrefs.putBool("speedFFEn", speedFFEnabled);
    ok &= configPrefs.putFloat("speedFFkS", speedFFkS) != 0;
    ok &= configPrefs.putFloat("speedFFkV", speedFFkV) != 0;
    ok &= configPrefs.putFloat("speedFFkA", speedFFkA) != 0;
    ok &= configPrefs.putInt("encoderPos", encoderPos) != 0;
    ok &= configPrefs.putFloat("gearRatio", gearRatio) != 0;
    ok &= configPrefs.putFloat("encoderPPR", encoderPPR) != 0;
    ok &= configPrefs.putInt("posCtrlMode", posCtrlMode) != 0;
    ok &= configPrefs.putFloat("posKp", posKp) != 0;
    ok &= configPrefs.putFloat("posKi", posKi) != 0;
    ok &= configPrefs.putFloat("posKd", posKd) != 0;
    ok &= configPrefs.putInt("posMaxDuty", posMaxDuty) != 0;
    ok &= configPrefs.putFloat("posTolDeg", posToleranceDeg) != 0;
    ok &= configPrefs.putFloat("holdSettle", holdSettleDeg) != 0;
    ok &= configPrefs.putFloat("holdKi", holdKi) != 0;
    ok &= configPrefs.putInt("holdMax", holdMaxDuty) != 0;
    configPrefs.end();
    return ok;
  }

  // Used by the existing set_wifi command and the I2C board's USB setup dialog.
  static const char *saveWifiCommand(const JsonDocument &doc) {
    if (strcmp(doc["adminPassword"] | "", CONFIG_ADMIN_PASSWORD)) return "bad_admin";
    const String ssid = doc["ssid"] | "";
    const String password = doc["password"] | "";
    const String name = doc["apName"] | "";
    if (ssid.isEmpty()) return "ssid_required";
    Preferences prefs;
    if (!prefs.begin("wifi", false)) return "nvs_open_failed";
    const char *keys[] = {"ssid", "password", "apName"};
    const String *values[] = {&ssid, &password, &name};
    const int count = name.isEmpty() ? 2 : 3;
    String previous[3];
    bool existed[3];
    for (int i = 0; i < count; ++i) {
      existed[i] = prefs.isKey(keys[i]);
      previous[i] = prefs.getString(keys[i]);
      if (existed[i] && previous[i] == *values[i]) continue;
      size_t written = prefs.putString(keys[i], *values[i]);
      if (written == values[i]->length() && prefs.isKey(keys[i]) &&
          prefs.getString(keys[i]) == *values[i]) continue;
      bool restored = true;
      for (int j = i; j >= 0; --j) {
        if (existed[j]) {
          size_t n = prefs.putString(keys[j], previous[j]);
          restored &= n == previous[j].length() && prefs.isKey(keys[j]) &&
                      prefs.getString(keys[j]) == previous[j];
        } else if (prefs.isKey(keys[j])) {
          restored &= prefs.remove(keys[j]);
        }
      }
      return restored ? "nvs_write_failed" : "nvs_restore_failed";
    }
    return nullptr;
  }

  void processCommands(const String &msg, uint8_t channel = Comm::CH_WS)
  {
    replyChannel = channel; // 本次指令的同步回應走回來源通道
    // 配在 heap(非堆疊):呼叫端任務堆疊僅 ~8KB,大文件放堆疊會爆;heap 充裕可容大程式。
    // 16KB 約可容 100+ 條含巢狀指令(每條簡單指令約 80~150 bytes,字串會複製進池)。
    DynamicJsonDocument doc(16384);
    DeserializationError error = deserializeJson(doc, msg);
    if (error)
    {
      Serial.print("JSON 解析失敗: ");
      Serial.println(error.f_str());
      sendError("json_parse_failed");   // 回報前端,避免「送出卻靜默失敗」
      return;
    }
    if (doc.overflowed())
    {
      // 池滿但未必回 error 的邊界情況:明確回報「程式太大」,別讓使用者以為成功
      Serial.println("JSON 文件溢位(程式過大)");
      sendError("json_too_large");
      return;
    }

    if (doc.containsKey("message_success")) {
      resetWaitingForResponse();
      return;
    }

    // Normalize legacy "command" key to new "cmd" key
    CommandTranslator::translate(doc);

    const char *mode = doc["mode"] | "";
    // 配件交給主控時，本板網頁的直接操控暫停（AccessoryOwner.h）；
    // Blockly 編寫、存檔、執行、停止與各種讀值照常。
    if (channel == Comm::CH_WS && accessoryOwner().hostOwns() && localDirectCommand(mode, doc))
    {
      noteDirectCommandRejected("host_owns_accessories");
      return;
    }
    if (phoneDriving.load() && localDirectCommand(mode, doc))
    {
      noteDirectCommandRejected("phone_driving");
      return;
    }
    if (strcmp(mode, "joy") == 0)
    {
      auto toInt = [](JsonVariantConst v) {
        if (v.is<const char *>()) return atoi(v.as<const char *>());
        if (v.is<int>()) return v.as<int>();
        return 0;
      };

      x1Value = toInt(doc["x1"]);
      y1Value = toInt(doc["y1"]);
      x2Value = toInt(doc["x2"]);
      y2Value = toInt(doc["y2"]);
      joyServoFieldsPresent = doc.containsKey("S1") || doc.containsKey("S2");
      if (doc.containsKey("S1")) S1_value = toInt(doc["S1"]);
      if (doc.containsKey("S2")) S2_value = toInt(doc["S2"]);
      int prevButton1 = Button1_value;
      int prevButton2 = Button2_value;
      int prevAction3 = Action3_value;
      int prevAction4 = Action4_value;
      Button1_value = toInt(doc["Button1"]);
      Button2_value = toInt(doc["Button2"]);
      Action3_value = toInt(doc["Action3"]);
      Action4_value = toInt(doc["Action4"]);
      M3_value = toInt(doc["M3"]);
      M4_value = toInt(doc["M4"]);
      M3A_value = toInt(doc["M3A"]);
      M4A_value = toInt(doc["M4A"]);

      updateJoyPositionTarget(3, Button1_value, Action3_value, M3A_value,
                              prevButton1, prevAction3, joyM3TargetCentiDeg);
      updateJoyPositionTarget(4, Button2_value, Action4_value, M4A_value,
                              prevButton2, prevAction4, joyM4TargetCentiDeg);
      if ((prevAction3 == 2 && prevButton1 == 1) &&
          (Action3_value != 2 || Button1_value != 1)) {
        stopMotorRuntime(3);
      }
      if ((prevAction4 == 2 && prevButton2 == 1) &&
          (Action4_value != 2 || Button2_value != 1)) {
        stopMotorRuntime(4);
      }

      TASKmoveCar();
      delay(10);
      TASKdoAction();
      delay(10);
    }
    else if (strcmp(mode, "hardwareTest") == 0)
    {
      handleHardwareTest(doc);
    }
    else if (strcmp(mode, "PROG") == 0)
    {
      // 只解析到 staging;實際套用與 setup 執行由 jsonTask 在安全點進行(避免跨核心競爭)
      stageProgCommands(doc);
    }
    else if (doc.containsKey("cmd"))
    {
      executeDirectCommand(doc);
    }
  }

  // --- PROG mode parsing ---
  // WS / 序列任務呼叫:解析到本地 staging 向量(不碰 active 資料),再以極短上鎖把結果交給
  // jsonTask。解析本身不持鎖,避免阻塞控制迴圈;套用一律在 applyPendingProgramIfAny。
  void stageProgCommands(const JsonDocument &doc) {
    Serial.println("[PROG] Parsing commands...");

    if (!doc["setup"].is<JsonArrayConst>() || !doc["loop"].is<JsonArrayConst>()) {
      sendError("invalid_program_arrays");
      return;
    }

    std::vector<BlocklyCommand> newSetup;
    std::vector<BlocklyCommand> newLoop;
    std::vector<BlocklyProcedure> newProcedures;
    std::vector<BlocklyFunctions::Declaration> newDecls;
    if (!parseProgramDoc(doc, newSetup, newLoop, newProcedures, &newDecls)) {
      sendError(lastParseError ? lastParseError : "unsupported_or_invalid_program_command");
      return;
    }

    // 對外功能表放在 PROG JSON 的**頂層**，不在 setup 裡（契約 §6.1）。
    // 理由：主機一套用新程式就要能讀到 0x64，不能等 setup 跑完——setup 裡
    // 可能有 delay，那段空窗主機會讀到舊表。
    bool haveDecls = doc["functions"].is<JsonArrayConst>();

    if (doc["phaseKit"] == 1) {
      for (const auto &decl : newDecls) {
        if (decl.idx >= 8) { sendError("phase_slot_reserved"); return; }
      }
      for (uint8_t idx=8; idx<16; ++idx)
        newDecls.push_back({idx, static_cast<uint8_t>(idx==15 ? 1 : 3)});
      haveDecls = true;
    }
    if (progMutex) xSemaphoreTake(progMutex, portMAX_DELAY);
    pendingRunId = doc["run_id"] | 0u;
    pendingPhased = doc["phaseKit"] == 1;
    pendingSetupCommands.swap(newSetup);
    pendingLoopCommands.swap(newLoop);
    pendingProcedures.swap(newProcedures);
    pendingDeclarations.swap(newDecls);
    pendingDeclarationsValid = haveDecls;
    // The UI STOP payload has no declarations and no commands: keep ownership.
    // An intentionally run empty workspace includes functions:[] and restores default.
    const bool stopOnly = !doc.containsKey("functions") &&
        doc["setup"].size() == 0 && doc["loop"].size() == 0 && doc["procedures"].size() == 0;
    pendingReleaseServos = stopOnly;   // 積木頁「停止」：舵機放鬆，不回 90°
    pendingDownstreamMode = stopOnly ? downstreamMode : programUsesDownstreamI2c(doc.as<JsonVariantConst>());
    pendingProgram = true;
    if (progMutex) xSemaphoreGive(progMutex);
    Serial.println("[PROG] Parsing complete.");
  }

  std::shared_ptr<BlocklyValueExpression> parseValueExpression(JsonVariantConst source) {
    auto expr = std::make_shared<BlocklyValueExpression>();
    if (!source.is<JsonObjectConst>()) {
      expr->kind = "constant";
      expr->value = parseIntOrString(source, 0);
      return expr;
    }

    JsonObjectConst obj = source.as<JsonObjectConst>();
    const char *kind = obj["command"] | "";
    if (strcmp(kind, "math_number") == 0) {
      expr->kind = "constant";
      expr->value = parseIntOrString(obj["number"], 0);
    } else if (strcmp(kind, "variable_get") == 0) {
      expr->kind = "variable_get";
      expr->variableName = obj["variableName"] | "";
    } else if (strcmp(kind, "amb82_vision") == 0) {
      const char *field = obj["field"] | "";
      expr->kind = kind;
      static const char *const fields[] = {"found", "bearing10", "distanceMm", "tagFresh",
          "tagFound", "tagPoseValid", "tagId", "tagXmm", "tagYmm", "tagZmm",
          "tagRoll10", "tagPitch10", "tagYaw10", "objFresh", "objCount", "objFound",
          "objClass", "objScore", "objX", "objY", "colorFresh", "objW", "objH"};
      expr->auxPin = -1;
      for (unsigned i = 0; i < sizeof(fields)/sizeof(fields[0]); ++i) {
        if (strcmp(field, fields[i]) == 0) { expr->auxPin = i; break; }
      }
      if (expr->auxPin < 0) return nullptr;
      expr->value = -1;
      if (expr->auxPin >= 13 && expr->auxPin != 20 && obj.containsKey("classId")) {
        if (!obj["classId"].is<int>()) return nullptr;
        expr->value = obj["classId"].as<int>();
        if (expr->value < -1 || expr->value >= 80) return nullptr;
      }
    } else if (strcmp(kind, "blockly_func_get") == 0) {
      expr->kind = "func_get";
      expr->funcIdx = parseIntOrString(obj["idx"], -1);
    } else if (strcmp(kind, "tcs34725_lux") == 0 || strcmp(kind, "tcs34725_cct") == 0 ||
               strcmp(kind, "tcs34725_color") == 0 || strcmp(kind, "tcs34725_is_color") == 0) {
      expr->kind = kind;
      expr->auxPin = strcmp(kind, "tcs34725_lux") == 0 ? 0 : strcmp(kind, "tcs34725_cct") == 0 ? 1 : 2;
      if (strcmp(kind, "tcs34725_is_color") == 0) {
        if (!obj["color"].is<int>()) return nullptr;
        expr->pin = obj["color"].as<int>();
        if (expr->pin < 0 || expr->pin > 4) return nullptr;
      }
    } else if (strcmp(kind, "tcs34725_read") == 0 || strcmp(kind, "tcs34725_rgb") == 0) {
      const char *channel = obj["channel"] | "";
      if (strlen(channel) != 1) return nullptr;
      const char *channels = strcmp(kind, "tcs34725_rgb") == 0 ? "rgb" : "rgbc";
      const char *index = strchr(channels, channel[0]);
      if (!index) return nullptr;
      expr->kind = kind;
      expr->auxPin = int(index - channels);
    } else if (strcmp(kind, "arduinoUltrasonic") == 0) {
      expr->kind = "ultrasonic";
      expr->pin = parseIntOrString(obj["trigPin"], USER_ULTRASONIC_TRIG_PIN);
      expr->auxPin = parseIntOrString(obj["echoPin"], USER_ULTRASONIC_ECHO_PIN);
    } else if (strcmp(kind,"ps4_button")==0) {
      if (!obj["key"].is<unsigned>() || obj["key"].as<unsigned>()>=10) return nullptr;
      expr->kind=kind;
      expr->pin=obj["key"].as<unsigned>();
    } else if (strcmp(kind, "encoderRead") == 0) {
      // 編碼器讀值：M3/M4 才有。pin 借來放馬達編號、auxPin 放讀取項目，
      // 沿用 readSensorValue(BlocklyCommand) 既有的兩個欄位，不另開路徑。
      expr->kind = "encoderRead";
      expr->pin = parseIntOrString(obj["motor"], 3);
      const char *what = obj["read"] | "deg";
      expr->auxPin = (strcmp(what, "ticks") == 0) ? ENCODER_READ_TICKS
                   : (strcmp(what, "rpm") == 0)   ? ENCODER_READ_RPM
                                                  : ENCODER_READ_DEG;
    } else if (strcmp(kind, "legoButton") == 0 || strcmp(kind, "digitalRead") == 0 ||
               strcmp(kind, "analogRead") == 0 || strcmp(kind, "arduino_millis") == 0) {
      expr->kind = kind;
      expr->pin = parseIntOrString(obj["pin"], -1);
    } else if (strcmp(kind, "math_arithmetic") == 0 || strcmp(kind, "logic_compare") == 0 ||
               strcmp(kind, "logic_operation") == 0) {
      expr->kind = kind;
      expr->op = obj["operator"] | "";
      expr->left = parseValueExpression(obj["left"]);
      expr->right = parseValueExpression(obj["right"]);
      if (!expr->left || !expr->right) return nullptr;
    } else if (strcmp(kind, "math_abs") == 0) {
      // {"command":"math_abs","value":<值>}
      expr->kind = kind;
      expr->left = parseValueExpression(obj["value"]);
      if (!expr->left) return nullptr;
    } else if (strcmp(kind, "math_random") == 0 || strcmp(kind, "math_constrain") == 0 ||
               strcmp(kind, "math_map") == 0) {
      // 多參數數學函式：參數以具名鍵傳入，依下列順序存進 args
      static const char *const RANDOM_KEYS[] = {"from", "to"};
      static const char *const CONSTRAIN_KEYS[] = {"value", "low", "high"};
      static const char *const MAP_KEYS[] = {"value", "fromLow", "fromHigh", "toLow", "toHigh"};
      const char *const *keys = MAP_KEYS;
      size_t count = 5;
      if (strcmp(kind, "math_random") == 0) { keys = RANDOM_KEYS; count = 2; }
      else if (strcmp(kind, "math_constrain") == 0) { keys = CONSTRAIN_KEYS; count = 3; }
      expr->kind = kind;
      for (size_t i = 0; i < count; i++) {
        if (!obj.containsKey(keys[i])) return nullptr;
        auto arg = parseValueExpression(obj[keys[i]]);
        if (!arg) return nullptr;
        expr->args.push_back(arg);
      }
    } else if (strcmp(kind, "logic_boolean") == 0) {
      expr->kind = "constant";
      expr->value = (obj["value"] | false) ? 1 : 0;
    } else if (strcmp(kind, "logic_negate") == 0) {
      expr->kind = "logic_negate";
      expr->left = parseValueExpression(obj["content"]);
      if (!expr->left) return nullptr;
    } else {
      return nullptr;
    }
    return expr;
  }

  // 將 Blockly value 節點附加到指令，讓設定變數、繪圖與列印共用同一個求值器。
  bool parseValueSource(JsonVariantConst source, BlocklyCommand &cmd) {
    cmd.valueExpr = parseValueExpression(source);
    if (!cmd.valueExpr) return false;
    const auto &expr = cmd.valueExpr;
    cmd.pin = expr->pin;
    cmd.value = expr->auxPin;
    return true;
  }

  int getRuntimeVariable(const String &name) const {
    for (const auto &item : runtimeVariables) if (item.name == name) return item.value;
    return 0;
  }

  void setRuntimeVariable(const String &name, int value) {
    for (auto &item : runtimeVariables) {
      if (item.name == name) { item.value = value; return; }
    }
    runtimeVariables.push_back({name, value});
  }

  // 最近一次 parseCommandArray / parseProgramDoc 失敗的具體原因（nullptr = 一般格式錯誤）。
  const char *lastParseError = nullptr;

  // 解析整份 PROG（setup / loop / 選用的 procedures），不碰執行中的資料；存檔驗證也用它。
  // procedures: [{"name":"…","params":["變數ID",…],"body":[…]}]
  static bool programUsesDownstreamI2c(JsonVariantConst v, bool visionOnly = false, bool includeDirect = false) {
    if (v.is<JsonObjectConst>()) {
      const char *c = v["command"] | "";
      // 直連時 AMB82 走 UART2，不再需要對上 I2C（21/22）。
      if (visionOnly ? ((includeDirect || !amb82direct::enabled()) &&
                        (strcmp(c, "amb82_vision") == 0 || strcmp(c, "amb82_set_mode") == 0)) :
          (strncmp(c, "oled_", 5) == 0 || strncmp(c, "tcs34725_", 9) == 0)) return true;
      for (JsonPairConst p : v.as<JsonObjectConst>())
        if (programUsesDownstreamI2c(p.value(), visionOnly, includeDirect)) return true;
    } else if (v.is<JsonArrayConst>()) {
      for (JsonVariantConst x : v.as<JsonArrayConst>()) if (programUsesDownstreamI2c(x, visionOnly, includeDirect)) return true;
    }
    return false;
  }
  // Validate nested expressions, procedures and raw JSON, not only top-level blocks.
  static bool downstreamResourceConflict(JsonVariantConst v, bool gpioOnly = false) {
    if (v.is<JsonObjectConst>()) {
      const char *c = v["command"] | "";
      const bool relayedVision = !amb82direct::enabled() &&
          (strcmp(c, "amb82_vision") == 0 || strcmp(c, "amb82_set_mode") == 0);
      if (!gpioOnly && (relayedVision || strncmp(c, "blockly_func_", 13) == 0 ||
          (v["functions"].is<JsonArrayConst>() && v["functions"].size()))) return true;
      for (const char *key : {"pin", "trigPin", "echoPin"}) {
        if (!v[key].isNull()) {
          // 腳位可能以字串 "21" 傳入；as<int>() 會讀成 0 而漏判。
          int pin = parseIntOrString(v[key], -1);
          if (pin == I2C_SLAVE_SDA_PIN || pin == I2C_SLAVE_SCL_PIN) return true;
        }
      }
      for (JsonPairConst p : v.as<JsonObjectConst>())
        if (downstreamResourceConflict(p.value(), gpioOnly)) return true;
    } else if (v.is<JsonArrayConst>()) {
      for (JsonVariantConst x : v.as<JsonArrayConst>()) if (downstreamResourceConflict(x, gpioOnly)) return true;
    }
    return false;
  }

  // 開啟 AMB82 直連後，UART2 的兩支腳不能再被一般 GPIO／感測器積木使用。
  static bool usesAmb82UartPin(JsonVariantConst v, bool direct = amb82direct::enabled()) {
    if (!direct) return false;
    if (v.is<JsonObjectConst>()) {
      for (const char *key : {"pin", "trigPin", "echoPin"}) {
        if (!v[key].isNull() && amb82direct::uartPin(parseIntOrString(v[key], -1))) return true;
      }
      for (JsonPairConst p : v.as<JsonObjectConst>())
        if (usesAmb82UartPin(p.value(), true)) return true;
    } else if (v.is<JsonArrayConst>()) {
      for (JsonVariantConst x : v.as<JsonArrayConst>()) if (usesAmb82UartPin(x, true)) return true;
    }
    return false;
  }

  bool parseProgramDoc(const JsonDocument &doc, std::vector<BlocklyCommand> &setupOut,
                       std::vector<BlocklyCommand> &loopOut,
                       std::vector<BlocklyProcedure> &procsOut,
                       std::vector<BlocklyFunctions::Declaration> *declarations = nullptr) {
    lastParseError = nullptr;
    std::vector<BlocklyFunctions::Declaration> scratch;
    if (!readDirectory(doc["functions"], declarations ? *declarations : scratch)) {
      lastParseError = "invalid_directory";
      return false;
    }
    if (doc.containsKey("phaseKit")) {
#if !I2C_SLAVE_MODE
      return false;
#endif
      if (doc["phaseKit"] != 1 || doc["setup"].size() || doc["loop"].size() ||
          programUsesDownstreamI2c(doc.as<JsonVariantConst>())) return false;
      bool event = false;
      for (JsonObjectConst proc : doc["procedures"].as<JsonArrayConst>()) {
        const String name = proc["name"] | "";
        event |= name == "__kit_match_auto" || name == "__kit_match_manual";
      }
      if (!event) return false;
      unsigned declared = 0;
      for (JsonObjectConst decl : doc["functions"].as<JsonArrayConst>()) {
        const int slot = decl["idx"] | -1;
        if (slot < 0 || slot >= 8 || (declared & (1u << slot))) {
          lastParseError = "phase_slot_reserved";
          return false;
        }
        declared |= 1u << slot;
      }
    }
    const JsonVariantConst program = doc.as<JsonVariantConst>();
    if ((programUsesDownstreamI2c(program) && downstreamResourceConflict(program)) ||
        (programUsesDownstreamI2c(program, true) && downstreamResourceConflict(program, true))) {
      lastParseError = "i2c_role_conflict";
      return false;
    }
#if !I2C_SLAVE_MODE
    if (programUsesDownstreamI2c(program, true)) {
      lastParseError = "amb82_unavailable";
      return false;
    }
#endif
    if (amb82direct::enabled() && !amb82direct::ready() &&
        programUsesDownstreamI2c(program, true, true)) {
      lastParseError = "amb82_unavailable";
      return false;
    }
    if (usesAmb82UartPin(program)) {
      lastParseError = "amb82_uart_conflict";
      return false;
    }
    if (!doc["setup"].is<JsonArrayConst>() || !doc["loop"].is<JsonArrayConst>()) return false;

    JsonArrayConst procArr;
    if (doc.containsKey("procedures")) {
      if (!doc["procedures"].is<JsonArrayConst>()) return false;
      procArr = doc["procedures"].as<JsonArrayConst>();
    }
    // 第一輪：先登記名稱與參數，讓副程式之間可以互相呼叫（不論定義順序）
    for (JsonVariantConst item : procArr) {
      if (!item.is<JsonObjectConst>()) return false;
      const char *name = item["name"] | "";
      if (strlen(name) == 0) return false;
      for (const auto &p : procsOut) {
        if (p.name == name) { lastParseError = "duplicate_procedure"; return false; }
      }
      BlocklyProcedure proc;
      proc.name = name;
      if (item.containsKey("params")) {
        if (!item["params"].is<JsonArrayConst>()) return false;
        for (JsonVariantConst param : item["params"].as<JsonArrayConst>()) {
          if (!param.is<const char *>()) return false;
          proc.params.push_back(param.as<const char *>());
        }
      }
      if (!item["body"].is<JsonArrayConst>()) return false;
      procsOut.push_back(proc);
    }
    // 第二輪：解析各副程式本體與 setup / loop
    size_t i = 0;
    for (JsonVariantConst item : procArr) {
      if (!parseCommandArray(item["body"].as<JsonArrayConst>(), procsOut[i++].body, 0, &procsOut))
        return false;
    }
    if (!parseCommandArray(doc["setup"].as<JsonArrayConst>(), setupOut, 0, &procsOut)) return false;
    if (!parseCommandArray(doc["loop"].as<JsonArrayConst>(), loopOut, 0, &procsOut)) return false;

    // 呼叫展開後的總層數（每次呼叫算一層）不得超過上限；副程式不得直接或間接呼叫自己
    std::vector<int> state(procsOut.size(), 0), memo(procsOut.size(), 0);
    int depth = 0;
    for (auto *list : {&setupOut, &loopOut}) {
      int d = effectiveDepth(*list, procsOut, state, memo);
      if (d < 0) { lastParseError = "recursive_procedure"; return false; }
      if (d > depth) depth = d;
    }
    for (size_t p = 0; p < procsOut.size(); p++) {
      int d = procedureDepth(p, procsOut, state, memo);
      if (d < 0) { lastParseError = "recursive_procedure"; return false; }
      if (d > depth) depth = d;
    }
    if (depth > PROG_MAX_BLOCK_DEPTH) { lastParseError = "nesting_too_deep"; return false; }
    return true;
  }

  // 指令串展開呼叫後的巢狀層數；-1 = 發現遞迴。state: 0 未看 / 1 計算中 / 2 完成。
  int effectiveDepth(const std::vector<BlocklyCommand> &cmds, const std::vector<BlocklyProcedure> &procs,
                     std::vector<int> &state, std::vector<int> &memo) {
    int best = 0;
    for (const auto &c : cmds) {
      int d = 0;
      if (c.type == CMD_IF || c.type == CMD_REPEAT || c.type == CMD_WHILE) {
        int a = effectiveDepth(c.nested_commands_then, procs, state, memo);
        int b = effectiveDepth(c.nested_commands_else, procs, state, memo);
        if (a < 0 || b < 0) return -1;
        d = 1 + (a > b ? a : b);
      } else if (c.type == CMD_CALL) {
        int p = procedureDepth((size_t)c.value, procs, state, memo);
        if (p < 0) return -1;
        d = 1 + p;
      }
      if (d > best) best = d;
    }
    return best;
  }

  int procedureDepth(size_t idx, const std::vector<BlocklyProcedure> &procs,
                     std::vector<int> &state, std::vector<int> &memo) {
    if (state[idx] == 1) return -1;          // 正在計算自己 → 遞迴
    if (state[idx] == 2) return memo[idx];
    state[idx] = 1;
    int d = effectiveDepth(procs[idx].body, procs, state, memo);
    if (d < 0) return -1;
    state[idx] = 2;
    memo[idx] = d;
    return d;
  }

  // depth = 外層 if / repeat / while 的層數；頂層呼叫用預設 0。
  // procs = 可呼叫的副程式表（parseProgramDoc 傳入）；沒有時遇到 call 會失敗。
  bool parseCommandArray(JsonArrayConst jsonArr, std::vector<BlocklyCommand> &commandList,
                         int depth = 0, const std::vector<BlocklyProcedure> *procs = nullptr) {
    if (depth == 0) lastParseError = nullptr;
    for (JsonVariantConst item : jsonArr) {
      if (!item.is<JsonObjectConst>()) return false;
      JsonObjectConst jsonObj = item.as<JsonObjectConst>();

      // Unwrap arduino_setup/arduino_loop body
      if (jsonObj.containsKey("body") && jsonObj["body"].is<JsonArrayConst>()) {
        const char *wrapper = jsonObj["command"] | "";
        if (strcmp(wrapper, "arduino_setup") != 0 && strcmp(wrapper, "arduino_loop") != 0) return false;
        if (!parseCommandArray(jsonObj["body"].as<JsonArrayConst>(), commandList, depth, procs)) return false;
        continue;
      }

      // Support both legacy "command" key and new "cmd" key
      const char *commandStr = nullptr;
      bool isNewFormat = false;
      if (jsonObj.containsKey("cmd")) {
        commandStr = jsonObj["cmd"];
        isNewFormat = true;
      } else if (jsonObj.containsKey("command")) {
        commandStr = jsonObj["command"];
      }
      if (!commandStr) return false;

      BlocklyCommand cmd;

      // --- Legacy format ---
      if (!isNewFormat) {
        if (strcmp(commandStr, "pinMode") == 0) {
          cmd.type = CMD_PIN_MODE;
          cmd.pin = parseIntOrString(jsonObj["pin"], -1);
          const char *pinModeName = jsonObj["mode"] | "INPUT";
          cmd.value = strcmp(pinModeName, "OUTPUT") == 0 ? OUTPUT :
                      strcmp(pinModeName, "INPUT_PULLUP") == 0 ? INPUT_PULLUP : INPUT;
        } else if (strcmp(commandStr, "digitalWrite") == 0) {
          cmd.type = CMD_DIGITAL_WRITE;
          cmd.pin = parseIntOrString(jsonObj["pin"], -1);
          cmd.value = (strcmp(jsonObj["state"] | "LOW", "HIGH") == 0) ? HIGH : LOW;
        } else if (strcmp(commandStr, "analogWrite") == 0) {
          cmd.type = CMD_ANALOG_WRITE;
          cmd.pin = parseIntOrString(jsonObj["pin"], -1);
          cmd.value = jsonObj["value"];
        } else if (strcmp(commandStr, "delay") == 0) {
          cmd.type = CMD_DELAY;
          cmd.delay_ms = parseIntOrString(jsonObj["delayTime"], 0);
        } else if (strcmp(commandStr, "motor_control") == 0) {
          cmd.type = CMD_MOTOR;
          cmd.motor_id = parseIntOrString(jsonObj["motor"], 0);
          cmd.direction = (jsonObj["direction"] | "R")[0];
          cmd.speed = parseIntOrString(jsonObj["speed"], 0);
        } else if (strcmp(commandStr, "servo_control") == 0) {
          cmd.type = CMD_SERVO;
          cmd.servo_id = parseIntOrString(jsonObj["servo"], 0);
          cmd.angle = parseIntOrString(jsonObj["angle"], 90);
        } else if (strcmp(commandStr, "if") == 0) {
          cmd.type = CMD_IF;
          if (!parseValueSource(jsonObj["condition"], cmd)) return false;
          if (!jsonObj["then"].is<JsonArrayConst>()) return false;
          if (jsonObj.containsKey("else") && !jsonObj["else"].is<JsonArrayConst>()) return false;
          if (depth + 1 > PROG_MAX_BLOCK_DEPTH) {
            lastParseError = "nesting_too_deep";
            return false;
          }
          // then / else 陣列遞迴解析
          if (jsonObj["then"].is<JsonArrayConst>()) {
            if (!parseCommandArray(jsonObj["then"].as<JsonArrayConst>(),
                              cmd.nested_commands_then, depth + 1, procs)) return false;
          }
          if (jsonObj["else"].is<JsonArrayConst>()) {
            if (!parseCommandArray(jsonObj["else"].as<JsonArrayConst>(),
                              cmd.nested_commands_else, depth + 1, procs)) return false;
          }
        } else if (strcmp(commandStr, "repeat") == 0 || strcmp(commandStr, "while") == 0) {
          // {"command":"repeat","times":<值>,"do":[...]}
          // {"command":"while","mode":"WHILE"|"UNTIL","condition":<值>,"do":[...]}
          const bool isRepeat = strcmp(commandStr, "repeat") == 0;
          cmd.type = isRepeat ? CMD_REPEAT : CMD_WHILE;
          if (isRepeat) {
            if (!jsonObj.containsKey("times")) return false;
            if (!parseValueSource(jsonObj["times"], cmd)) return false;
          } else {
            const char *loopMode = jsonObj["mode"] | "WHILE";
            if (strcmp(loopMode, "WHILE") != 0 && strcmp(loopMode, "UNTIL") != 0) return false;
            cmd.direction = loopMode[0];   // 'W' / 'U'
            if (!jsonObj.containsKey("condition")) return false;
            if (!parseValueSource(jsonObj["condition"], cmd)) return false;
          }
          if (!jsonObj["do"].is<JsonArrayConst>()) return false;
          if (depth + 1 > PROG_MAX_BLOCK_DEPTH) {
            lastParseError = "nesting_too_deep";
            return false;
          }
          if (!parseCommandArray(jsonObj["do"].as<JsonArrayConst>(),
                                 cmd.nested_commands_then, depth + 1, procs)) return false;
        } else if (strcmp(commandStr, "call") == 0) {
          // {"command":"call","name":"副程式名稱","args":[<值>,…]}
          cmd.type = CMD_CALL;
          const char *procName = jsonObj["name"] | "";
          int found = -1;
          if (procs) {
            for (size_t p = 0; p < procs->size(); p++) {
              if ((*procs)[p].name == procName) { found = (int)p; break; }
            }
          }
          if (found < 0) { lastParseError = "unknown_procedure"; return false; }
          cmd.value = found;
          size_t expected = (*procs)[found].params.size();
          size_t given = 0;
          if (jsonObj.containsKey("args")) {
            if (!jsonObj["args"].is<JsonArrayConst>()) return false;
            for (JsonVariantConst arg : jsonObj["args"].as<JsonArrayConst>()) {
              auto e = parseValueExpression(arg);
              if (!e) return false;
              cmd.argExprs.push_back(e);
              given++;
            }
          }
          if (given != expected) return false;
        } else if (strcmp(commandStr, "serial_println") == 0 ||
                   strcmp(commandStr, "message_print") == 0) {
          cmd.type = CMD_PRINT;
          cmd.direction = strcmp(commandStr, "message_print") == 0 ? 'M' : 'S';
          if (!parseValueSource(jsonObj["content"], cmd)) return false;
          if (jsonObj["content"].is<JsonObjectConst>()) {
            JsonObjectConst content = jsonObj["content"].as<JsonObjectConst>();
            const char *contentCommand = content["command"] | "";
            cmd.message = contentCommand;
            if (strcmp(contentCommand, "variable_get") == 0)
              cmd.message = cmd.valueExpr ? cmd.valueExpr->variableName : "變數";
            else if (strncmp(contentCommand, "math_", 5) == 0 &&
                     strcmp(contentCommand, "math_number") != 0) cmd.message = "運算結果";
            else if (strcmp(contentCommand, "logic_compare") == 0 ||
                     strcmp(contentCommand, "logic_negate") == 0 ||
                     strcmp(contentCommand, "logic_operation") == 0) cmd.message = "條件結果";
          }
        } else if (strcmp(commandStr, "tcs34725_gain") == 0 || strcmp(commandStr, "tcs34725_time") == 0) {
          cmd.type = CMD_TCS_CONFIG;
          cmd.direction = strcmp(commandStr, "tcs34725_gain") == 0 ? 'G' : 'T';
          const char *key = cmd.direction == 'G' ? "gain" : "cycles";
          if (!jsonObj[key].is<int>()) return false;
          cmd.value = jsonObj[key].as<int>();
          const int v = cmd.value;
          if (cmd.direction == 'G' ? (v != 1 && v != 4 && v != 16 && v != 60) :
              (v != 1 && v != 10 && v != 21 && v != 42 && v != 64 && v != 256)) return false;
        } else if (strcmp(commandStr, "oled_text") == 0 ||
                   strcmp(commandStr, "oled_value") == 0 ||
                   strcmp(commandStr, "oled_clear") == 0) {
          cmd.type = CMD_OLED;
          cmd.oledAddress = parseIntOrString(jsonObj["address"], OLED_DEFAULT_ADDRESS);
          cmd.angle = parseIntOrString(jsonObj["row"], 0);
          if ((cmd.oledAddress != 60 && cmd.oledAddress != 61) || cmd.angle < 0 || cmd.angle > 3) return false;
          cmd.direction = strcmp(commandStr, "oled_clear") == 0 ? 'C' :
                          (strcmp(commandStr, "oled_value") == 0 ? 'V' : 'T');
          if (cmd.direction == 'V') {
            if (!parseValueSource(jsonObj["value"], cmd)) return false;
          } else if (cmd.direction == 'T') {
            if (!jsonObj["text"].is<const char *>()) return false;
            cmd.message = jsonObj["text"].as<String>();
            if (cmd.message.length() > 21) return false;
            for (unsigned int i = 0; i < cmd.message.length(); ++i)
              if (cmd.message[i] < 32 || cmd.message[i] > 126) return false;
          }
        } else if (strcmp(commandStr, "amb82_set_mode") == 0) {
          const char *mode = jsonObj["mode"] | "";
          if (!strcmp(mode, "color")) cmd.value = 1;
          else if (!strcmp(mode, "apriltag")) cmd.value = 2;
          else if (!strcmp(mode, "objects")) cmd.value = 3;
          else return false;
          cmd.type = CMD_AMB82_SET_MODE;
        } else if (strcmp(commandStr, "plot_print") == 0) {
          cmd.type = CMD_PLOT;
          cmd.plotSeries = jsonObj["series"] | "value";
          cmd.plotUnit = jsonObj["unit"] | "";
          if (!parseValueSource(jsonObj["value"], cmd)) return false;
        } else if (strcmp(commandStr, "variable_declare") == 0) {
          cmd.type = CMD_VARIABLE_DECLARE;
          cmd.variableName = jsonObj["variableName"] | "";
        } else if (strcmp(commandStr, "variable_set") == 0) {
          cmd.type = CMD_VARIABLE_SET;
          cmd.variableName = jsonObj["variableName"] | "";
          if (!parseValueSource(jsonObj["value"], cmd)) return false;
        } else if (strcmp(commandStr, "math_change") == 0) {
          cmd.type = CMD_MATH_CHANGE;
          cmd.variableName = jsonObj["variableName"] | "";
          if (!parseValueSource(jsonObj["value"], cmd)) return false;
        } else if (strcmp(commandStr, "match_drive") == 0) {
          cmd.type = CMD_MATCH_DRIVE;
          const char *names[] = {"f","l","w"};
          for (unsigned i=0; i<3; ++i) {
            JsonVariantConst v = jsonObj[names[i]];
            if (!v.is<int>() || v.as<int>() < -1000 || v.as<int>() > 1000) return false;
            cmd.axes[i] = v.as<int>();
          }
        } else if (strcmp(commandStr, "blockly_emit_event") == 0) {
          cmd.type = CMD_EMIT_EVENT;
          cmd.funcIdx = parseIntOrString(jsonObj["idx"], -1);
          if (cmd.funcIdx < 0 || cmd.funcIdx >= BlocklyFunctions::kMaxFunctions) return false;
        } else if (strcmp(commandStr, "blockly_func_set") == 0) {
          // 注意：對外功能的積木一定走**舊格式**分支。Blockly 的 IR 節點
          // （appIr.js）產生的是 `{"command": ...}`，只有直接指令才用 `"cmd"`。
          // 寫錯分支不會報錯，指令會靜默地被最後的 else 當成解析失敗。
          cmd.type = CMD_FUNC_SET;
          cmd.funcIdx = parseIntOrString(jsonObj["idx"], -1);
          if (!parseValueSource(jsonObj["value"], cmd)) return false;
        } else if (strcmp(commandStr, "blockly_func_declare") == 0) {
          // 宣告在 PROG JSON 頂層的 `functions` 已處理過（stageProgCommands）。
          // 積木本身仍留在 setup 陣列裡，這裡明確跳過，讓下一個人不必猜。
          continue;
        } else {
          return false;
        }
      }
      // --- New format ---
      else {
        if (strcmp(commandStr, "pwm") == 0) {
          cmd.type = CMD_MOTOR;
          cmd.motor_id = parseIntOrString(jsonObj["motor"], 0);
          cmd.direction = 'P';             // marker: signed PWM duty
          if (!parseNumericArg(jsonObj["duty"], cmd.speed, 0, cmd)) return false; // signed, -100..100
        } else if (strcmp(commandStr, "stop") == 0) {
          cmd.type = CMD_MOTOR;
          cmd.motor_id = parseIntOrString(jsonObj["motor"], 0); // 0 = all
          cmd.direction = 'X';                 // marker: stop
          cmd.speed = 0;
        } else if (strcmp(commandStr, "servo") == 0) {
          cmd.type = CMD_SERVO;
          cmd.servo_id = parseIntOrString(jsonObj["ch"], 1);
          if (!parseNumericArg(jsonObj["deg"], cmd.angle, 90, cmd)) return false;
        } else if (strcmp(commandStr, "move_to") == 0) {
          cmd.type = CMD_MOTOR_POSITION;
          cmd.motor_id = parseIntOrString(jsonObj["motor"], 0);
          if (!parseNumericArg(jsonObj["deg"], cmd.angle, 0, cmd)) return false; // centi-degrees
        } else if (strcmp(commandStr, "zero") == 0) {
          cmd.type = CMD_MOTOR_ZERO;
          cmd.motor_id = parseIntOrString(jsonObj["motor"], 0);
        } else if (strcmp(commandStr, "move_by") == 0) {
          cmd.type = CMD_MOTOR_POSITION;
          cmd.motor_id = parseIntOrString(jsonObj["motor"], 0);
          if (!parseNumericArg(jsonObj["deg"], cmd.angle, 0, cmd)) return false; // centi-degrees
          cmd.direction = 'R'; // relative
        } else if (strcmp(commandStr, "speed") == 0) {
          cmd.type = CMD_MOTOR_SPEED;
          cmd.motor_id = parseIntOrString(jsonObj["motor"], 0);
          if (!parseNumericArg(jsonObj["rpm"], cmd.speed, 0, cmd)) return false;
        } else if (strcmp(commandStr, "delay") == 0) {
          cmd.type = CMD_DELAY;
          if (!parseNumericArg(jsonObj.containsKey("delayTime") ? jsonObj["delayTime"] : jsonObj["ms"],
                               cmd.delay_ms, 0, cmd)) return false;
        } else if (strcmp(commandStr, "digitalWrite") == 0) {
          cmd.type = CMD_DIGITAL_WRITE;
          cmd.pin = parseIntOrString(jsonObj["pin"], 0);
          const char *stateStr = jsonObj["state"] | "LOW";
          cmd.value = (strcmp(stateStr, "HIGH") == 0) ? HIGH : LOW;
        } else if (strcmp(commandStr, "analogWrite") == 0) {
          cmd.type = CMD_ANALOG_WRITE;
          cmd.pin = parseIntOrString(jsonObj["pin"], 0);
          cmd.value = parseIntOrString(jsonObj["value"], 0);
        } else {
          return false;
        }
      }

      if ((cmd.type == CMD_MOTOR_POSITION || cmd.type == CMD_MOTOR_ZERO || cmd.type == CMD_MOTOR_SPEED) &&
          (cmd.motor_id < 3 || cmd.motor_id > 4)) return false;
      if (cmd.type == CMD_MOTOR && (cmd.motor_id < (cmd.direction == 'X' ? 0 : 1) || cmd.motor_id > NUM_MOTORS)) return false;
      if (cmd.type == CMD_SERVO && (cmd.servo_id < 1 || cmd.servo_id > NUM_SERVOS)) return false;
      if ((cmd.type == CMD_PIN_MODE || cmd.type == CMD_DIGITAL_WRITE || cmd.type == CMD_ANALOG_WRITE) &&
          (cmd.pin < 0 || cmd.pin > 39)) return false;
      commandList.push_back(cmd);
    }
    return true;
  }

  // 動作的數值參數(duty / deg / rpm / ms)可為常數,或表達式物件(變數、感測器、算式)。
  // 表達式存進 cmd.valueExpr(動作指令不另作他用),執行時由 numericArg() 求值。
  bool parseNumericArg(JsonVariantConst v, int &out, int def, BlocklyCommand &cmd) {
    if (v.is<JsonObjectConst>()) {
      cmd.valueExpr = parseValueExpression(v);
      return cmd.valueExpr != nullptr;
    }
    out = parseIntOrString(v, def);
    return true;
  }

  int numericArg(const BlocklyCommand &cmd, int stored) {
    return cmd.valueExpr ? evaluateValueExpression(cmd.valueExpr) : stored;
  }

  // Blockly 的腳位常以字串送 ("2"),AI 端會用整數 (2)。兩種都收
  static int parseIntOrString(JsonVariantConst v, int def) {
    if (v.is<const char *>()) return atoi(v.as<const char *>());
    if (v.is<int>())          return v.as<int>();
    if (v.is<float>())        return (int)v.as<float>();
    return def;
  }

  // 頂層 loop 與 CMD_IF / CMD_REPEAT / CMD_WHILE / CMD_CALL 共用:把一串指令依序執行。
  // 每條之後補一次控制節拍,一長串不讓出的指令(例如多次超音波量測)也不會餓死角度控制。
  void executeCommandList(const std::vector<BlocklyCommand> &cmds) {
    for (const auto &c : cmds) {
      if (pendingProgram || (phased && phaseCancelled) || !CompetitionGate::allowed()) break;
      executeSingleCommand(c);
      controlTickDuringProgram();
    }
  }

  // 程式執行中的控制節拍(節流約 10ms,避免 dt 過小):
  //  1. 角度/速度控制,迴圈與 delay 內 M3/M4 保持照常運作;
  //  2. 外部服務掛鉤(I2C 從機:主機命令落地、看門狗),主機的 STOP_ALL 不必等 delay 結束。
  void controlTickDuringProgram() {
    unsigned long now = millis();
    if (now - lastProgramYieldControlMs >= ControlTiming::PeriodMs) {
      lastProgramYieldControlMs = now;
#if COMPETITION_COMPETITOR
      if (programServiceHook) programServiceHook();
      if (!CompetitionGate::allowed()) return;
      updateAngleControl();
#else
      updateAngleControl();
      if (programServiceHook) programServiceHook();
#endif
    }
  }

  // 程式執行中的讓出點(delay 每步、迴圈每圈):
  //  1. 讓出 CPU(至少 1 tick),空迴圈也不會霸佔核心或觸發看門狗;
  //  2. 控制節拍,見 controlTickDuringProgram()。
  // 刻意不在此做 WebSocket 逾時檢查:Blockly 頁沒有心跳,逾時會在送出程式約 3 秒後觸發,
  // 若在 delay 中檢查會提早停掉「前進 5 秒」這類正常程式。真正斷線由 WS_EVT_DISCONNECT 處理。
  // 新程式到達時 pendingProgram 由呼叫端檢查並跳出。
  void programYield(int waitMs) {
    TickType_t ticks = pdMS_TO_TICKS(waitMs);
    vTaskDelay(ticks > 0 ? ticks : 1);
    controlTickDuringProgram();
  }

  // 讀感測器,回傳整數 (距離 cm / 數位值 / 類比值 ...)。供 CMD_IF 評估條件
  int readSensorValue(const BlocklyCommand &cmd) {
    if (cmd.message.startsWith("tcs34725_")) {
      const bool predicate = cmd.message == "tcs34725_is_color";
      if (!downstreamMode) return predicate ? 0 : -1;
      const int result = cmd.message == "tcs34725_read" ? colorSensor.readChannel(cmd.value) :
        cmd.message == "tcs34725_rgb" ? colorSensor.rgb(cmd.value) : colorSensor.derived(cmd.value);
      if (colorSensor.failed() && !colorErrorReported) {
        colorErrorReported = true;
        sendError("tcs34725_read_failed");
      } else if (result >= 0) colorErrorReported = false;
      return predicate ? (result >= 0 && result == cmd.pin) : result;
    }
    if (cmd.message == "ultrasonic") {
      pinMode(cmd.pin, OUTPUT);
      pinMode(cmd.value, INPUT);
      digitalWrite(cmd.pin, LOW);
      delayMicroseconds(2);
      digitalWrite(cmd.pin, HIGH);
      delayMicroseconds(10);
      digitalWrite(cmd.pin, LOW);
      long duration = pulseIn(cmd.value, HIGH, 30000);
      return duration == 0 ? ULTRASONIC_NO_ECHO_CM : (int)((duration * 0.034f) / 2.0f);
    } else if (cmd.message == "legoButton") {
      pinMode(cmd.pin, INPUT_PULLUP);
      return digitalRead(cmd.pin);
    } else if (cmd.message == "digitalRead") {
      // 每次讀前重設輸入模式（腳位可能剛被當輸出用過），但尊重程式用「設定腳位」選的上拉；
      // 舊版一律 INPUT，前面的 pinMode 等於沒作用，開關沒接外部電阻時讀值會飄。
      pinMode(cmd.pin, isPullupPin(cmd.pin) ? INPUT_PULLUP : INPUT);
      return digitalRead(cmd.pin);
    } else if (cmd.message == "analogRead") {
      return analogRead(cmd.pin);
    } else if (cmd.message == "encoderRead") {
      // 只有 M3/M4 有編碼器；其他馬達回 0（積木的下拉也只給 3/4）。
      const int motor = cmd.pin;
      if (motor != 3 && motor != 4) return 0;
      if (cmd.value == ENCODER_READ_TICKS) return (int)getMotorTicks(motor);
      if (cmd.value == ENCODER_READ_RPM) return (int)lroundf(motorState[motor].rpmMeas);
      // 預設：角度（度）。直譯器是整數運算，所以這裡就取整到度。
      const float tpr = ticksPerDegree();
      return tpr > 0.0f ? (int)lroundf(getMotorTicks(motor) / tpr) : 0;
    }
    return 0;
  }

  int readBlocklyValue(const BlocklyCommand &cmd) {
    if (cmd.valueExpr) return evaluateValueExpression(cmd.valueExpr);
    if (cmd.message == "constant") return cmd.value;
    if (cmd.message == "variable_get") return getRuntimeVariable(cmd.variableName);
    if (cmd.message == "arduino_millis") return (int)millis();
    return readSensorValue(cmd);
  }

  int evaluateValueExpression(const std::shared_ptr<BlocklyValueExpression> &expr) {
    if (!expr) return 0;
    if (expr->kind == "ps4_button") return threeBoardPhase && lease.phase()==3 &&
        millis()-ps4ButtonsAt < 250 && (ps4Buttons & (1u<<expr->pin));
    if (expr->kind == "constant") return expr->value;
    if (expr->kind == "variable_get") return getRuntimeVariable(expr->variableName);
    if (expr->kind == "amb82_vision") return readVision(expr->auxPin, expr->value);
    if (expr->kind == "func_get") {
      if (phased && expr->funcIdx >= 0 && expr->funcIdx < 8 &&
          (!externalFunctions_ || !externalFunctions_->hasValue(expr->funcIdx))) readUnsetAccessory = true;
      // 主機經 0x65 下達的值，由 I2C callback 排隊、主迴圈落地寫進註冊表。
      // 這裡只是唯讀快照，不做任何 I2C 動作。
      return externalFunctions_ ? externalFunctions_->valueAt(
                                      static_cast<uint8_t>(expr->funcIdx))
                                : 0;
    }
    if (expr->kind == "arduino_millis") return (int)millis();
    if (expr->kind == "math_arithmetic") {
      int left = evaluateValueExpression(expr->left);
      int right = evaluateValueExpression(expr->right);
      if (expr->op == "ADD") return left + right;
      if (expr->op == "MINUS") return left - right;
      if (expr->op == "MULTIPLY") return left * right;
      if (expr->op == "MODULO") return right == 0 ? 0 : left % right; // 餘數，正負號跟左邊
      return right == 0 ? 0 : left / right; // DIVIDE（整數除法，除以 0 得 0）
    }
    if (expr->kind == "math_abs") {
      int v = evaluateValueExpression(expr->left);
      return v < 0 ? -v : v;
    }
    if (expr->kind == "math_random") {
      // 含兩端的隨機整數；from > to 時自動對調
      long a = evaluateValueExpression(expr->args[0]);
      long b = evaluateValueExpression(expr->args[1]);
      if (a > b) { long t = a; a = b; b = t; }
      return (int)random(a, b + 1);
    }
    if (expr->kind == "math_constrain") {
      int v = evaluateValueExpression(expr->args[0]);
      int lo = evaluateValueExpression(expr->args[1]);
      int hi = evaluateValueExpression(expr->args[2]);
      if (lo > hi) { int t = lo; lo = hi; hi = t; }
      return v < lo ? lo : (v > hi ? hi : v);
    }
    if (expr->kind == "math_map") {
      // 與 Arduino map() 相同的整數線性換算（不夾限；需要時外面再包「限制」）
      long long x = evaluateValueExpression(expr->args[0]);
      long long inLo = evaluateValueExpression(expr->args[1]);
      long long inHi = evaluateValueExpression(expr->args[2]);
      long long outLo = evaluateValueExpression(expr->args[3]);
      long long outHi = evaluateValueExpression(expr->args[4]);
      if (inHi == inLo) return (int)outLo;
      return (int)((x - inLo) * (outHi - outLo) / (inHi - inLo) + outLo);
    }
    if (expr->kind == "logic_compare") {
      int left = evaluateValueExpression(expr->left);
      int right = evaluateValueExpression(expr->right);
      if (expr->op == "LT") return left < right;
      if (expr->op == "LTE") return left <= right;
      if (expr->op == "GT") return left > right;
      if (expr->op == "GTE") return left >= right;
      if (expr->op == "NEQ") return left != right;
      return left == right; // EQ
    }
    if (expr->kind == "logic_negate") return !evaluateValueExpression(expr->left);
    if (expr->kind == "logic_operation") {
      // 短路求值:AND 左邊不成立、OR 左邊成立時,不讀右邊(右邊可能是較慢的超音波)
      bool left = evaluateValueExpression(expr->left) != 0;
      if (expr->op == "OR") return left || evaluateValueExpression(expr->right) != 0;
      return left && evaluateValueExpression(expr->right) != 0; // AND
    }

    BlocklyCommand sensorCmd;
    sensorCmd.message = expr->kind;
    sensorCmd.pin = expr->pin;
    sensorCmd.value = expr->auxPin;
    return readSensorValue(sensorCmd);
  }

  PlotSeriesClock &plotClockFor(const String &series) {
    for (int i = 0; i < plotClockCount; i++) {
      if (plotClocks[i].series == series) return plotClocks[i];
    }
    if (plotClockCount < kPlotSeriesSlots) {
      plotClocks[plotClockCount].series = series;
      plotClocks[plotClockCount].lastMs = 0;
      return plotClocks[plotClockCount++];
    }
    return plotClocks[kPlotSeriesSlots - 1];
  }

  bool evaluateCondition(int left, char op, int right) {
    switch (op) {
      case '<': return left <  right;
      case '>': return left >  right;
      case 'L': return left <= right;
      case 'G': return left >= right;
      case '=': return left == right;
      case '!': return left != right;
      default:  return false;
    }
  }

  void executeSingleCommand(const BlocklyCommand &cmd) {
    if (!CompetitionGate::allowed()) return;
    switch (cmd.type) {
      case CMD_PIN_MODE:
        pinMode(cmd.pin, cmd.value);
        if(cmd.value==OUTPUT)CompetitionGate::noteDigitalOutput(cmd.pin);
        if (cmd.pin >= 0 && cmd.pin < kUserPinCount) pullupPins[cmd.pin] = (cmd.value == INPUT_PULLUP);
        break;
      case CMD_DIGITAL_WRITE:
        pinMode(cmd.pin, OUTPUT);
        CompetitionGate::noteDigitalOutput(cmd.pin);
        digitalWrite(cmd.pin, cmd.value);
        break;
      case CMD_ANALOG_WRITE:
        pwmMgr.dynamicAnalogWrite(cmd.pin, cmd.value);
        break;
      case CMD_DELAY:
        {
          int remaining = numericArg(cmd, cmd.delay_ms);   // 負值視為 0
          while (remaining > 0) {
            if (pendingProgram || (phased && phaseCancelled) || !CompetitionGate::allowed()) break;
            int step = remaining > 10 ? 10 : remaining;
            programYield(step);
            remaining -= step;
          }
        }
        break;
      case CMD_MOTOR:
        if (cmd.direction == 'P') {
          setMotorDuty(cmd.motor_id, numericArg(cmd, cmd.speed), MOTOR_MODE_PWM); // 內部夾 ±100
          resetMotorControlState(cmd.motor_id);
        } else if (cmd.direction == 'X') {
          if (cmd.motor_id == 0) {
            stopAllRuntime();
          } else {
            stopMotorRuntime(cmd.motor_id);
          }
        } else {
          motorCtrl.controlMotor(cmd.motor_id, cmd.direction, cmd.speed);
          if (cmd.motor_id >= 1 && cmd.motor_id <= NUM_MOTORS) {
            int duty = constrain((int)(cmd.speed * 100L / 255L), 0, 100);
            if (cmd.direction == 'B' || cmd.direction == 'b') duty = -duty;
            if (cmd.direction == 'R' || cmd.direction == 'r') duty = 0;
            motorState[cmd.motor_id].mode = duty == 0 ? MOTOR_MODE_IDLE : MOTOR_MODE_PWM;
            motorState[cmd.motor_id].duty = duty;
          }
        }
        break;
      case CMD_MOTOR_POSITION:
        if (cmd.motor_id >= 1 && cmd.motor_id <= NUM_MOTORS &&
            MOTOR_CAPS[cmd.motor_id - 1].has_encoder && encoder) {
          const long argCentiDeg = (long)numericArg(cmd, cmd.angle);
          long targetCentiDeg = cmd.direction == 'R'
              ? ticksToCentiDeg(moveByBaseTicks(cmd.motor_id)) + argCentiDeg
              : argCentiDeg;
          startMotorPositionMove(cmd.motor_id, centiDegToTicks(targetCentiDeg), "PROG", true);
          updateAngleControl();
        }
        break;
      case CMD_MOTOR_ZERO:
        zeroMotorPosition(cmd.motor_id);
        break;
      case CMD_MOTOR_SPEED:
        if (cmd.motor_id >= 1 && cmd.motor_id <= NUM_MOTORS &&
            MOTOR_CAPS[cmd.motor_id - 1].has_encoder && encoder) {
          MotorRuntimeState &state = motorState[cmd.motor_id];
          const int rpm = numericArg(cmd, cmd.speed);
          if (rpm == 0) {
            stopMotorRuntime(cmd.motor_id);
          } else {
            state.mode = MOTOR_MODE_SPEED;
            state.rpmCmd = (float)rpm;
            state.rampedRpmCmd = state.rpmMeas;
            state.speedIntegral = 0.0f;
            state.speedLastError = 0.0f;
            state.lastSampleMs = 0;
          }
        }
        break;
      case CMD_SERVO:
        if (cmd.servo_id >= 1 && cmd.servo_id <= NUM_SERVOS) {
          readUnsetAccessory = false;
          const int target = numericArg(cmd, cmd.angle);
          // On first handoff, an unwritten slider has no angle; an explicit 0 is valid.
          if (phased && lease.phase() == 3 && readUnsetAccessory) break;
          servoDeg[cmd.servo_id] = constrain(target, 0, 180);
          servoCtrl.controlServo(cmd.servo_id, servoDeg[cmd.servo_id]);
        }
        break;
      case CMD_IF: {
        bool branch = readBlocklyValue(cmd) != 0;
        executeCommandList(branch ? cmd.nested_commands_then
                                  : cmd.nested_commands_else);
        break;
      }
      case CMD_CALL: {
        if (cmd.value < 0 || (size_t)cmd.value >= procedures.size()) break;
        const BlocklyProcedure &proc = procedures[cmd.value];
        // 先求出全部參數值再寫入，避免參數之間互相影響（例如 f(b, a)）
        std::vector<int> values;
        values.reserve(cmd.argExprs.size());
        for (const auto &e : cmd.argExprs) values.push_back(evaluateValueExpression(e));
        for (size_t p = 0; p < proc.params.size() && p < values.size(); p++) {
          setRuntimeVariable(proc.params[p], values[p]);
        }
        executeCommandList(proc.body);
        break;
      }
      case CMD_REPEAT: {
        // 次數只在進入時算一次(與 Blockly 語意相同);每圈讓出,新程式到達即跳出
        int times = readBlocklyValue(cmd);
        for (int i = 0; i < times && !pendingProgram && !(phased && phaseCancelled) && CompetitionGate::allowed(); i++) {
          executeCommandList(cmd.nested_commands_then);
          programYield(1);
        }
        break;
      }
      case CMD_WHILE: {
        // WHILE: 條件成立就繼續;UNTIL: 條件成立就停止。每圈重新評估條件
        const bool until = cmd.direction == 'U';
        while (!pendingProgram && !(phased && phaseCancelled) && CompetitionGate::allowed()) {
          const bool cond = readBlocklyValue(cmd) != 0;
          if (cond == until) break;
          executeCommandList(cmd.nested_commands_then);
          programYield(1);
        }
        break;
      }
      case CMD_PRINT: {
        int result = readBlocklyValue(cmd);

        if (cmd.direction == 'S') {
          Serial.printf("[PROG] serial_print=%d\n", result);
          break;
        }

        if (millis() - lastMsgPrintTime < 50) break;
        lastMsgPrintTime = millis();

        if (sendJsonResponseCallback) {
          DynamicJsonDocument respDoc(256);
          if (cmd.pin >= 0) {
            respDoc["message"] = cmd.message + "(" + String(cmd.pin) + ")=" + String(result);
          } else {
            respDoc["message"] = cmd.message + "=" + String(result);
          }
          sendJsonResponseCallback(respDoc, replyChannel);
          waitingForResponse = true;
        }
        break;
      }
      case CMD_TCS_CONFIG:
        if (downstreamMode) {
          if (cmd.direction == 'G') colorSensor.setGain(cmd.value);
          else colorSensor.setCycles(cmd.value);
        }
        break;
      case CMD_OLED: {
        if (!downstreamMode || oledErrorReported) break;
        const String text = cmd.direction == 'V' ? String(readBlocklyValue(cmd)) : cmd.message;
        if (!oledDisplay.write(cmd.oledAddress, cmd.angle, text, cmd.direction == 'C')) {
          oledErrorReported = true;
          sendError("oled_not_found");
        }
        break;
      }
      case CMD_AMB82_SET_MODE:
        switchVisionMode(uint8_t(cmd.value));
        break;
      case CMD_PLOT: {
        // 先看節流再讀值：要丟掉的那筆不必去量（超音波一次最多卡 30ms）
        PlotSeriesClock &clock = plotClockFor(cmd.plotSeries);
        const unsigned long now = millis();
        if (clock.lastMs != 0 && now - clock.lastMs < 50) break;
        clock.lastMs = now;
        int result = readBlocklyValue(cmd);
        if (sendJsonResponseCallback) {
          DynamicJsonDocument respDoc(256);
          respDoc["type"] = "plot";
          respDoc["series"] = cmd.plotSeries;
          respDoc["value"] = result;
          if (cmd.plotUnit.length()) respDoc["unit"] = cmd.plotUnit;
          respDoc["t"] = (uint32_t)millis();
          sendJsonResponseCallback(respDoc, replyChannel);
        }
        break;
      }
      case CMD_VARIABLE_DECLARE:
        setRuntimeVariable(cmd.variableName, getRuntimeVariable(cmd.variableName));
        break;
      case CMD_VARIABLE_SET:
        setRuntimeVariable(cmd.variableName, readBlocklyValue(cmd));
        break;
      case CMD_MATH_CHANGE:
        setRuntimeVariable(cmd.variableName,
                           getRuntimeVariable(cmd.variableName) + readBlocklyValue(cmd));
        break;
      case CMD_MATCH_DRIVE:
        if (phased && lease.phase() == 1) {
          memcpy(axes, cmd.axes, sizeof(axes));
          publishPhase();
        }
        break;
      case CMD_EMIT_EVENT:
        if (externalFunctions_ && !(phased && cmd.funcIdx >= 8)) externalFunctions_->emitEvent(cmd.funcIdx);
        break;
      case CMD_FUNC_SET:
        if (phased && cmd.funcIdx >= 8) break;
        // 把值寫回註冊表，主機下次讀 0x66 / 0x67 就看得到（契約 §6.2 的反向）。
        // setValue() 自己會把數位功能正規化成 0/1，並擋掉越界的 idx。
        if (externalFunctions_ && cmd.funcIdx >= 0 && cmd.funcIdx < BlocklyFunctions::kMaxFunctions && externalFunctions_->role(cmd.funcIdx) != 3) {
          externalFunctions_->setValue(static_cast<uint8_t>(cmd.funcIdx),
                                       static_cast<int16_t>(readBlocklyValue(cmd)));
        }
        break;
      default:
        break;
    }
  }

  void executeSetupCommands() {
    Serial.println("[PROG] Executing setup commands...");
    executeCommandList(setupCommands);
    Serial.println("[PROG] Setup complete.");
  }

  // jsonTask 每拍（10ms）呼叫一次：整段 loop 跑完一圈，與 repeat / while 本體的執行方式一致。
  // （舊版每拍只跑一條，loop 有 N 個積木就額外多出 N×10ms，放進 repeat 前後時序不同。）
  // 指令之間由 executeCommandList 維持控制節拍，不會因一圈很長而餓死角度控制。
#if I2C_SLAVE_MODE
  const char *networkSettingsError() {
    if (hostPhaseOwnsOutputs()) return "match_active";
    return accessoryOwner().hostOwns() ? "accessory_host" : nullptr;
  }
  void scheduleNetworkReload(uint32_t delayMs = 800) {
    uint32_t due = millis() + delayMs;
    networkReloadAt.store(due ? due : 1);
  }
  bool takeNetworkReload(uint32_t now) {
    uint32_t due = networkReloadAt.load();
    return due && int32_t(now - due) >= 0 && networkReloadAt.compare_exchange_strong(due, 0);
  }
#endif
  bool hostPhaseOwnsOutputs() {
    portENTER_CRITICAL(&phaseMux);
    const bool owned = phasePage[4] != 0 && (static_cast<uint16_t>(phasePage[5]) >> 14) != 0;
    portEXIT_CRITICAL(&phaseMux);
    return owned;
  }

  bool copyPhasePage(int16_t *out) {
    portENTER_CRITICAL(&phaseMux);
    const bool enabled = phasePage[4] != 0;
    if (enabled) memcpy(out, phasePage, sizeof(phasePage));
    portEXIT_CRITICAL(&phaseMux);
    return enabled;
  }

  bool acceptPhaseValue(uint8_t slot, int16_t value, uint32_t received) {
    if (!phased) return false;
    servicePhase();
    if (millis() - received >= 300) return true;
    if (slot < 8) return lease.phase() != 3 && !(threeBoardPhase && lease.phase()==1);
    if (slot==13 && threeBoardPhase && lease.phase()==3) {
      ps4Buttons=uint16_t(value);
      ps4ButtonsAt=received;
      return true;
    }
    if (slot==14 && !lease.phase() && (uint16_t(value)==0x5c00 || uint16_t(value)==0x5d00)) {
      manualPractice=uint16_t(value)==0x5d00;
      threeBoardPhase=true;
      phaseZeroMask=0;
      publishPhase();
      return true;
    }
    if (slot == 14 && lease.phase() == 0 && (uint16_t(value) & 0xff00) == 0x5a00) {
      threeBoardPhase=manualPractice=false;
      phaseZeroMask = uint8_t(value);
      publishPhase();
    }
    if (slot != 15 || (phaseZeroMask < 0 && (uint16_t(value) >> 14))) return true;
    const auto previous = lease.phase();
    const auto update = lease.accept(static_cast<uint16_t>(value), received, millis(), threeBoardPhase && manualPractice);
    if (update == KitPhaseLease::Change) {
      cancelPhaseOutputs();
      if (previous && !lease.phase()) phaseZeroMask = -1;
      autoPending = lease.phase() == 1;
      if (autoPending) runtimeVariables.clear();
      publishPhase();
    }
    return true;
  }

  void cancelPhaseOutputs() {
    requestProgramStop(true);
    ps4Buttons=0;
    if (threeBoardPhase && externalFunctions_) {
      for (unsigned i=0;i<8;++i)
        if (externalFunctions_->hostWritable(i)) externalFunctions_->clearInput(i);
    }
    if (externalFunctions_ && phaseZeroMask >= 0) {
      for (unsigned i = 0; i < 8; ++i)
        if (phaseZeroMask & (1u << i)) externalFunctions_->setValue(i, 0);
    }
  }

  void servicePhase() {
    if (!phased) return;
    if (lease.expire(millis())) {
      cancelPhaseOutputs();
      phaseZeroMask = -1;
    }
    publishPhase();
  }

  void executeLoopCommands() {
    if (phased) {
      if (pendingProgram) return;
      const bool autonomous = lease.phase() == 1 && autoPending;
      if (!autonomous && lease.phase() != 3) return;
      autoPending = false;
      phaseCancelled = false;
      for (const auto &proc : procedures)
        if (proc.name == (autonomous ? "__kit_match_auto" : "__kit_match_manual"))
          executeCommandList(proc.body);
      if (autonomous) {
        stopAllRuntime();
        memset(axes,0,sizeof(axes));
        publishPhase();
      }
      return;
    }
    if (pendingProgram || loopCommands.empty()) return;
    executeCommandList(loopCommands);
  }
};

#endif // COMMAND_PROCESSOR_H
