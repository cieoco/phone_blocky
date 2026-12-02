#pragma once
#include "config.h"
#include <nvs.h>

namespace moduleAddress {
// Zero means that the stored address needs repair. Never claim another board's
// slot.
inline bool valid(int value) { return value >= 0x36 && value <= 0x3b; }
inline uint8_t &active() {
  static uint8_t value = 0;
  return value;
}
inline uint8_t stored() {
  nvs_handle_t handle;
  esp_err_t err = nvs_open("blockly_i2c", NVS_READONLY, &handle);
  if (err == ESP_ERR_NVS_NOT_FOUND)
    return I2C_SLAVE_ADDRESS;
  if (err != ESP_OK)
    return 0;
  uint8_t value = 0;
  err = nvs_get_u8(handle, "addr", &value);
  nvs_close(handle);
  if (err == ESP_ERR_NVS_NOT_FOUND)
    return I2C_SLAVE_ADDRESS;
  return err == ESP_OK && valid(value) ? value : 0;
}
inline bool save(uint8_t value) {
  nvs_handle_t handle;
  if (!valid(value) ||
      nvs_open("blockly_i2c", NVS_READWRITE, &handle) != ESP_OK)
    return false;
  const bool ok = nvs_set_u8(handle, "addr", value) == ESP_OK &&
                  nvs_commit(handle) == ESP_OK;
  nvs_close(handle);
  return ok && stored() == value;
}
} // namespace moduleAddress
