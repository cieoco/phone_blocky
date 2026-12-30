#include "CommandProcessor.h"
#include "CommChannel.h"
#include "EncoderHandler.h"
#include "MotorController.h"
#include "PWMManager.h"
#include "ServoController.h"
#include "WebServerHandler.h"
#include "config.h"
#include "competition/Student.h"
#include <Arduino.h>
#include <WiFi.h>

// 從機模式（env:esp32dev_i2c）：掛 i2cESP32 主機匯流排，**同時**啟動 WiFi。
//
// 這裡原本寫著「WiFi 完全不啟動，兩者互斥」，依據是 docs/i2c_slave_sdd.md §7.1。
// 2026-08-23／08-25 重測推翻了那個結論：六組設定 + 四個真人操作網頁的負載窗口
// （共 240 秒），含 AP_STA + Web 伺服器 + i2c_slave_task 原生 prio 20，全部零
// loop 警告、零 bus recovery、底盤 0x30 全程 healthy 100%、本板 dropped=0。
// 詳見 robot repo 的 blockly_module_contract_sdd.md §8.1。
#ifndef I2C_SLAVE_MODE
#define I2C_SLAVE_MODE 0
#endif

#if I2C_SLAVE_MODE
#include "I2CSlaveBridge.h"
#include <esp_mac.h>
#endif

// 示範功能表開關。Blockly「對外功能」積木完成後應改為 0 並移除相關程式碼。
// 硬編示範功能表。階段 D（Blockly「對外功能」積木）完成後預設關閉——功能表
// 現在由學生拉的積木經 PROG JSON 決定。留著是為了在沒有任何存檔程式時，
// 還能單獨驗證主機端的 0x64-0x67 路徑；要用就在 build_flags 加
// -D BLOCKLY_FUNC_DEMO=1。
#ifndef BLOCKLY_FUNC_DEMO
#define BLOCKLY_FUNC_DEMO 0
#endif

const int servo1Pin = SERVO1_PIN;
const int servo2Pin = SERVO2_PIN;

// 建立全域物件
PWMManager pwmManager;
MotorController motorController;
ServoController servoController(servo1Pin, servo2Pin);
EncoderHandler encoderHandler;
CommandProcessor cmdProcessor(motorController, servoController, encoderHandler,
                              pwmManager);
WebServerHandler webServerHandler(cmdProcessor);

#if I2C_SLAVE_MODE
I2CSlaveBridge i2cBridge(cmdProcessor);

// -- 8.1 WiFi/I2C 共存實驗 --------------------------------------------
// 見 robot repo 的 docs/architecture/blockly_module_contract_sdd.md 8.1。
//
// 待驗證的假設：Arduino core 2.0.17 的 i2c_slave_task 優先權 20，會被 WiFi task
// （優先權 23）搶佔。關鍵在 esp32-hal-i2c-slave.c 的 TX 分支——callback 回來之後
// 才呼叫 i2c_ll_stretch_clr()，也就是說 task 沒被排到時，從機硬體是「一直拉低
// SCL 做 clock stretching」，主機的交易整個卡在匯流排上。這才是 2026-07-07 實測
// 主機 loop time 1-2s 的機制。
//
// 該 task 的 TX 路徑只是把預先備妥的 txBuffer_ 寫出去（微秒級），平時阻塞在
// xQueueReceive(portMAX_DELAY)，因此把它提到 WiFi 之上不應餓死 WiFi。
//
// 三組設定用序列指令即時切換，同一顆韌體、同一次開機量完：
//   （開機預設）WiFi 未啟動、優先權 20  -> 基準線
//   EXP PRIO 24                        -> 對照組（WiFi 仍未啟動）
//   EXP WIFI ON                        -> 實驗組（WiFi + 高優先權）
//   EXP PRIO 20                        -> SDD 記錄的失效組態

static void expReportI2cTaskPriority(const char *tag) {
  TaskHandle_t handle = xTaskGetHandle("i2c_slave_task");
  if (handle == nullptr) {
    Serial.printf("[EXP] %s: i2c_slave_task 找不到\n", tag);
    return;
  }
  Serial.printf("[EXP] %s: i2c_slave_task prio=%u\n", tag,
                (unsigned)uxTaskPriorityGet(handle));
}

