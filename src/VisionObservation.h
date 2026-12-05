#pragma once
#include <stdint.h>
#include "AprilTagObservation.h"
#include "ObjectObservation.h"

// The bridge and interpreter serialize access to this snapshot with visionMux.
class VisionObservation {
  bool tagMode = false;
  AprilTagObservation tag;
  bool objectMode = false;
  ObjectObservation objects;
  bool found = false;
  int angle = 0, mm = 0;
  uint32_t received = 0;
public:
  void clear() { found = tagMode = objectMode = false; }
  void receive(const uint8_t *frame, int len, uint32_t now) {
    if (len >= 2 && frame[0] == 0x6c) {
      if (!objects.decode(frame + 1, len - 1)) return;
      objectMode = true;
      tagMode = found = false;
      received = now;
      return;
    }
    if (len == 16 && frame[0] == 0x6b) {
      if (!tag.decode(frame + 1)) return;
      objectMode = false;
      tagMode = true;
      found = false;
      received = now;
      return;
    }
    if (len != 6 || frame[0] != 0x6a || frame[1] > 1) return;
    int bearing = int16_t((frame[2] << 8) | frame[3]);
    int distance = (frame[4] << 8) | frame[5];
    if (bearing < -900 || bearing > 900 || (!frame[1] && (bearing || distance))) return;
    objectMode = tagMode = false;
    found = frame[1];
    angle = bearing;
    mm = distance;
    received = now;
  }
  int read(int field, uint32_t now, int classId = -1) {
    if (now - received >= 350) clear();
    if (field >= 13) {
      if (field == 13) return objectMode;
      const uint8_t* best = nullptr;
      int count = 0;
      for (unsigned i = 0; objectMode && i < objects.count(); ++i) {
        const uint8_t* item = objects.item(i);
        if (classId >= 0 && item[0] != classId) continue;
        ++count;
        if (!best || item[1] > best[1]) best = item;
      }
      if (field == 14) return count;
      if (field == 15) return count != 0;
      if (field < 16 || field > 19) return 0;
      return best ? best[field - 16] : (field == 17 ? 0 : -1);
    }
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
