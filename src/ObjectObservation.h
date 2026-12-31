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

// Box width / height (%) for the same items, sent just before the objects packet:
// count, CRC-8 of the objects packet, then width / height pairs.
// Always an even length (the objects packet is odd), so older receivers drop it.
struct ObjectSizes {
  uint8_t bytes[16]{};
  bool valid = false;
  static uint8_t crc8(const uint8_t* p, unsigned n) {
    uint8_t crc = 0;
    while (n--) {
      crc ^= *p++;
      for (unsigned bit = 0; bit < 8; ++bit) crc = (crc << 1) ^ ((crc & 0x80) ? 7 : 0);
    }
    return crc;
  }
  unsigned length() const { return 2 + 2 * bytes[0]; }
  const uint8_t* item(unsigned i) const { return bytes + 2 + 2*i; }
  bool decode(const uint8_t* p, unsigned len) {
    valid = false;
    if (len < 2 || p[0] > 7 || len != 2u + 2u*p[0]) return false;
    for (unsigned i = 2; i < len; ++i) if (p[i] > 100) return false;
    memcpy(bytes, p, len);
    return valid = true;
  }
  bool matches(const ObjectObservation& o) const {
    return valid && bytes[0] == o.count() && bytes[1] == crc8(o.bytes, o.length());
  }
};
#endif