static void expSetI2cTaskPriority(int prio) {
  if (prio < 0 || prio >= configMAX_PRIORITIES) {
    Serial.printf("[EXP] prio %d 超出範圍 0..%d\n", prio,
                  (int)configMAX_PRIORITIES - 1);
    return;
  }
  TaskHandle_t handle = xTaskGetHandle("i2c_slave_task");
  if (handle == nullptr) {
    Serial.println("[EXP] i2c_slave_task 找不到，優先權未變更");
    return;
  }
  const UBaseType_t before = uxTaskPriorityGet(handle);
  vTaskPrioritySet(handle, (UBaseType_t)prio);
  Serial.printf("[EXP] i2c_slave_task prio %u -> %u（WiFi task = 23）\n",
                (unsigned)before, (unsigned)uxTaskPriorityGet(handle));
}

static void expHandleCommand(const String &line) {
  String rest = line.substring(3);
  rest.trim();
  // 動詞比對用大寫，但參數（SSID/密碼）必須保留原始大小寫。
  String upper = rest;
  upper.toUpperCase();

  if (upper == "REBOOT") {
    Serial.println("[EXP] 重新開機（取得乾淨基準線）");
    Serial.flush();
    delay(50);
    ESP.restart();
    return;
  }
  if (accessoryOwner().hostOwns() && (upper == "WIFI ON" || upper.startsWith("WIFI STA "))) {
    Serial.println("[EXP] Release accessories on the host before enabling Blockly Wi-Fi.");
    return;
  }
  if (upper.startsWith("WIFI STA ")) {
    // 憑證由序列指令帶入，不寫進原始碼。純 STA、不起 AP 與 Web 伺服器，
    // 目的是單獨隔離出 WiFi task 對 i2c_slave_task 的排程影響。
    String args = rest.substring(9);
    args.trim();
    const int space = args.indexOf(' ');
    if (space <= 0) {
      Serial.println("[EXP] 用法：EXP WIFI STA <ssid> <password>");
      return;
    }
    const String ssid = args.substring(0, space);
    String pass = args.substring(space + 1);
    pass.trim();
    Serial.printf("[EXP] 連線 STA ssid=%s（密碼 %u 字元）\n", ssid.c_str(),
                  (unsigned)pass.length());
    WiFi.mode(WIFI_STA);
    WiFi.begin(ssid.c_str(), pass.c_str());
    const unsigned long deadline = millis() + 15000;
    while (WiFi.status() != WL_CONNECTED && millis() < deadline) {
      delay(200);
    }
    if (WiFi.status() == WL_CONNECTED) {
      Serial.printf("[EXP] STA 已連線 ip=%s rssi=%d\n",
                    WiFi.localIP().toString().c_str(), (int)WiFi.RSSI());
    } else {
      Serial.println("[EXP] STA 連線逾時——本階段數據不可用");
    }
    expReportI2cTaskPriority("STA 連線後");
    return;
  }
  if (upper == "WIFI ON") {
    // 實驗可從純 STA 切換到 AP、STA 與完整網頁服務。
    Serial.println("[EXP] === 啟動 WiFi + Web 伺服器（完整堆疊）===");
    webServerHandler.begin();
    expReportI2cTaskPriority("WiFi 啟動後");
    return;
  }
  if (upper == "WIFI OFF") {
    WiFi.mode(WIFI_OFF);
    Serial.println("[EXP] WiFi 已關閉（Web 伺服器物件仍在，但無流量）");
    return;
  }
  if (upper.startsWith("PRIO")) {
    String value = upper.substring(4);
    value.trim();
    expSetI2cTaskPriority(value.toInt());
    return;
  }
  if (upper == "STATUS") {
    Serial.printf("[EXP] wifi_started=%d wifi_mode=%d sta_connected=%d rssi=%d\n",
                  WiFi.getMode() != WIFI_OFF ? 1 : 0, (int)WiFi.getMode(),
                  WiFi.status() == WL_CONNECTED ? 1 : 0, (int)WiFi.RSSI());
    expReportI2cTaskPriority("目前");
    I2CSlaveBridge::Stats st = i2cBridge.getStats();
    Serial.printf("[EXP] i2c rx=%lu bad_cmd=%lu not_ready=%lu dropped=%lu\n",
                  (unsigned long)st.rxCount, (unsigned long)st.badCmdCount,
                  (unsigned long)st.notReadyCount, (unsigned long)st.droppedCount);
    return;
  }
  Serial.println("[EXP] 用法：EXP REBOOT / EXP WIFI STA <ssid> <pw> / EXP WIFI ON|OFF / EXP PRIO <0-24> / EXP STATUS");
}
#endif

