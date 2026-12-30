#pragma once
#include <stdint.h>
#include <string.h>
#ifdef ARDUINO
#include <Arduino.h>
#endif

namespace tagInput {
inline uint16_t read16(const uint8_t *p) { return uint16_t(p[0]) << 8 | p[1]; }
struct Snapshot {
  uint16_t step = 0, seq = 0, id = 0, ttl = 0, z = 0;
  int16_t x = 0, yaw = 0;
  uint8_t flags = 0;
  uint32_t received = 0;
  int value(unsigned field, uint32_t now) const {
    const bool fresh = ttl && now-received < ttl;
    switch (field) {
    case 0: return fresh;
    case 1: return id;
    case 2: return fresh && (flags & 1);
    case 3: return fresh && (flags & 2);
    case 4: return fresh && (flags & 2) ? x : 0;
    case 5: return fresh && (flags & 2) ? z : 0;
    case 6: return fresh && (flags & 2) ? yaw : 0;
    case 7: return seq;
    default: return 0;
    }
  }
};
struct Mailbox {
  uint8_t session[6]{};
  bool active = false, seen = false;
  Snapshot snapshot;
  void start(const uint8_t *key) {
    if (active && !memcmp(session,key,6)) return;
    memcpy(session,key,6);
    snapshot = Snapshot{};
    snapshot.step = read16(key+4);
    seen = false; active = true;
  }
  bool accept(const uint8_t *p, uint32_t now) {
    const uint16_t seq = read16(p+2);
    if (!active || read16(p) != snapshot.step ||
        (seen && static_cast<int16_t>(seq-snapshot.seq) <= 0)) return false;
    const uint8_t flags = p[6];
    if (!(flags == 0 || flags == 1 || flags == 3 || flags == 4 || flags == 8)) return false;
    snapshot.seq = seq;
    snapshot.id = read16(p+4);
    snapshot.flags = flags;
    snapshot.x = static_cast<int16_t>(read16(p+7));
    snapshot.z = read16(p+9);
    snapshot.yaw = static_cast<int16_t>(read16(p+11));
    snapshot.ttl = read16(p+13);
    snapshot.received = now;
    seen = true;
    return true;
  }
};
#ifdef ARDUINO
inline Mailbox &mailbox() { static Mailbox box; return box; }
inline portMUX_TYPE &guard() { static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED; return mux; }
inline Snapshot read() {
  portENTER_CRITICAL(&guard());
  Snapshot copy = mailbox().snapshot;
  portEXIT_CRITICAL(&guard());
  return copy;
}
#endif
}
