#ifndef PROGRAM_STORE_H
#define PROGRAM_STORE_H

#include <Arduino.h>
#include <ArduinoJson.h>
#include <LittleFS.h>
#include <esp_littlefs.h>
#include <Preferences.h>
#include <esp_partition.h>
#include <nvs_flash.h>
#include <nvs.h>
#include <vector>
#include <mutex>
#include "ProgramMigration.h"

// 單一 PROG 程式的持久化儲存。
//
// 使用 NVS 而非 LittleFS：`uploadfs` 會覆寫 LittleFS 網頁檔，但不會清除 NVS，
// 因此使用者的 Blockly 程式可安全地跨網頁更新保留。
//
// 2026-10：程式改存在專用的 NVS 分割區 "prog"（partitions.csv，128 KB）。
// 預設 NVS 只有 20 KB，單筆資料上限約 8 KB，Blockly XML 約 30 個積木就放不下。
// - 若韌體燒錄時沒有更新分割表（找不到 "prog"），自動退回預設 NVS，功能照舊。
// - 首次使用時會把預設 NVS 裡的舊存檔（含 autorun 設定）搬到 "prog"。
// - 更早的 LittleFS /program.* 檔案也會搬移。
class ProgramStore {
public:
  static constexpr const char *PATH_JSON = "/program.json"; // 舊版遷移來源
  static constexpr const char *PATH_XML = "/program.xml";
  static constexpr const char *PATH_META = "/program_meta.json";
  static constexpr const char *PATH_AUTORUN = "/program_autorun";

  static bool save(const String &json, const String &xml, const String &source) {
    return save(json, xml.c_str(), xml.length(), source);
  }

  // xml 可直接指向請求緩衝（不必先複製成 String）
  static bool save(const String &json, const char *xml, size_t xmlLen, const String &source) {
    std::lock_guard<std::recursive_mutex> lock(storeMutex());
    if (json.length() == 0) return false;
    if (!migrateLegacyIfNeeded()) return false;
    return writeProgram(json, xml, xmlLen, source);
  }

  static bool exists() {
    if (!migrateLegacyIfNeeded()) return false;
    Preferences prefs;
    bool found = openPrefs(prefs, true) && prefs.isKey(KEY_JSON);
    prefs.end();
    return found;
  }

  // 空存檔可啟用直連，讀取錯誤則拒絕切換。
  static bool readForPinCheck(String &json) {
    std::lock_guard<std::recursive_mutex> lock(storeMutex());
    if (!migrateLegacyIfNeeded()) return false;
    nvs_handle_t h;
    esp_err_t err = partitionReady() ? nvs_open_from_partition(PARTITION, NAMESPACE, NVS_READONLY, &h)
                                      : nvs_open(NAMESPACE, NVS_READONLY, &h);
    if (err != ESP_OK) return false;
    size_t len = 0;
    err = nvs_get_blob(h, KEY_JSON, nullptr, &len);
    nvs_close(h);
    json = "";
    if (err == ESP_ERR_NVS_NOT_FOUND) return true;
    if (err != ESP_OK || !len) return false;
    json = getBlob(KEY_JSON);
    return json.length() == len;
  }

  static bool hasXml() {
    if (!migrateLegacyIfNeeded()) return false;
    Preferences prefs;
    bool found = openPrefs(prefs, true) && prefs.isKey(KEY_XML);
    prefs.end();
    return found;
  }

  static String loadJson() { return migrateLegacyIfNeeded() ? getBlob(KEY_JSON) : String(); }
  static String loadXml() { return migrateLegacyIfNeeded() ? getBlob(KEY_XML) : String(); }
  static String loadMeta() {
    if (!migrateLegacyIfNeeded()) return "{}";
    Preferences prefs;
    if (!openPrefs(prefs, true)) return "{}";
    String value = prefs.getString(KEY_META, "{}");
    prefs.end();
    return value;
  }

  static bool clear() {
    std::lock_guard<std::recursive_mutex> lock(storeMutex());
    const bool dedicated = partitionReady();
    if (!dedicated && esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
        ESP_PARTITION_SUBTYPE_DATA_NVS, PARTITION)) return false;

