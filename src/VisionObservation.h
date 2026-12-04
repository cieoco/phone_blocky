#pragma once
#include <stdint.h>
#include "AprilTagObservation.h"

// The bridge and interpreter serialize access to this snapshot with visionMux.
class VisionObservation {
  bool tagMode = false;
  AprilTagObservation tag;
  bool found = false;
  int angle = 0, mm = 0;
  uint32_t received = 0;
public:
  void clear() { found = tagMode = false; }
  void receive(const uint8_t *frame, int len, uint32_t now) {
    if (len == 16 && frame[0] == 0x6b) {
      if (!tag.decode(frame + 1)) return;
      tagMode = true;
      found = false;
      received = now;
      return;
    }
    if (len != 6 || frame[0] != 0x6a || frame[1] > 1) return;
    int bearing = int16_t((frame[2] << 8) | frame[3]);
    int distance = (frame[4] << 8) | frame[5];
    if (bearing < -900 || bearing > 900 || (!frame[1] && (bearing || distance))) return;
    tagMode = false;
    found = frame[1];
    angle = bearing;
    mm = distance;
    received = now;
  }
  int read(int field, uint32_t now) {
    if (now - received >= 350) clear();
    if (field >= 3) {
      if (field == 3) return tagMode;
      if (field == 4) return tagMode && tag.found();
      if (field == 5) return tagMode && tag.poseValid();
      if (field == 6) return tagMode && tag.found() ? tag.word(0) : -1;
      return tagMode && tag.poseValid() && field <= 12 ? tag.word(field - 6) : 0;
    }
    if (!found) return field == 2 ? -1 : 0;
    return field == 0 ? 1 : field == 1 ? angle : mm;
  }
};