// JSON 處理任務
void jsonTask(void *pvParameters) {
  for (;;) {
#if COMPETITION_COMPETITOR
    if(!Student::managed())webServerHandler.checkWebSocketTimeout();
    Student::step(webServerHandler.isSerialMode());
    vTaskDelay(1 / portTICK_PERIOD_MS);
#else
    static unsigned long lastPrint = 0;

#if !I2C_SLAVE_MODE
    // 檢查 WebSocket 連接超時
    webServerHandler.checkWebSocketTimeout();
#endif

    // 在安全點套用 WS/序列任務解析好的新 PROG 程式（跨核心交接，避免向量懸空）
    cmdProcessor.applyPendingProgramIfAny();

#if I2C_SLAVE_MODE
    // 同一個「安全點落地」原則：I2C callback 只解析排隊，動作在此執行。
    cmdProcessor.servicePhase();
    i2cBridge.service();
    // I2C 周邊看門狗。必須在主迴圈呼叫：它會 Wire.end()，而那會
    // vTaskDelete(i2c_slave_task)——在 callback 內呼叫等於刪掉自己。
    i2cBridge.checkLink();
#endif

    webServerHandler.servicePanel();
    // 只有在 Serial 控制模式未啟用時才執行 PROG 模式 loop 指令
    if (!webServerHandler.isSerialMode()) {
      cmdProcessor.executeLoopCommands();
      cmdProcessor.updateAngleControl(); // 角度控制每拍都跑（不再因新指令而跳拍）
    }
    if (millis() - lastPrint > 1000) {
      lastPrint = millis();
#if I2C_SLAVE_MODE
      // 診斷只能在主迴圈列印：I2C callback 內禁止 Serial（SDD §7.1）
      static uint32_t lastRxCount = 0;
      I2CSlaveBridge::Stats st = i2cBridge.getStats();
      if (st.rxCount != lastRxCount) {
        lastRxCount = st.rxCount;
        Serial.printf(
            "[I2C] rx=%lu bad_cmd=%lu not_ready=%lu dropped=%lu last=0x%02X"
            " wd=%lu/%u\n",
            (unsigned long)st.rxCount, (unsigned long)st.badCmdCount,
            (unsigned long)st.notReadyCount, (unsigned long)st.droppedCount,
            st.lastCommand, (unsigned long)st.linkRecoveries,
            (unsigned)st.linkBackoffShift);
      }
#endif
    }
    vTaskDelay(10 / portTICK_PERIOD_MS); // 高頻率運行
#endif
  }
}

