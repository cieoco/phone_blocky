#pragma once
#include <cstdint>
typedef int nvs_handle_t; typedef int esp_err_t;
enum { ESP_OK = 0, NVS_READONLY, NVS_READWRITE };
inline int nvs_open(const char *, int, nvs_handle_t *) { return 1; }
inline int nvs_get_u16(nvs_handle_t, const char *, uint16_t *) { return 1; }
inline int nvs_set_u16(nvs_handle_t, const char *, uint16_t) { return 1; }
inline int nvs_commit(nvs_handle_t) { return 1; } inline void nvs_close(nvs_handle_t) {}
