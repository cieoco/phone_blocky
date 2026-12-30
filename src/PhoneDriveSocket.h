#pragma once
#include <ESPAsyncWebServer.h>
#include <atomic>
#include <esp_system.h>
#include <esp_timer.h>
#include <mutex>
#include <nvs.h>
#include "Amb82Direct.h"
#include "CommandProcessor.h"
#include "PhoneDrive.h"
#include "PhoneDrivePage.h"

// 手機開車頁 http://<板子>/drive 與 /drive-ws。
// 網頁放在韌體內，更新韌體即可使用，不必重燒 LittleFS。
// 網路 callback 只更新命令；馬達與駕駛值由 jsonTask 呼叫 service() 輸出。
// 輪子設定存在 NVS（namespace "phonedrive"、key "wheels"），所有手機共用。
// 文字命令：D,油門,方向（約每 50 ms）、M,左輪馬達,右輪馬達（負號為反向，存檔）、R 開始錄影、S 停止錄影、E 停車、
// A,油門 開始自動駕駛（A,0 停止）、T,秒數 手機的當地時間（1970 年起）。
class PhoneDriveSocket {
  static constexpr int kPeers = 4;
  struct Peer { uint32_t id = 0, seenAt = 0, repliedAt = 0, gap = 0; };   // gap：上次回覆後，手機訊息的最長間隔
  AsyncWebSocket ws_{"/drive-ws"};
  std::mutex mutex_;
  phonedrive::Controller drive_;
  Peer peers_[kPeers];                 // 只由 AsyncTCP 使用
  const char *blockedBy_ = nullptr;
  // 由網路工作更新，回報給開車頁判斷停車原因。
  std::atomic<int> staRssi_{0}, apRssi_{0};
  std::atomic<uint32_t> apIp_{0}, staDrops_{0};
  std::atomic<bool> driving_{false};