    nvs_handle_t handle;
    if (nvs_open_from_partition(dedicated ? PARTITION : "nvs", NAMESPACE, NVS_READWRITE,
                                &handle) != ESP_OK) return false;
    // Commit both migration markers before removing JSON, so even a reset
    // during deletion cannot restore a program from either legacy store.
    bool ok = nvs_set_u8(handle, KEY_MIGRATED, 1) == ESP_OK &&
              (!dedicated || nvs_set_u8(handle, KEY_NVS_MOVED, 1) == ESP_OK) &&
              nvs_commit(handle) == ESP_OK;
    const char *keys[] = {KEY_XML, KEY_META, KEY_JSON};
    for (const char *key : keys) {
      if (!ok) break;
      esp_err_t result = nvs_erase_key(handle, key);
      ok = result == ESP_OK || result == ESP_ERR_NVS_NOT_FOUND;
    }
    ok = ok && nvs_commit(handle) == ESP_OK;
    nvs_close(handle);
    if (!ok || nvs_open_from_partition(dedicated ? PARTITION : "nvs", NAMESPACE,
                                       NVS_READONLY, &handle) != ESP_OK) return false;
    size_t length = 0;
    uint8_t marker = 0;
    ok = nvs_get_blob(handle, KEY_JSON, nullptr, &length) == ESP_ERR_NVS_NOT_FOUND &&
         nvs_get_blob(handle, KEY_XML, nullptr, &length) == ESP_ERR_NVS_NOT_FOUND &&
         nvs_get_str(handle, KEY_META, nullptr, &length) == ESP_ERR_NVS_NOT_FOUND &&
         nvs_get_u8(handle, KEY_MIGRATED, &marker) == ESP_OK && marker == 1 &&
         (!dedicated || (nvs_get_u8(handle, KEY_NVS_MOVED, &marker) == ESP_OK && marker == 1));
    nvs_close(handle);
    return ok;
  }

  // 對外功能表的版本計數器（Blockly 模組功能契約 §4.5）。
  //
  // 為什麼要持久化：gen 的語意是「功能表的版本」，而功能表本身存在 NVS 裡。
  // 若 gen 只活在 RAM，模組每次重開機都會從 0 開始，主機看到的是「改版了」，
  // 於是白白重讀一次 0x64 並重建儀表板 channel——明明什麼都沒變。
  //
  // 只在功能表真的改變時才寫（BlocklyFunctions::applyDeclarations 回傳 true），
  // 所以不會有 NVS 寫入次數的疑慮。
  static uint8_t generation() {
    if (!ensureNvsReady()) return 0;
    Preferences prefs;
    if (!openPrefs(prefs, true)) return 0;
    uint8_t g = prefs.getUChar(KEY_FUNC_GEN, 0);
    prefs.end();
    return g;
  }

  static bool setGeneration(uint8_t g) {
    std::lock_guard<std::recursive_mutex> lock(storeMutex());
    if (!ensureNvsReady()) return false;
    Preferences prefs;
    if (!openPrefs(prefs, false)) return false;
    const bool ok = prefs.putUChar(KEY_FUNC_GEN, g) == sizeof(uint8_t);
    prefs.end();
    if (!ok) {
      Serial.println("[ProgramStore] func gen 寫入失敗");
    }
    return ok;
  }

  static bool setAutorun(bool on) {
    std::lock_guard<std::recursive_mutex> lock(storeMutex());
    if (!migrateLegacyIfNeeded()) return false;
    Preferences prefs;
    if (!openPrefs(prefs, false)) return false;
    bool ok = on ? prefs.putBool(KEY_AUTORUN, true) == 1
                 : (!prefs.isKey(KEY_AUTORUN) || prefs.remove(KEY_AUTORUN));
    prefs.end();
    return ok;
  }

  static bool isAutorun() {
    if (!migrateLegacyIfNeeded()) return false;   // 開機 autorun 前要先把舊位置的設定搬過來
    Preferences prefs;
    if (!openPrefs(prefs, true)) return false;
    bool on = prefs.getBool(KEY_AUTORUN, false);
    prefs.end();
    return on;
  }

  // 目前是否使用專用分割區（診斷用）
  static bool usingDedicatedPartition() { return partitionReady(); }

