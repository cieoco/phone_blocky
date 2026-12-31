#ifndef AMB82_DIRECT_H
#define AMB82_DIRECT_H
// Blockly 板以 UART2 直接接 AMB82 Mini，不經 i2cESP32 主控轉送。
//
// - 接線：AMB82 D21（TX）→ AMB82_UART_RX_PIN；AMB82_UART_TX_PIN → AMB82 D22（RX）；共地。
// - 協定與主控相同（115200 8N1，色標 A5 5A 二進位幀、AprilTag `!`、物件 `#`），
//   解碼器沿用主控的 VisionFrame.h，結果交給既有的 VisionObservation，積木不用改。
// - 開關存在 NVS（namespace "amb82"、key "direct"），預設關閉，下次開機生效：
//   UART 腳位只在開機設定一次，執行中不切換，避免和一般 GPIO 積木搶腳。
#include <Arduino.h>
#include <nvs.h>
#include "Amb82Link.h"
#include "DriveRelay.h"
#include "VisionObservation.h"
#include "config.h"

namespace amb82direct {

inline bool &activeFlag() {
  static bool on = false;   // setup() 期間寫入一次，之後只讀
  return on;
}
inline bool enabled() { return activeFlag(); }
inline bool uartPin(int pin) { return pin == AMB82_UART_RX_PIN || pin == AMB82_UART_TX_PIN; }
inline bool ownsPin(int pin) { return enabled() && uartPin(pin); }

// 保留直連選擇與腳位，即使初始化錯誤也不能自行切回別台相機。
enum class Startup { Off, UartError, TaskError, Ready };
inline Startup &startup() { static Startup state = Startup::Off; return state; }
inline bool ready() { return startup() == Startup::Ready; }
// 逾時門檻和積木讀值相同：AprilTag 和物件模式較長。
inline const char *health(uint32_t frames, uint32_t age, bool slowMode = false) {
  switch (startup()) {
    case Startup::Off: return "off";
    case Startup::UartError: return "uart_error";
    case Startup::TaskError: return "task_error";
    default: return !frames ? "waiting" : age >= VisionObservation::freshMs(slowMode) ? "stale" : "live";
  }
}

inline bool stored() {
  nvs_handle_t handle;
  if (nvs_open("amb82", NVS_READONLY, &handle) != ESP_OK) return false;
  uint8_t value = 0;
  const esp_err_t err = nvs_get_u8(handle, "direct", &value);
  nvs_close(handle);
  return err == ESP_OK && value == 1;
}
inline bool save(bool on) {
  nvs_handle_t handle;
  if (nvs_open("amb82", NVS_READWRITE, &handle) != ESP_OK) return false;
  const bool ok = nvs_set_u8(handle, "direct", on ? 1 : 0) == ESP_OK &&
                  nvs_commit(handle) == ESP_OK;
  nvs_close(handle);
  return ok && stored() == on;   // 讀回確認，不只回報「已接收」
}

using Sink = void (*)(const uint8_t *frame, int length);

struct Stats {
  volatile uint32_t frames = 0;
  volatile uint32_t lastFrameMs = 0;
  volatile bool slowMode = false;
  volatile uint32_t modeCommands = 0;
  volatile uint32_t driveFrames = 0;
};
inline Stats &stats() {
  static Stats s;
  return s;
}
inline Sink &sink() {
  static Sink s = nullptr;
  return s;
}

// 駕駛值由 I2C callback 放入，由 rxTask 送出：callback 內不可等待 UART。
inline portMUX_TYPE &driveMux() { static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED; return mux; }
inline driverelay::Slot &driveSlot() { static driverelay::Slot slot; return slot; }
struct DriveDetail { uint8_t bytes[driverelay::kBytes] = {0}; bool present = false; };   // 只有本板開車時才有
inline DriveDetail &driveDetail() { static DriveDetail d; return d; }
inline void queueDrive(const uint8_t *packet, int length, const uint8_t *detail = nullptr) {
  if (!ready() || !driverelay::valid(packet, length)) return;
  const uint32_t now = millis();
  portENTER_CRITICAL(&driveMux());
  driveSlot().offer(packet + 1, now);
  driveDetail().present = detail != nullptr;
  if (detail) memcpy(driveDetail().bytes, detail, driverelay::kBytes);
  portEXIT_CRITICAL(&driveMux());
}
constexpr uint32_t kRecognitionQuietMs = 2000;
inline void sendDrive() {
  uint8_t bytes[driverelay::kBytes];
  const uint32_t now = millis();
  portENTER_CRITICAL(&driveMux());
  const bool pending = driveSlot().take(bytes, now);
  const DriveDetail detail = driveDetail();
  portEXIT_CRITICAL(&driveMux());
  // 辨識韌體每圈只讀少量 UART 資料，持續轉送會擠掉模式切換命令；它會一直送結果，
  // 錄影程式則不送任何資料，所以相機仍在送結果時不轉送。
  if (!pending || (stats().frames && now - stats().lastFrameMs < kRecognitionQuietMs)) return;
  char line[driverelay::kLine];
  if (detail.present) {
    driverelay::format(detail.bytes, line, 'W');
    Serial2.write(reinterpret_cast<const uint8_t *>(line), sizeof line);
  }
  driverelay::format(bytes, line);
  Serial2.write(reinterpret_cast<const uint8_t *>(line), sizeof line);
  stats().driveFrames = stats().driveFrames + 1;
}

// 錄影程式的回報。相機換回辨識程式後不再更新，呼叫端以時間判斷是否在線。
constexpr uint32_t kRecorderFreshMs = 1500;
inline driverelay::RecorderStatus &recorderSlot() { static driverelay::RecorderStatus s; return s; }
inline volatile uint32_t &recorderAt() { static volatile uint32_t at = 0; return at; }
inline void storeRecorder(const driverelay::RecorderStatus &status) {
  const uint32_t now = millis();
  portENTER_CRITICAL(&driveMux());
  recorderSlot() = status;
  recorderAt() = now ? now : 1;
  portEXIT_CRITICAL(&driveMux());
}
inline bool recorder(driverelay::RecorderStatus &out) {
  portENTER_CRITICAL(&driveMux());
  out = recorderSlot();
  const uint32_t at = recorderAt();
  portEXIT_CRITICAL(&driveMux());
  return at && int32_t(millis() - at) < int32_t(kRecorderFreshMs);
}

// 自動駕駛的結果。舊版錄影程式不送，autodrive() 會回傳 false。
struct AutoSlot { driverelay::AutoStatus status; uint32_t at = 0; };
inline AutoSlot &autoSlot() { static AutoSlot slot; return slot; }
inline void storeAuto(const driverelay::AutoStatus &status) {
  const uint32_t now = millis();
  portENTER_CRITICAL(&driveMux());
  autoSlot().status = status;
  autoSlot().at = now ? now : 1;
  portEXIT_CRITICAL(&driveMux());
}
inline bool autodrive(driverelay::AutoStatus &out) {
  portENTER_CRITICAL(&driveMux());
  const AutoSlot slot = autoSlot();
  portEXIT_CRITICAL(&driveMux());
  out = slot.status;
  return slot.at && int32_t(millis() - slot.at) < int32_t(kRecorderFreshMs);
}

// 每個方向的張數。舊版錄影程式不送，coverage() 會回傳 false。
struct CoverageSlot { driverelay::Coverage counts; uint32_t at = 0; };
inline CoverageSlot &coverageSlot() { static CoverageSlot slot; return slot; }
inline void storeCoverage(const driverelay::Coverage &counts) {
  const uint32_t now = millis();
  portENTER_CRITICAL(&driveMux());
  coverageSlot().counts = counts;
  coverageSlot().at = now ? now : 1;
  portEXIT_CRITICAL(&driveMux());
}
inline bool coverage(driverelay::Coverage &out) {
  portENTER_CRITICAL(&driveMux());
  const CoverageSlot slot = coverageSlot();
  portEXIT_CRITICAL(&driveMux());
  out = slot.counts;
  return slot.at && out.complete() && int32_t(millis() - slot.at) < int32_t(kRecorderFreshMs);
}

// 手機的當地時間。每秒轉送一次，相機重新開機後也能很快取得。只送給錄影程式。
struct Clock { uint32_t seconds = 0, at = 0; };
inline Clock &clockSlot() { static Clock c; return c; }
inline void setClock(uint32_t seconds) {
  const uint32_t now = millis();
  portENTER_CRITICAL(&driveMux());
  clockSlot().seconds = seconds;
  clockSlot().at = now;
  portEXIT_CRITICAL(&driveMux());
}
inline void sendClock() {
  static uint32_t sentAt = 0;
  driverelay::RecorderStatus ignored;
  const uint32_t now = millis();
  if (now - sentAt < 1000 || !recorder(ignored)) return;
  sentAt = now;
  portENTER_CRITICAL(&driveMux());
  const Clock clock = clockSlot();
  portEXIT_CRITICAL(&driveMux());
  if (!clock.seconds) return;
  uint8_t bytes[driverelay::kBytes];
  char line[driverelay::kLine];
  driverelay::packClock(clock.seconds + (now - clock.at) / 1000, bytes);
  driverelay::format(bytes, line, 'T');
  Serial2.write(reinterpret_cast<const uint8_t *>(line), sizeof line);
}

// USB 燒錄測試工具用：送一筆「未駕駛、未錄影」的駕駛值。錄影程式收到後，回報的駕駛狀態會由
// 0（無訊號）變成 1（未駕駛），藉此同時確認兩個方向的接線。不會讓馬達轉動，也不會開始錄影。
inline void probe() {
  static uint8_t sequence = 0;
  uint8_t packet[1 + driverelay::kBytes] = {driverelay::kCommand, ++sequence, 0, 0, 0, 0, 0};
  packet[driverelay::kBytes] = driverelay::crc8(packet + 1, driverelay::kBytes - 1);
  queueDrive(packet, sizeof packet);
}

inline void rxTask(void *) {
  vision::Decoder decoder;
  driverelay::RecorderParser recorderParser;
  driverelay::RecorderStatus recorderStatus;
  driverelay::AutoStatus autoStatus;
  driverelay::Coverage counts;
  vision::Sample sample;
  int previousMode = -1;
  for (;;) {
    sendDrive();
    sendClock();
    int budget = 256;   // 每輪最多處理 256 bytes，再讓出 CPU
    while (budget-- > 0 && Serial2.available() > 0) {
      const int byte = Serial2.read();
      if (byte < 0) break;
      const char kind = recorderParser.push(uint8_t(byte), recorderStatus, autoStatus, counts);
      if (kind == 'R') storeRecorder(recorderStatus);
      else if (kind == 'A') storeAuto(autoStatus);
      else if (kind == 'C') storeCoverage(counts);
      if (!decoder.push(uint8_t(byte), sample)) continue;
      uint8_t frame[30];
      int length = amb82link::toSizeFrame(sample, frame);
      if (length && sink()) sink()(frame, length);
      length = amb82link::toObservationFrame(sample, frame);
      if (sink()) sink()(frame, length);
      stats().slowMode = sample.tagMode || sample.objectMode;
      stats().frames = stats().frames + 1;
      stats().lastFrameMs = millis();
      const int mode = sample.objectMode ? 3 : sample.tagMode ? 2 : 1;
      if (mode != previousMode) {
        previousMode = mode;
        Serial.printf("[AMB82] 直連收到第一筆 mode=%d\n", mode);
      }
    }
    vTaskDelay(pdMS_TO_TICKS(5));
  }
}

// setup() 呼叫一次。回傳是否已啟用直連。
inline bool begin(Sink receiver) {
  activeFlag() = stored();
  if (!activeFlag()) return false;
  sink() = receiver;
  startup() = Startup::UartError;
  if (Serial2.setRxBufferSize(512) < 512) return false;
  Serial2.begin(115200, SERIAL_8N1, AMB82_UART_RX_PIN, AMB82_UART_TX_PIN);
  if (!Serial2) return false;
  if (xTaskCreatePinnedToCore(rxTask, "AMB82Rx", 3072, nullptr, 1, nullptr, 0) != pdPASS) {
    Serial2.end();
    startup() = Startup::TaskError;
    return false;
  }
  startup() = Startup::Ready;
  return true;
}

inline amb82link::ModeThrottle &modeThrottle() {
  static amb82link::ModeThrottle t;
  return t;
}
// 只在 jsonTask（直譯器）呼叫。
inline void requestMode(uint8_t mode) {
  if (!ready() || !modeThrottle().shouldSend(mode, millis())) return;
  const char *line = amb82link::modeLine(mode);
  Serial2.write(reinterpret_cast<const uint8_t *>(line), strlen(line));
  stats().modeCommands = stats().modeCommands + 1;
}
inline void forgetMode() { modeThrottle().reset(); }

} // namespace amb82direct
#endif
