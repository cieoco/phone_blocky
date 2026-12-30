#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <string>
uint32_t millis();
struct FakeEsp { uint32_t getFreeHeap() { return 4294967295u; } uint32_t getMinFreeHeap() { return 4294967295u; } };
extern FakeEsp ESP;
enum AwsEventType { WS_EVT_CONNECT, WS_EVT_DISCONNECT, WS_EVT_DATA };
enum { WS_TEXT = 1, HTTP_GET = 1 };
struct AwsFrameInfo { bool final; uint64_t index, len; int opcode; };
struct AsyncWebSocketClient {
  uint32_t id_; std::string out; bool closed = false;
  explicit AsyncWebSocketClient(uint32_t id) : id_(id) {}
  uint32_t id() const { return id_; } uint32_t ip = 0x0100000a; uint32_t remoteIP() const { return ip; }
  bool queueIsFull() const { return false; } void text(const char *t) { out = t; } void close() { closed = true; }
};
struct AsyncWebSocket {
  static AsyncWebSocket *last;
  std::function<void(AsyncWebSocket *, AsyncWebSocketClient *, AwsEventType, void *, uint8_t *, size_t)> f;
  explicit AsyncWebSocket(const char *) { last = this; }
  template <class F> void onEvent(F g) { f = g; }
  void close(uint32_t) {} void closeAll() {}
  void connect(AsyncWebSocketClient &c) { c.closed = false; f(this, &c, WS_EVT_CONNECT, nullptr, nullptr, 0); }
  void disconnect(AsyncWebSocketClient &c) { f(this, &c, WS_EVT_DISCONNECT, nullptr, nullptr, 0); }
  void data(AsyncWebSocketClient &c, std::string t) {
    AwsFrameInfo i{true, 0, t.size(), WS_TEXT};
    f(this, &c, WS_EVT_DATA, &i, reinterpret_cast<uint8_t *>(&t[0]), t.size());
  }
};
struct AsyncWebServerResponse { void addHeader(const char *, const char *) {} };
struct AsyncWebServerRequest {
  AsyncWebServerResponse r;
  AsyncWebServerResponse *beginResponse_P(int, const char *, const char *) { return &r; } void send(AsyncWebServerResponse *) {}
};
struct AsyncWebServer { void addHandler(AsyncWebSocket *) {} template <class F> void on(const char *, int, F) {} };
