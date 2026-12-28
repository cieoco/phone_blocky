#pragma once
#include <ESPAsyncWebServer.h>
#include <mutex>
#include "Amb82Direct.h"
#include "CommandProcessor.h"
#include "PhoneDrive.h"
#include "PhoneDrivePage.h"

// 手機開車頁 http://<板子>/drive 與 /drive-ws。
// 網頁放在韌體內，更新韌體即可使用，不必重燒 LittleFS。
// 網路 callback 只更新命令；馬達與駕駛值由 jsonTask 呼叫 service() 輸出。
// 文字命令：D,前進,轉向,左輪馬達,右輪馬達（約每 50 ms）、R 開始錄影、S 停止錄影、E 停車。
class PhoneDriveSocket {
  static constexpr int kPeers = 4;
  struct Peer { uint32_t id = 0, seenAt = 0, repliedAt = 0; };
  AsyncWebSocket ws_{"/drive-ws"};
  std::mutex mutex_;
  phonedrive::Controller drive_;
  Peer peers_[kPeers];                 // 只由 AsyncTCP 使用
  const char *blockedBy_ = nullptr;

  Peer *peer(uint32_t id) {
    for (auto &p : peers_) if (p.id == id) return &p;
    return nullptr;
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
    p->seenAt = now;
    const char *error = nullptr;
    driverelay::RecorderStatus camera;
    const bool online = amb82direct::recorder(camera);
    int forward, turn, left, right, used = 0;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (sscanf(text, "D,%d,%d,%d,%d%n", &forward, &turn, &left, &right, &used) == 4 && !text[used]) {
        error = drive_.drive(client->id(), forward, turn, left, right, now);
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
    char json[288];
    std::lock_guard<std::mutex> lock(mutex_);
    const auto w = drive_.wheels();
    snprintf(json, sizeof json,
             "{\"error\":\"%s\",\"why\":\"%s\",\"mine\":%s,\"armed\":%s,\"notice\":%u,\"left\":%d,\"right\":%d,"
             "\"rec\":%s,\"link\":%s,\"vision\":%s,\"camera\":%s,\"card\":%u,\"drive\":%u,\"fault\":%u,\"run\":%u,\"photos\":%u}",
             error ? error : "", blockedBy_ ? blockedBy_ : "", drive_.owner() == client->id() ? "true" : "false",
             drive_.armed() ? "true" : "false", unsigned(drive_.notice()), w.left, w.right,
             drive_.recording() ? "true" : "false", amb82direct::ready() ? "true" : "false",
             amb82direct::stats().frames && age < amb82direct::kRecognitionQuietMs ? "true" : "false",
             online ? "true" : "false", camera.card, camera.drive, camera.error, camera.run, camera.photos);
    client->text(json);
  }

public:
  void begin(AsyncWebServer &server) {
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

  // 只在 jsonTask 呼叫，約每 10 ms 一次；積木程式等待時也會呼叫。
  void service(CommandProcessor &proc, bool serialMode) {
    const char *blocked = proc.phoneDriveBlockedBy(serialMode);
    driverelay::RecorderStatus camera;
    const bool online = amb82direct::recorder(camera);
    phonedrive::Output out;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      const uint32_t now = millis();
      if (proc.takePhoneDriveHalt()) drive_.halt();
      if (online && camera.card == 4) drive_.cameraError(now);
      blockedBy_ = blocked;
      out = drive_.tick(now, blocked != nullptr);
      proc.setPhoneDriving(drive_.owner() != 0);
    }
    for (int i = 0; i < 2; ++i) if (out.stop[i]) proc.i2cSetPwm(out.stop[i], 0);
    for (int i = 0; i < 2; ++i) if (out.motor[i]) proc.i2cSetPwm(out.motor[i], out.duty[i]);
    if (out.send) amb82direct::queueDrive(out.packet, sizeof out.packet);
  }
};
