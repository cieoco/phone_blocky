#ifndef AMB82_APRILTAG_OBSERVATION_H
#define AMB82_APRILTAG_OBSERVATION_H
#include <stdint.h>
#include <string.h>

// Byte layout shared by the AMB82 UART payload and I2C command 0x6b.
struct AprilTagObservation {
  uint8_t bytes[15]{};
  bool found() const { return bytes[0] & 1; }
  bool poseValid() const { return bytes[0] & 2; }
  int16_t word(unsigned index) const {
    const uint8_t *p = bytes + 1 + 2 * index;
    return int16_t((uint16_t(p[0]) << 8) | p[1]);
  }
  bool decode(const uint8_t *p) {
    if (p[0] != 0 && p[0] != 1 && p[0] != 3) return false;
    const unsigned id = (unsigned(p[1]) << 8) | p[2];
    if (p[0] ? id > 586 : id != 0xffff) return false;
    if (p[0] != 3)
      for (unsigned i = 3; i < sizeof(bytes); ++i) if (p[i]) return false;
    memcpy(bytes, p, sizeof(bytes));
    return true;
  }
};
#endif
