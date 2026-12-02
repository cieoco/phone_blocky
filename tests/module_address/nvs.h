#pragma once
#include <cstdint>
using nvs_handle_t = int;
using esp_err_t = int;
enum { ESP_OK, ESP_ERR_NVS_NOT_FOUND, ERROR, NVS_READONLY, NVS_READWRITE };
extern int openError, readError, writeError, commitError;
extern uint8_t flash, buffer;
inline int nvs_open(const char *, int, nvs_handle_t *h) {
  *h = 1;
  return openError;
}
inline int nvs_get_u8(int, const char *, uint8_t *v) {
  *v = flash;
  return readError;
}
inline int nvs_set_u8(int, const char *, uint8_t v) {
  buffer = v;
  return writeError;
}
inline int nvs_commit(int) {
  if (!commitError)
    flash = buffer;
  return commitError;
}
inline void nvs_close(int) {}