  Peer *peer(uint32_t id) {
    for (auto &p : peers_) if (p.id == id) return &p;
    return nullptr;
  }
  static bool readWheels(int &left, int &right) {
    nvs_handle_t handle;
    if (nvs_open("phonedrive", NVS_READONLY, &handle) != ESP_OK) return false;
    uint16_t value = 0;
    const esp_err_t err = nvs_get_u16(handle, "wheels", &value);
    nvs_close(handle);
    if (err != ESP_OK) return false;
    left = int8_t(value >> 8);
    right = int8_t(value & 255);
    return phonedrive::validMotors(left, right);
  }
  static bool saveWheels(int left, int right) {
    int l, r;
    if (readWheels(l, r) && l == left && r == right) return true;
    nvs_handle_t handle;
    if (nvs_open("phonedrive", NVS_READWRITE, &handle) != ESP_OK) return false;
    const bool ok = nvs_set_u16(handle, "wheels", uint16_t(uint8_t(left) << 8 | uint8_t(right))) == ESP_OK &&
                    nvs_commit(handle) == ESP_OK;
    nvs_close(handle);
    return ok && readWheels(l, r) && l == left && r == right;   // 讀回確認
  }
  // 先確認可以改，再存檔，成功後才套用。存檔時不持有鎖，不擋住馬達輸出。
  const char *configure(uint32_t client, int left, int right) {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (const char *error = drive_.configure(client, left, right, false)) return error;
    }
    if (!saveWheels(left, right)) return "save";
    std::lock_guard<std::mutex> lock(mutex_);
    return drive_.configure(client, left, right);
  }
  void connected(AsyncWebSocketClient *client, uint32_t now) {
    Peer *slot = peer(0);
    if (!slot) {
      for (auto &p : peers_) {          // 斷線的手機可能沒有送出關閉訊息
        if (int32_t(now - p.seenAt) < 3000) continue;
        const uint32_t old = p.id;
        p = Peer{};
        ws_.close(old);
        slot = &p;
        break;
      }
    }
    if (!slot) { client->close(); return; }
    *slot = Peer{};
    slot->id = client->id();
    slot->seenAt = now;
  }
  void disconnected(uint32_t id) {
    if (auto *p = peer(id)) *p = Peer{};
    std::lock_guard<std::mutex> lock(mutex_);
    drive_.disconnected(id);
  }
  void received(AsyncWebSocketClient *client, const char *text, uint32_t now) {
    Peer *p = peer(client->id());
    if (!p) return;
    if (now - p->seenAt > p->gap) p->gap = now - p->seenAt;
    p->seenAt = now;
    const char *error = nullptr;
    driverelay::RecorderStatus camera;
    const bool online = amb82direct::recorder(camera);
    driverelay::AutoStatus vision;
    const bool canAuto = amb82direct::autodrive(vision);
    unsigned long seconds;
    int throttle, steering, left, right, used = 0;
    if (sscanf(text, "M,%d,%d%n", &left, &right, &used) == 2 && !text[used]) {
      error = configure(client->id(), left, right);
    } else if (used = 0, sscanf(text, "T,%lu%n", &seconds, &used) == 1 && !text[used]) {
      if (seconds > 1700000000UL) amb82direct::setClock(seconds);
    } else {
      used = 0;
      std::lock_guard<std::mutex> lock(mutex_);
      if (sscanf(text, "D,%d,%d%n", &throttle, &steering, &used) == 2 && !text[used]) {
        error = drive_.drive(client->id(), throttle, steering, now);
      } else if (used = 0, sscanf(text, "A,%d%n", &throttle, &used) == 1 && !text[used]) {
        error = drive_.automatic(client->id(), throttle, online && canAuto, now);
      } else if (!strcmp(text, "R")) {
        error = drive_.record(client->id(), true, online, now);
      } else if (!strcmp(text, "S")) {
        error = drive_.record(client->id(), false, online, now);
      } else if (!strcmp(text, "E")) {
        drive_.halt();
      } else {
        error = "format";
      }
    }
    if (text[0] == 'D' && now - p->repliedAt < 200) return;
    p->repliedAt = now;
    if (client->queueIsFull()) return;
    const uint32_t age = now - amb82direct::stats().lastFrameMs;
    const uint32_t gap = p->gap;
    p->gap = 0;
    const bool direct = (uint32_t(client->remoteIP()) & 0xffffff) == (apIp_.load() & 0xffffff);   // 手機直接連車子的熱點
    char json[640];
    std::lock_guard<std::mutex> lock(mutex_);
    const auto w = drive_.wheels();
    snprintf(json, sizeof json,
             "{\"error\":\"%s\",\"why\":\"%s\",\"mine\":%s,\"armed\":%s,\"notice\":%u,\"left\":%d,\"right\":%d,\"lm\":%d,\"rm\":%d,"
             "\"rec\":%s,\"link\":%s,\"vision\":%s,\"camera\":%s,\"card\":%u,\"drive\":%u,\"fault\":%u,\"run\":%u,\"photos\":%u,"
             "\"can\":%s,\"auto\":%d,\"an\":%u,\"ae\":%u,\"label\":%u,\"conf\":%u,"
             "\"up\":%u,\"rr\":%u,\"rssi\":%d,\"direct\":%s,\"wd\":%u,\"lost\":%u,\"gap\":%u,\"hl\":%u,\"heap\":%u,\"low\":%u}",
             error ? error : "", blockedBy_ ? blockedBy_ : "", drive_.owner() == client->id() ? "true" : "false",
             drive_.armed() ? "true" : "false", unsigned(drive_.notice()), w.left, w.right,
             drive_.leftMotor(), drive_.rightMotor(),
             drive_.recording() ? "true" : "false", amb82direct::ready() ? "true" : "false",
             amb82direct::stats().frames && age < amb82direct::kRecognitionQuietMs ? "true" : "false",
             online ? "true" : "false", camera.card, camera.drive, camera.error, camera.run, camera.photos,
             canAuto ? "true" : "false", drive_.autoState(), unsigned(drive_.autoNotice()), drive_.autoError(),
             vision.label, vision.confidence,
             unsigned(esp_timer_get_time() / 1000000), unsigned(esp_reset_reason()),
             direct ? apRssi_.load() : staRssi_.load(), direct ? "true" : "false",
             unsigned(staDrops_.load()), unsigned(drive_.losses()), unsigned(gap), unsigned(drive_.halts()),
             unsigned(ESP.getFreeHeap() / 1024), unsigned(ESP.getMinFreeHeap() / 1024));
    client->text(json);
  }