// 新的任務，專門處理 Serial 指令解析與執行
void serialTask(void *pvParameters) {
  vTaskDelay(100 / portTICK_PERIOD_MS); // 開機初期延遲，避免搶資源
  for (;;) {
    if (Serial.available()) {
      String line = Serial.readStringUntil('\n');
      line.trim();
      if (line.length() == 0)
        continue; // 跳過空行或雜訊
      // JSON cmd 行（{...}）與 WebSocket 共用同一個 router，回應走 SERIAL 通道；
      // 不受 serialMode 限制，USB 不需先連 WiFi 即可下 JSON 指令。
      if (line.startsWith("{")) {
#if I2C_SLAVE_MODE
        if (webServerHandler.usbModuleAddress(line) || webServerHandler.usbWifiSetup(line)) continue;
#endif
#if !COMPETITION_COMPETITOR
        if (webServerHandler.usbAmb82Direct(line)) continue;
#endif
#if COMPETITION_COMPETITOR
        if(!Student::submit(line, Comm::CH_SERIAL))Serial.println("{\"ok\":false,\"err\":\"queue_full\"}");
#else
        cmdProcessor.processCommands(line, Comm::CH_SERIAL);
#endif
#if I2C_SLAVE_MODE
        // 共存實驗指令不受 serialMode 閘門限制——從機模式下 serialMode 為 false，
        // 掛在閘門後面會永遠收不到。
      } else if (line.startsWith("EXP")) {
        expHandleCommand(line);
#endif
      } else if (webServerHandler.isSerialMode()) {
        Student::MutationGuard competitionGuard;
        if (!competitionGuard.allowed()) {Serial.println("{\"ok\":false,\"err\":\"competition_locked\"}");continue;}
        String jsonStr;
        if (line.startsWith("M")) {
          int firstComma = line.indexOf(',');
          int secondComma = line.indexOf(',', firstComma + 1);
          int motor = line.substring(1, firstComma).toInt();
          char direction = line.charAt(firstComma + 1);
          int speed = line.substring(secondComma + 1).toInt();
          motorController.controlMotor(motor, direction, speed);
          Serial.println("OK");
        } else if (line.startsWith("S")) {
          int firstComma = line.indexOf(',');
          int servo = line.substring(1, firstComma).toInt();
          int angle = line.substring(firstComma + 1).toInt();
          servoController.controlServo(servo, angle);
          Serial.println("OK");
        } else if (line.startsWith("READ,")) {
          // 先用逗號分割
          int comma1 = line.indexOf(',');
          int comma2 = line.indexOf(',', comma1 + 1);
          int comma3 = line.indexOf(',', comma2 + 1);

          String cmd = line.substring(0, comma1); // "READ"
          String type =
              (comma2 == -1)
                  ? ""
                  : line.substring(comma1 + 1, comma2); // "D"、"A"、"DP"、"US"
          String param1 =
              (comma2 == -1)
                  ? ""
                  : ((comma3 == -1) ? line.substring(comma2 + 1)
                                    : line.substring(comma2 + 1, comma3));
          String param2 = (comma3 == -1) ? "" : line.substring(comma3 + 1);

          if (amb82direct::ownsPin(param1.toInt()) ||
              (type == "US" && amb82direct::ownsPin(param2.toInt()))) {
            Serial.println("amb82_uart_conflict");
          } else if (type == "D") {
            int pin = param1.toInt();
            pinMode(pin, INPUT);
            int val = digitalRead(pin);
            Serial.printf("D%d=%d\n", pin, val);
          } else if (type == "DP") {
            int pin = param1.toInt();
            pinMode(pin, INPUT_PULLUP);
            int val = digitalRead(pin);
            Serial.printf("DP%d=%d\n", pin, val);
          } else if (type == "A") {
            int pin = param1.toInt();
            int val = analogRead(pin);
            Serial.printf("A%d=%d\n", pin, val);
          } else if (type == "US") {
            int trigPin = param1.toInt();
            int echoPin = param2.toInt();
            pinMode(trigPin, OUTPUT);
            pinMode(echoPin, INPUT);
            digitalWrite(trigPin, LOW);
            delayMicroseconds(2);
            digitalWrite(trigPin, HIGH);
            delayMicroseconds(10);
            digitalWrite(trigPin, LOW);
            long duration = pulseIn(echoPin, HIGH, 30000);
            long distance = duration * 0.034 / 2;
            Serial.printf("US,%d,%d=%ld\n", trigPin, echoPin, distance);
          } else {
            Serial.println("無效的 READ 指令格式");
          }
        } else {
          Serial.println("無效的指令格式");
        }
        // 指令處理完後，清空序列緩衝區，避免殘留舊值
        while (Serial.available())
          Serial.read();
      }
    }

    // 高頻率 Serial 處理 (用於網頁和Serial控制)
    vTaskDelay(1 / portTICK_PERIOD_MS);
  }
}

