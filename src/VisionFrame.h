#pragma once
// Copied verbatim from i2cESP32 src/VisionFrame.h (the host's AMB82 UART decoder).
// Keep the two copies identical so the direct link and the host relay accept the same frames.
#include <stdint.h>
#include <string.h>
#include "AprilTagObservation.h"
#include "ObjectObservation.h"

namespace vision {
struct Sample {
  bool fresh = false, found = false;
  bool tagMode = false;
  AprilTagObservation tag;
  bool objectMode = false;
  ObjectObservation objects;
  ObjectSizes sizes;   // valid only when the camera sent a matching size frame
  int16_t bearing10 = 0;
  uint16_t distanceMm = 0;
};

// Sliding window also recovers when a truncated frame contains the next header.
class Decoder {
  uint8_t window[8]{};
  uint8_t hexBytes[30]{};
  int digits = -1;
  bool objects = false, sizing = false;
  ObjectSizes sizes;   // waits for the objects frame that follows it

  bool pushHex(uint8_t byte, Sample &s) {
    if (byte == '!' || byte == '#' || byte == '%') {
      objects = byte == '#';
      sizing = byte == '%';
      digits = 0;
      return false;
    }
    if (digits < 0) return false;
    if (byte == '\n') {
      const int n = digits / 2;
      const bool whole = (digits % 2 == 0);
      digits = -1;
      if (!whole || n < 2 || (!objects && !sizing && n != 16)) return false;
      uint8_t crc = 0;
      for (int i = 0; i < n-1; ++i) {
        crc ^= hexBytes[i];
        for (unsigned bit = 0; bit < 8; ++bit)
          crc = (crc << 1) ^ ((crc & 0x80) ? 7 : 0);
      }
      if (crc != hexBytes[n-1]) return false;
      if (sizing) { sizes.decode(hexBytes, n-1); return false; }
      Sample next{};
      if (objects) {
        if (!next.objects.decode(hexBytes, n-1)) return false;
        next.objectMode = true;
        if (sizes.matches(next.objects)) next.sizes = sizes;
        sizes.valid = false;
      } else {
        if (!next.tag.decode(hexBytes)) return false;
        next.tagMode = true;
      }
      next.fresh = true;
      s = next;
      return true;
    }
    int nibble = byte >= '0' && byte <= '9' ? byte - '0' :
                 byte >= 'A' && byte <= 'F' ? byte - 'A' + 10 : -1;
    if (digits >= int(sizeof(hexBytes)*2) || nibble < 0) { digits = -1; return false; }
    if (digits & 1) hexBytes[digits/2] |= nibble;
    else hexBytes[digits/2] = nibble << 4;
    ++digits;
    return false;
  }
public:
  bool push(uint8_t byte, Sample &s) {
    if (pushHex(byte, s)) return true;
    memmove(window, window + 1, 7);
    window[7] = byte;
    if (window[0] != 0xa5 || window[1] != 0x5a || window[2] > 1) return false;
    uint8_t crc = 0;
    for (unsigned i = 2; i < 7; ++i) {
      crc ^= window[i];
      for (unsigned bit = 0; bit < 8; ++bit)
        crc = (crc << 1) ^ ((crc & 0x80) ? 7 : 0);
    }
    int16_t angle = int16_t((window[3] << 8) | window[4]);
    uint16_t mm = (window[5] << 8) | window[6];
    if (crc != byte || angle < -900 || angle > 900 ||
        (!window[2] && (angle || mm))) return false;
    s = Sample{};
    s.fresh = true;
    s.found = window[2];
    s.bearing10 = angle;
    s.distanceMm = mm;
    return true;
  }
};
}
