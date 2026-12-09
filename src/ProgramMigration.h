#pragma once
#include <nvs.h>
#include <cstring>
#include <memory>
#include <new>

// Migrate the "program" namespace from default NVS into the dedicated partition.
// The durable phase is written before copying and before erasing source keys.
namespace programMigration {
struct Handle {
  nvs_handle_t value{};
  bool open = false;
  ~Handle() { if (open) nvs_close(value); }
  esp_err_t begin(const char *partition, nvs_open_mode_t mode) {
    esp_err_t err = nvs_open_from_partition(partition, "program", mode, &value);
    open = err == ESP_OK;
    return err;
  }
};
enum Phase : uint8_t { Fresh = 0, Complete = 1, Copying = 2, Cleanup = 3 };
inline bool mark(nvs_handle_t dst, Phase phase) {
  uint8_t actual = 0;
  return nvs_set_u8(dst, "nvs_moved", phase) == ESP_OK && nvs_commit(dst) == ESP_OK &&
         nvs_get_u8(dst, "nvs_moved", &actual) == ESP_OK && actual == phase;
}
enum class Kind { Blob, Text, Byte };
struct Field { const char *key; Kind kind; };
static constexpr Field fields[] = {{"xml",Kind::Blob},{"meta",Kind::Text},{"autorun",Kind::Byte},
                                   {"migrated",Kind::Byte},{"func_gen",Kind::Byte},{"json",Kind::Blob}};
inline esp_err_t read(nvs_handle_t h, const Field &f, uint8_t *data, size_t &size) {
  if (f.kind == Kind::Blob) return nvs_get_blob(h,f.key,data,&size);
  if (f.kind == Kind::Text) return nvs_get_str(h,f.key,reinterpret_cast<char *>(data),&size);
  uint8_t ignored;
  size = 1;
  return nvs_get_u8(h,f.key,data ? data : &ignored);
}
inline bool copy(nvs_handle_t src, nvs_handle_t dst, const Field &f) {
  size_t size = 0;
  const esp_err_t result = read(src,f,nullptr,size);
  if (result == ESP_ERR_NVS_NOT_FOUND) return true;
  if (result != ESP_OK || !size) return false;
  std::unique_ptr<uint8_t[]> original(new(std::nothrow) uint8_t[size]);
  std::unique_ptr<uint8_t[]> actual(new(std::nothrow) uint8_t[size]);
  if (!original || !actual) return false;
  size_t n = size;
  if (read(src,f,original.get(),n) != ESP_OK || n != size) return false;
  esp_err_t err;
  if (f.kind == Kind::Blob) err = nvs_set_blob(dst,f.key,original.get(),size);
  else if (f.kind == Kind::Text) err = nvs_set_str(dst,f.key,reinterpret_cast<const char *>(original.get()));
  else err = nvs_set_u8(dst,f.key,original[0]);
  return err == ESP_OK && nvs_commit(dst) == ESP_OK &&
         read(dst,f,actual.get(),n) == ESP_OK && n == size &&
         memcmp(original.get(),actual.get(),size) == 0;
}

inline bool run() {
  Handle dst, src;
  if (dst.begin("prog",NVS_READWRITE) != ESP_OK) return false;
  uint8_t phase = Fresh;
  esp_err_t result = nvs_get_u8(dst.value,"nvs_moved",&phase);
  if (result != ESP_OK && result != ESP_ERR_NVS_NOT_FOUND) return false;
  if (phase == Complete) return true;
  if (phase != Fresh && phase != Copying && phase != Cleanup) return false;
  if (phase == Fresh) {
    size_t bytes = 0;
    result = nvs_get_blob(dst.value,"json",nullptr,&bytes);
    // Older firmware could save directly to prog. Preserve both copies if
    // their history is unknown; never replace an existing student program.
    if (result == ESP_OK) return mark(dst.value,Complete);
    if (result != ESP_ERR_NVS_NOT_FOUND) return false;
  }
  // Read-only probe distinguishes an empty namespace from an I/O failure.
  {
    Handle probe;
    result = probe.begin("nvs",NVS_READONLY);
    if (result == ESP_ERR_NVS_NOT_FOUND) return phase != Copying && mark(dst.value,Complete);
    if (result != ESP_OK) return false;
  }
  if (src.begin("nvs",NVS_READWRITE) != ESP_OK) return false;
  if (phase != Cleanup) {
    if (phase == Fresh && !mark(dst.value,Copying)) return false;
    for (const auto &f : fields)
      if (!copy(src.value,dst.value,f)) return false;
    if (!mark(dst.value,Cleanup)) return false;
  }
  // A reset midway through cleanup resumes here without recopying partial data.
  for (const auto &f : fields) {
    result = nvs_erase_key(src.value,f.key);
    if (result != ESP_OK && result != ESP_ERR_NVS_NOT_FOUND) return false;
  }
  return nvs_commit(src.value) == ESP_OK && mark(dst.value,Complete);
}
} // namespace programMigration
