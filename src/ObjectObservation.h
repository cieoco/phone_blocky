#ifndef AMB82_OBJECT_OBSERVATION_H
#define AMB82_OBJECT_OBSERVATION_H
#include <stdint.h>
#include <string.h>

// One count followed by up to seven COCO class / score / center X / center Y tuples.
struct ObjectObservation {
  uint8_t bytes[29]{};
  unsigned count() const { return bytes[0]; }
  unsigned length() const { return 1 + 4 * count(); }
  const uint8_t* item(unsigned i) const { return bytes + 1 + 4*i; }
  bool decode(const uint8_t* p, unsigned len) {
    if (!len || p[0] > 7 || len != 1u + 4u*p[0]) return false;
    for (unsigned i = 1; i < len; i += 4) {
      if (p[i] >= 80 || p[i+1] > 100 || p[i+2] > 100 || p[i+3] > 100) return false;
    }
    memcpy(bytes, p, len);
    return true;
  }
};
#endif
