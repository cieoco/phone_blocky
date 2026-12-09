#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <vector>

// NVS may persist an individual write before commit. Model this case so that a
// restart can observe a partially copied namespace or a partially cleaned source.
using esp_err_t = int;
using nvs_handle_t = int;
enum nvs_open_mode_t { NVS_READONLY, NVS_READWRITE };
enum { ESP_OK, ESP_ERR_NVS_NOT_FOUND, IO_ERROR };
namespace fixture {
using Bytes = std::vector<uint8_t>;
using Namespace = std::map<std::string, Bytes>;
inline Namespace partitions[2];
inline int calls, failAt;
inline bool sourcePresent, corrupt;
inline bool fails() { return ++calls == failAt; }
}
inline int nvs_open_from_partition(const char *part, const char *, nvs_open_mode_t mode, int *h) {
  if (fixture::fails()) return IO_ERROR;
  *h = std::strcmp(part, "prog") == 0;
  if (!*h && mode == NVS_READONLY && !fixture::sourcePresent) return ESP_ERR_NVS_NOT_FOUND;
  return ESP_OK;
}
inline void nvs_close(int) {}
inline int nvs_commit(int) { return fixture::fails() ? IO_ERROR : ESP_OK; }
inline int nvs_get_blob(int h, const char *key, void *out, size_t *len) {
  if (fixture::fails()) return IO_ERROR;
  const auto &values = fixture::partitions[h];
  auto it = values.find(key);
  if (it == values.end()) return ESP_ERR_NVS_NOT_FOUND;
  const auto &v = it->second;
  if (out && *len < v.size()) return IO_ERROR;
  if (out) std::memcpy(out, v.data(), v.size());
  *len = v.size();
  return ESP_OK;
}
inline int nvs_set_blob(int h, const char *key, const void *data, size_t len) {
  if (fixture::fails()) return IO_ERROR;
  auto *bytes = static_cast<const uint8_t *>(data);
  auto &value = fixture::partitions[h][key];
  value.assign(bytes, bytes + len);
  if (fixture::corrupt && !std::strcmp(key,"xml")) value.front() ^= 1;
  return ESP_OK;
}
inline int nvs_get_str(int h, const char *key, char *data, size_t *n) { return nvs_get_blob(h,key,data,n); }
inline int nvs_set_str(int h, const char *key, const char *s) { return nvs_set_blob(h,key,s,std::strlen(s)+1); }
inline int nvs_get_u8(int h, const char *key, uint8_t *v) {
  size_t n = 1;
  return nvs_get_blob(h,key,v,&n);
}
inline int nvs_set_u8(int h, const char *key, uint8_t v) { return nvs_set_blob(h,key,&v,1); }
inline int nvs_erase_key(int h, const char *key) {
  if (fixture::fails()) return IO_ERROR;
  return fixture::partitions[h].erase(key) ? ESP_OK : ESP_ERR_NVS_NOT_FOUND;
}
