#pragma once
#include <nvs.h>
namespace amb82Input {
// Fixed at boot before the UART, I2C callbacks, and web service start.
static constexpr int rxPin = 4;
inline bool &direct() { static bool active = false; return active; }
inline bool stored(bool &uart) {
  nvs_handle_t h;
  esp_err_t err = nvs_open("blockly_i2c", NVS_READONLY, &h);
  uint8_t raw = 0;
  if (err == ESP_OK) {
    err = nvs_get_u8(h, "vision_uart", &raw);
    nvs_close(h);
  }
  if (err != ESP_ERR_NVS_NOT_FOUND && (err != ESP_OK || raw > 1)) return false;
  uart = raw == 1;
  return true;
}
inline bool save(bool uart) {
  nvs_handle_t h;
  if (nvs_open("blockly_i2c", NVS_READWRITE, &h) != ESP_OK) return false;
  bool ok = nvs_set_u8(h, "vision_uart", uart) == ESP_OK && nvs_commit(h) == ESP_OK;
  nvs_close(h);
  bool readback;
  return ok && stored(readback) && readback == uart;
}
}
