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
// 逾時門檻和積木讀值相同：AprilTag 模式較長。
inline const char *health(uint32_t frames, uint32_t age, bool tagMode = false) {
  switch (startup()) {
    case Startup::Off: return "off";
    case Startup::UartError: return "uart_error";
    case Startup::TaskError: return "task_error";
    default: return !frames ? "waiting" : age >= VisionObservation::freshMs(tagMode) ? "stale" : "live";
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
  volatile bool tagMode = false;
  volatile uint32_t modeCommands = 0;
};
inline Stats &stats() {
  static Stats s;
  return s;
}
inline Sink &sink() {
  static Sink s = nullptr;
  return s;
}

inline void rxTask(void *) {
  vision::Decoder decoder;
  vision::Sample sample;
  int previousMode = -1;
  for (;;) {
    int budget = 256;   // 每輪最多處理 256 bytes，再讓出 CPU
    while (budget-- > 0 && Serial2.available() > 0) {
      const int byte = Serial2.read();
      if (byte < 0) break;
      if (!decoder.push(uint8_t(byte), sample)) continue;
      uint8_t frame[30];
      const int length = amb82link::toObservationFrame(sample, frame);
      if (sink()) sink()(frame, length);
      stats().tagMode = sample.tagMode;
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
