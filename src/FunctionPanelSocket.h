#pragma once
#include "CommandProcessor.h"
#include <ESPAsyncWebServer.h>
#include <mutex>

// The network callback only queues complete frames. Registry reads and writes
// are ordered with Blockly commands and I2C ownership changes on jsonTask.
class FunctionPanelSocket {
  struct Message { uint32_t client, at; char json[160]; };
  AsyncWebSocket ws_{"/panel-ws"};
  QueueHandle_t queue_ = nullptr;
  char boardId_[17]{};
  // Only AsyncTCP accesses sockets. The executor leaves replies here for
  // the next poll, so a disconnect cannot invalidate a client during a write.
  struct Peer { uint32_t id = 0; String snapshot; const char *error = nullptr; };
  Peer peers_[4];
  std::mutex peersMutex_;
  Peer *peer(uint32_t id) {
    for (auto &p : peers_) if (p.id == id) return &p;
    return nullptr;
  }
  bool connected(uint32_t id) {
    std::lock_guard<std::mutex> lock(peersMutex_);
    return peer(id) != nullptr;
  }
  void reject(uint32_t id, const char *error) {
    std::lock_guard<std::mutex> lock(peersMutex_);
    if (auto *p = peer(id)) p->error = error;
  }
public:
  void begin(AsyncWebServer &server) {
    snprintf(boardId_, sizeof boardId_, "%016llx", (unsigned long long)ESP.getEfuseMac());
    queue_ = xQueueCreate(12, sizeof(Message));
    if (!queue_) return;
    server.on("/api/panel-info", HTTP_GET, [](AsyncWebServerRequest *r) {
      r->send(200, "application/json", "{\"supported\":true}");
    });
    ws_.onEvent([this](AsyncWebSocket *, AsyncWebSocketClient *client, AwsEventType event,
                       void *arg, uint8_t *data, size_t len) {
      const uint32_t id = client->id();
      if (event == WS_EVT_CONNECT || event == WS_EVT_DISCONNECT) {
        bool accepted = false;
        {
          std::lock_guard<std::mutex> lock(peersMutex_);
          if (auto *p = peer(event == WS_EVT_CONNECT ? 0 : id)) {
            *p = Peer{};
            if (event == WS_EVT_CONNECT) p->id = id;
            accepted = true;
          }
        }
        if (event == WS_EVT_CONNECT && !accepted) client->close();
        return;
      }
      if (event != WS_EVT_DATA) return;
      if (accessoryOwner().hostOwns()) { client->close(4001, "host"); return; }
      String ready;
      const char *error = nullptr;
      {
        std::lock_guard<std::mutex> lock(peersMutex_);
        auto *p = peer(id);
        if (!p) return;
        ready = std::move(p->snapshot);
        error = p->error;
        p->error = nullptr;
      }
      if (error) client->text(String("{\"error\":\"") + error + "\"}");
      if (ready.length() && !client->queueIsFull()) client->text(ready);
      auto *frame = static_cast<AwsFrameInfo *>(arg);
      Message msg{client->id(), millis(), {}};
      if (!frame->final || frame->index || frame->opcode != WS_TEXT || frame->len != len ||
          !len || len >= sizeof msg.json || memchr(data, 0, len)) { client->close(); return; }
      memcpy(msg.json, data, len);
      if (!xQueueSend(queue_, &msg, 0)) client->close();
    });
    server.addHandler(&ws_);
  }

  void hostTakeover() { ws_.closeAll(4001, "host"); }

  void service(CommandProcessor &proc, bool serialMode) {
    auto *fn = proc.panelFunctions();
    if (!fn || !queue_) return;
    auto &inputs = proc.panelInputs;
    const uint32_t now = millis();
    inputs.expire(*fn, now);
    Message msg;
    for (unsigned batch = 0; batch < 4 && xQueueReceive(queue_, &msg, 0); ++batch) {
      if (!connected(msg.client)) continue;
      if (millis() - msg.at >= 600) { reject(msg.client, "expired"); continue; }
      StaticJsonDocument<384> req;
      if (deserializeJson(req, msg.json)) continue;
      const bool host = accessoryOwner().hostOwns() || proc.hostPhaseOwnsOutputs();
      const bool run = proc.accessoryProgramState() == 1 && !serialMode;
      const int count = proc.panelFunctionCount();
      const char *op = req["op"] | "";
      if (strcmp(op, "state")) {
        const int i = req["idx"] | -1;
        const char *error = nullptr;
        if (host || !run) error = "locked";
        else if (!req["epoch"].is<uint32_t>() || req["epoch"].as<uint32_t>() != inputs.epoch ||
                 i < 0 || i >= count || (req["type"] | -1) != fn->typeAt(i) ||
                 (req["id"] | -1) != fn->entry(i).id) error = "changed";
        else if (!strcmp(op, "slider") && !req["value"].is<int16_t>()) error = "range";
        else error = inputs.write(*fn, i, msg.client, op, req["value"] | 0, msg.at);
        if (error) reject(msg.client, error);
        continue;
      }
      DynamicJsonDocument state(4096);
      state["epoch"] = inputs.epoch;
      state["board"] = boardId_;
      state["host"] = host;
      state["run"] = run;
#if I2C_SLAVE_MODE
      constexpr bool relayAvailable = true;
#else
      constexpr bool relayAvailable = false;
#endif
      if (relayAvailable || amb82direct::enabled()) {
        const auto vision = proc.visionStatus();
        static constexpr const char *modes[] = {"waiting", "stale", "color", "tag", "objects"};
        auto observation = state.createNestedObject("vision");
        observation["source"] = amb82direct::enabled() ? "uart" : "host";
        observation["mode"] = modes[static_cast<unsigned>(vision.mode)];
        observation["found"] = vision.found;
      }
      JsonArray rows = state.createNestedArray("functions");
      for (int i = 0; i < count; ++i) {
        if (!fn->declared(i)) continue;
        const auto entry = fn->entry(i);
        JsonObject row = rows.createNestedObject();
        row["idx"] = i;
        row["id"] = entry.id;
        row["type"] = entry.type;
        row["name"] = String(entry.name);
        row["value"] = fn->valueAt(i);
      }
      String json; serializeJson(state, json);
      std::lock_guard<std::mutex> lock(peersMutex_);
      if (auto *p = peer(msg.client)) p->snapshot = std::move(json);
    }
  }
};
