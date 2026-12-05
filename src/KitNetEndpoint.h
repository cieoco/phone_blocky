#pragma once
#include "KitNetWire.h"
#include <Arduino.h>
namespace kitnet {
class Endpoint {
  portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
  Receiver receiver;
  Config pending;
  uint16_t desired = 0, consumed = 0;
  Status current;
public:
  unsigned packet(const uint8_t *p, unsigned n, uint8_t *reply) {
    if (n == 2 && p[1] == 0) {
      portENTER_CRITICAL(&mux);
      memcpy(reply,&current,sizeof current);
      portEXIT_CRITICAL(&mux);
      return sizeof current;
    }
    Config c; uint16_t id;
    if (receiver.receive(p,n,c,id)) {
      portENTER_CRITICAL(&mux);
      pending = c; desired = id;
      portEXIT_CRITICAL(&mux);
    }
    return 0;
  }
  bool take(Config &c, uint16_t &id) {
    portENTER_CRITICAL(&mux);
    bool changed = desired != consumed;
    if (changed) { c = pending; id = consumed = desired; }
    portEXIT_CRITICAL(&mux);
    return changed;
  }
  void publish(uint16_t id, State state, uint32_t ip) {
    Status s; s.tokenHi = id>>8; s.tokenLo = id; s.state = state;
    for (unsigned i=0;i<4;i++) s.ip[i] = ip>>(8*i);
    portENTER_CRITICAL(&mux);
    current = s;
    portEXIT_CRITICAL(&mux);
  }
};
inline Endpoint &endpoint() { static Endpoint instance; return instance; }
}