private:
  static constexpr const char *NAMESPACE = "program";
  static constexpr const char *PARTITION = "prog";          // partitions.csv 的 Name
  static constexpr const char *KEY_FUNC_GEN = "func_gen";
  static constexpr const char *KEY_JSON = "json";
  static constexpr const char *KEY_XML = "xml";
  static constexpr const char *KEY_META = "meta";
  static constexpr const char *KEY_AUTORUN = "autorun";
  static constexpr const char *KEY_MIGRATED = "migrated";    // 已處理 LittleFS 舊檔
  static constexpr const char *KEY_NVS_MOVED = "nvs_moved";  // 已處理預設 NVS 舊存檔

  // A present but unreadable partition requires recovery. Never erase it automatically.
  static bool partitionReady() {
    static int state = -1;   // -1 未檢查、0 不可用、1 可用
    if (state >= 0) return state == 1;
    const esp_partition_t *part = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_NVS, PARTITION);
    if (!part) {
      Serial.println("[ProgramStore] 找不到 'prog' 分割區，使用預設 NVS（容量較小）");
      state = 0;
      return false;
    }
    esp_err_t err = nvs_flash_init_partition(PARTITION);
    state = (err == ESP_OK) ? 1 : 0;
    if (!state) Serial.printf("[ProgramStore] 'prog' 分割區無法使用 (err=%d)\n", (int)err);
    return state == 1;
  }

  static bool openPrefs(Preferences &prefs, bool readOnly) {
    return partitionReady() ? prefs.begin(NAMESPACE, readOnly, PARTITION)
                            : prefs.begin(NAMESPACE, readOnly);
  }

  static bool putBlob(Preferences &prefs, const char *key, const char *value, size_t len) {
    return prefs.putBytes(key, value, len) == len;
  }

  static String readBlob(Preferences &prefs, const char *key) {
    size_t len = prefs.getBytesLength(key);
    if (len == 0) return "";
    std::vector<char> buffer(len + 1, '\0');
    size_t read = prefs.getBytes(key, buffer.data(), len);
    return read == len ? String(buffer.data()) : "";
  }

  static String getBlob(const char *key) {
    Preferences prefs;
    if (!openPrefs(prefs, true)) return "";
    String value = readBlob(prefs, key);
    prefs.end();
    return value;
  }

  static String readLegacy(const char *path) {
    if (!LittleFS.exists(path)) return "";
    File file = LittleFS.open(path, "r");
    if (!file) return "";
    String value = file.readString();
    file.close();
    return value;
  }

  static bool writeProgram(const String &json, const char *xml, size_t xmlLen, const String &source) {
    Preferences prefs;
    if (!openPrefs(prefs, false)) return false;

    bool ok = xmlLen == 0 || putBlob(prefs, KEY_XML, xml, xmlLen);
    if (ok && xmlLen == 0 && prefs.isKey(KEY_XML)) ok = prefs.remove(KEY_XML);

    DynamicJsonDocument meta(256);
    meta["source"] = source.length() > 0 ? source : "unknown";
    meta["has_xml"] = xmlLen > 0;
    String metaJson;
    serializeJson(meta, metaJson);
    if (ok) ok = prefs.putString(KEY_META, metaJson) == metaJson.length();
    // Publish the program last so an interrupted legacy import can retry.
    if (ok) ok = putBlob(prefs, KEY_JSON, json.c_str(), json.length());
    prefs.end();
    return ok;
  }

  static std::recursive_mutex &storeMutex() {
    static std::recursive_mutex mutex;
    return mutex;
  }

  static bool ensureNvsReady() {
    std::lock_guard<std::recursive_mutex> lock(storeMutex());
    static bool done = false;
    if (done) return true;
    if (partitionReady()) {
      if (!programMigration::run()) {
        Serial.println("[ProgramStore] NVS migration incomplete; retrying on next access");
        return false;
      }
    } else if (esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
                                        ESP_PARTITION_SUBTYPE_DATA_NVS, PARTITION)) return false;
    done = true;
    return true;
  }

  static bool migrateLegacyIfNeeded() {
    std::lock_guard<std::recursive_mutex> lock(storeMutex());
    static bool done = false;
    if (done) return true;
    if (!ensureNvsReady()) return false;
    Preferences prefs;
    // Read/write opens the namespace on the very first NVS boot too.
    if (!openPrefs(prefs, false)) return false;
    bool alreadyMigrated = prefs.isKey(KEY_JSON) || prefs.getBool(KEY_MIGRATED, false);
    prefs.end();
    if (!alreadyMigrated && !esp_littlefs_mounted("spiffs")) return true;
    if (alreadyMigrated || !LittleFS.exists(PATH_JSON)) { done = true; return true; }

    String json = readLegacy(PATH_JSON);
    if (json.length() == 0) return false;
    String xml = readLegacy(PATH_XML);
    String meta = readLegacy(PATH_META);
    String source = "legacy-littlefs";
    DynamicJsonDocument metaDoc(256);
    if (!deserializeJson(metaDoc, meta)) source = metaDoc["source"] | source;
    if (writeProgram(json, xml.c_str(), xml.length(), source)) {
      done = true;
      Serial.println("[ProgramStore] 已將舊 LittleFS 存檔搬移至 NVS");
    }
    return done;
  }
};

#endif // PROGRAM_STORE_H