public:
  void begin(AsyncWebServer &server) {
    int left, right;
    if (readWheels(left, right)) drive_.configure(0, left, right);
    ws_.onEvent([this](AsyncWebSocket *, AsyncWebSocketClient *client, AwsEventType event,
                       void *arg, uint8_t *data, size_t len) {
      const uint32_t now = millis();
      if (event == WS_EVT_CONNECT) connected(client, now);
      else if (event == WS_EVT_DISCONNECT) disconnected(client->id());
      else if (event == WS_EVT_DATA) {
        auto *frame = static_cast<AwsFrameInfo *>(arg);
        char text[48];
        if (!frame->final || frame->index || frame->opcode != WS_TEXT || frame->len != len ||
            !len || len >= sizeof text || memchr(data, 0, len)) { client->close(); return; }
        memcpy(text, data, len);
        text[len] = 0;
        received(client, text, now);
      }
    });
    server.addHandler(&ws_);
    server.on("/drive", HTTP_GET, [](AsyncWebServerRequest *r) {
      AsyncWebServerResponse *response = r->beginResponse_P(200, "text/html; charset=utf-8", kPhoneDrivePage);
      response->addHeader("Cache-Control", "no-store");
      r->send(response);
    });
  }
  void hostTakeover() { ws_.closeAll(); }
  bool driving() const { return driving_.load(); }
  void networkStatus(int staRssi, int apRssi, uint32_t apIp) { staRssi_ = staRssi; apRssi_ = apRssi; apIp_ = apIp; }
  void stationDropped() { ++staDrops_; }

  // 只在 jsonTask 呼叫，約每 10 ms 一次；積木程式等待時也會呼叫。
  void service(CommandProcessor &proc, bool serialMode) {
    const char *blocked = proc.phoneDriveBlockedBy(serialMode);
    driverelay::RecorderStatus camera;
    const bool online = amb82direct::recorder(camera);
    driverelay::AutoStatus vision;
    const bool canAuto = amb82direct::autodrive(vision);
    phonedrive::Output out;
    int others = 0;                      // 別的網頁關閉時要停的馬達（位元）
    {
      std::lock_guard<std::mutex> lock(mutex_);
      const uint32_t now = millis();
      if (proc.takePhoneDriveHalt()) drive_.halt();
      if (online && camera.card == 4) drive_.cameraError(now);
      if (canAuto) drive_.autoReport(vision, now);
      blockedBy_ = blocked;
      out = drive_.tick(now, blocked != nullptr);
      if (proc.takeOtherPageClosed()) others = 0x1e & ~(1 << abs(drive_.leftMotor()) | 1 << abs(drive_.rightMotor()));
      driving_ = drive_.owner() != 0;
      proc.setPhoneDriving(driving_);
    }
    for (int m = 1; m <= 4; ++m) if (others >> m & 1) proc.i2cSetPwm(m, 0);
    for (int i = 0; i < 2; ++i) if (out.stop[i]) proc.i2cSetPwm(out.stop[i], 0);
    for (int i = 0; i < 2; ++i) if (out.motor[i]) proc.i2cSetPwm(out.motor[i], out.duty[i]);
    if (out.send) amb82direct::queueDrive(out.packet, sizeof out.packet, out.detail);
  }
};