void setup() {
  Serial.begin(115200);
  delay(1000); // 等待序列埠穩定
#if COMPETITION_COMPETITOR
  Student::boot();
#endif

  Serial.println("");
  Serial.println("========================================");
  Serial.println("       ESP32 控制系統啟動中...        ");
  Serial.println("========================================");

  Serial.println("[初始化] PWM 管理器...");
  pwmManager.initChannels();

  Serial.println("[初始化] 馬達控制器...");
  motorController.begin();

  Serial.println("[初始化] 舵機控制器...");
  servoController.initServo();

  Serial.println("[初始化] 編碼器處理器...");
  encoderHandler.begin();

  // 建立回呼讓 CommandProcessor 能回傳 JSON
  cmdProcessor.setSendJsonResponseCallback([](const DynamicJsonDocument& d,uint8_t channel){
#if COMPETITION_COMPETITOR
    if(d["ok"]==false || d.containsKey("err"))Student::commandError();
#endif
    WebServerHandler::sendJsonResponse(d,channel);
  });

#if !COMPETITION_COMPETITOR
  // AMB82 直連必須在 autorun 之前決定：程式解析要知道 GPIO32/26 是否已被 UART2 佔用。
  if (amb82direct::begin([](const uint8_t *frame, int length) {
        cmdProcessor.receiveDirectVision(frame, length);
      })) {
    Serial.printf("[AMB82] 直連已啟用：UART2 RX=GPIO%d TX=GPIO%d 115200 8N1\n",
                  AMB82_UART_RX_PIN, AMB82_UART_TX_PIN);
  } else {
    if (amb82direct::enabled()) Serial.printf("[AMB82] 直連初始化失敗 %s\n", amb82direct::health(0,0));
    else Serial.println("[AMB82] 直連未啟用（可在 set.html 開啟，下次開機生效）");
  }
#endif

#if I2C_SLAVE_MODE
  // I2C 從機先起來，再啟動 WiFi。順序有意義：WiFi 的 STA 連線最多會阻塞
  // setup() 10 秒，而 I2C 的 callback 跑在 i2c_slave_task、不受 setup() 影響，
  // 所以先 begin() 的話，那 10 秒裡主機仍讀得到這塊板。
  Serial.println("[初始化] I2C 從機橋接層...");
  uint8_t staMac[6];
  if (esp_read_mac(staMac, ESP_MAC_WIFI_STA) == ESP_OK) i2cBridge.setStaMac(staMac);
  moduleAddress::active() = moduleAddress::stored();
  i2cBridge.begin(moduleAddress::active(), I2C_SLAVE_SDA_PIN, I2C_SLAVE_SCL_PIN);
  // 依實際結果印。原本無條件印「已啟動」，begin() 失敗也照印 —— 開機日誌看起來
  // 一切正常、主機卻掃不到這個位址，會把人推去查接線。2026-08-25 實際遇到：
  // 日誌同時出現 "slave begin FAILED" 與下一行的「已啟動」，自相矛盾。
  // 看門狗會在背景重試，所以失敗不是終局，但日誌必須說實話。
  if (i2cBridge.isInitialized()) {
    Serial.printf("[I2C] slave addr=0x%02X sda=%d scl=%d freq=%lu\n",
                  moduleAddress::active(), I2C_SLAVE_SDA_PIN, I2C_SLAVE_SCL_PIN,
                  (unsigned long)I2C_SLAVE_FREQ);
  } else if (!moduleAddress::active()) {
    Serial.println("[I2C] 位址設定損壞，請在相關設定頁修復後重啟");
  } else {
    Serial.printf("[I2C] slave 啟動失敗 addr=0x%02X（看門狗將重試）\n",
                  moduleAddress::active());
  }
  // 對外功能註冊表的擁有者是 I2CSlaveBridge，寫入者是直譯器。注入而非讓
  // CommandProcessor 直接 include I2CSlaveBridge：後者建構時就吃
  // CommandProcessor&，反向 include 會造成循環相依。
  cmdProcessor.setExternalFunctions(&i2cBridge.functions());
  cmdProcessor.setI2cOwnershipHook([](bool downstream) {
    i2cBridge.setSuspended(downstream);
  });

  // 程式在 delay / 迴圈裡時 jsonTask 回不到頂層；靠這個掛鉤（jsonTask 情境、約每 10ms）
  // 照常落地主機命令與跑看門狗，主機的 STOP_ALL、0x65 設定值不必等 delay 結束。
  cmdProcessor.setProgramServiceHook([]() {
    cmdProcessor.servicePhase();
    i2cBridge.service();
    i2cBridge.checkLink();
    webServerHandler.servicePanel();
  });

  // 硬體檢測頁的「I2C 從機連線」項目要讀得到橋接統計。用無捕獲 lambda 轉成函式
  // 指標注入，CommandProcessor 就不必認識 I2CSlaveBridge（避免循環 include）。
  cmdProcessor.setI2cStatsProvider([](JsonObject &out) {
    I2CSlaveBridge::Stats st = i2cBridge.getStats();
    out["address"] = moduleAddress::active();
    out["sda"] = I2C_SLAVE_SDA_PIN;
    out["scl"] = I2C_SLAVE_SCL_PIN;
    out["initialized"] = i2cBridge.isInitialized();
    out["rx"] = st.rxCount;
    out["bad_cmd"] = st.badCmdCount;
    out["not_ready"] = st.notReadyCount;
    out["dropped"] = st.droppedCount;
    out["last_command"] = st.lastCommand;
    out["last_comm_ms"] = st.lastCommMs;
    out["since_last_ms"] = st.lastCommMs ? (millis() - st.lastCommMs) : 0;
    out["link_recoveries"] = st.linkRecoveries;
  });
  // 把已存檔程式宣告的功能表載回來（不受 autorun 開關影響，理由見該函式註解）。
  cmdProcessor.loadStoredFunctionTable();

  // 開機自動執行存檔程式。從機模式**必須**做這件事：功能表載回來只是讓主機
  // 「看得到」有哪些自定動作，但真正去讀那些值、驅動馬達的是 Blockly 程式的
  // loop。沒有它，主機按了按鈕什麼也不會發生，得有人開網頁按一次「執行」——
  // 那正好違反「不用電腦就能生成子系統」的目標。
  //
  // 回應走序列埠：從機模式沒有 WebSocket，送 CH_WS 只會寫進一個沒人聽的 ws。
  // runAutorunProgramIfEnabled() 只依賴 ProgramStore（NVS，非 LittleFS）與
  // cmdProcessor，不需要 Web 伺服器已啟動。
  webServerHandler.runAutorunProgramIfEnabled(Comm::CH_SERIAL);

  // 從機模式也啟動 WiFi 與 Web 伺服器。
  //
  // 原本不啟動，依據是 docs/i2c_slave_sdd.md §7.1：WiFi task（prio 23）會搶佔
  // i2c_slave_task（prio 20），2026-07-07 實測主機 loop time 被拉到 1-2 秒。
  // 2026-08-23／08-25 重測推翻了「必須互斥」這個結論——六組設定加四個真人負載
  // 窗口（共 240 秒），含 AP_STA + Web 伺服器 + prio 20，全部零 loop 警告、
  // 零 bus recovery、底盤 0x30 全程 healthy 100%、本板 dropped=0。
  // 證據：robot repo 的 tests/test_runner/logs/i2c_wifi_{coexist,manual}_*.json，
  // 結論寫在 blockly_module_contract_sdd.md §8.1。
  //
  // 為什麼非做不可：沒有 WiFi 的從機模式已經沒有使用情境了。學生一定要能改
  // Blockly 程式，而**任何會重開機的動作都會讓網頁永久消失**——存 WiFi 設定
  // （set.html 存完就 ESP.restart()）、按重置、拔電都算。修正前唯一的救法是
  // 接電腦下序列指令，這與「完全不用電腦就能生成子系統」直接矛盾。
  //
  // 開機提供 AP 與 STA，交給主控後由 wifiTick() 暫停網路，交還即恢復。
  // 有憑證才嘗試 STA、逾時 10 秒，連不上就只剩 AP。
  Serial.println("[初始化] Web 伺服器（從機模式共存）...");
  webServerHandler.begin();

#if BLOCKLY_FUNC_DEMO
  // 示範功能表：只在沒有任何存檔程式時才有意義，用來單獨驗證主機端路徑。
  {
    BlocklyFunctions &fn = i2cBridge.functions();
    fn.declare(0, BlocklyFunctions::kTypeReadable);  // 數位、可回讀 -> switch
    fn.declare(1, 0);                                // 數位、唯寫   -> button
    fn.declare(2, BlocklyFunctions::kTypeAnalog |
                      BlocklyFunctions::kTypeReadable); // 類比、可回讀 -> slider
    fn.declare(3, BlocklyFunctions::kTypeAnalog);       // 類比、唯寫
    fn.bumpGeneration();
    Serial.printf("[FUNC] 示範功能表：n=%u gen=%u（暫時，待 Blockly 積木取代）\n",
                  (unsigned)fn.count(), (unsigned)fn.generation());
  }
#endif

  expReportI2cTaskPriority("開機基準");
  Serial.println("[EXP] 共存實驗：EXP REBOOT / EXP WIFI STA <ssid> <pw> / EXP WIFI ON|OFF / EXP PRIO <n> / EXP STATUS");
#else
#if !COMPETITION_COMPETITOR
  static BlocklyFunctions localFunctions;
  cmdProcessor.setExternalFunctions(&localFunctions);
  cmdProcessor.loadStoredFunctionTable();
  cmdProcessor.setProgramServiceHook([](){ webServerHandler.servicePanel(); });
#endif
  Serial.println("[初始化] Web 伺服器...");
  webServerHandler.begin();

  // 開機 autorun:若 NVS 有存檔且 autorun flag 開,自動載入並執行
#if COMPETITION_COMPETITOR
  Student::begin();
#endif
  if (!Student::managed()) webServerHandler.runAutorunProgramIfEnabled();
#endif

  // 建立一個新任務，將 JSON 處理工作分配給 core1
  xTaskCreatePinnedToCore(jsonTask,   // 任務函式
                          "JSONTask", // 任務名稱
                          COMPETITION_COMPETITOR ? 24576 : 12288, // 競賽 service hook 也使用此堆疊
                          NULL,       // 傳入參數
                          2,          // 任務優先權
                          NULL, // 任務句柄（不需要時可設為 NULL）
                          1);   // 指定執行在 core1

  // 建立一個新任務，將 Serial 處理工作分配給 core1，並設定較低的優先權（例如
  // priority = 1）
  xTaskCreatePinnedToCore(serialTask,   // 任務函式
                          "SerialTask", // 任務名稱
                          8192,         // 堆疊大小
                          NULL,         // 傳入參數
                          1,            // 任務優先權
                          NULL,         // 任務句柄
                          1);           // 指定執行在 core1

  Serial.println("[初始化] 建立多核心任務...");

  Serial.println("========================================");
  Serial.println("    系統啟動完成！等待連線...         ");
  Serial.println("========================================");
}

void loop() {
  // 主 loop 不再處理 Serial 指令。wifiTick() 是非阻塞的：負責 STA 退避重連
  // 與延遲重開機（設定頁存檔後的那一次），兩者都不能放在 AsyncWebServer 的
  // callback 裡做 —— 那會卡住 AsyncTCP 任務。從機模式同樣要跑，WiFi 在兩種
  // 模式下都是常駐的（見 platformio.ini 的 env:esp32dev_i2c 註解）。
  webServerHandler.wifiTick();
#if I2C_SLAVE_MODE
  static uint32_t lastStaSample = 0;
  const uint32_t now = millis();
  if (now - lastStaSample >= 500) {
    lastStaSample = now;
    uint32_t address = 0;
    if (WiFi.status() == WL_CONNECTED) {
      const auto ip = WiFi.localIP();
      for (unsigned i = 0; i < 4; ++i) address = (address << 8) | ip[i];
    }
    i2cBridge.setStaAddress(address);
  }
#endif
  delay(10);
}
