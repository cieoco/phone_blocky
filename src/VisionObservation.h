#pragma once
#include <stdint.h>
#include "AprilTagObservation.h"
#include "ObjectObservation.h"

// The bridge and interpreter serialize access to this snapshot with visionMux.
class VisionObservation {
public:
  enum class Mode : uint8_t { Waiting, Stale, Color, Tag, Objects };
  struct Status { Mode mode; bool found; };
  // AprilTag results arrive only about 3 times a second (gaps up to ~460 ms measured),
  // and object results 3.2-3.7 times a second, so they need a longer limit than color.
  static constexpr uint32_t kFreshMs = 350, kSlowFreshMs = 700;
  static constexpr uint32_t freshMs(bool slow) { return slow ? kSlowFreshMs : kFreshMs; }
private:
  Mode mode = Mode::Waiting;
  AprilTagObservation tag;
  ObjectObservation objects;
  ObjectSizes sizes, nextSizes;
  // 指定類別時鎖定同一個目標：每次結果選離上一個位置最近的框，避免在兩個人之間跳動。
  // 只有積木正在讀的類別才鎖定；1 秒沒看到或沒讀取，就重新選信心最高的。
  struct Track { uint32_t seen = 0, wanted = 0; uint8_t x = 0, y = 0; bool on = false, used = false; };
  static constexpr uint32_t kTrackMs = 1000;
  static constexpr int kTrackRange = 45;   // 每秒約 3 筆，車子轉向時位移大；超過畫面 45% 才視為另一個目標
  Track track[80];
  int8_t chosen[7];                        // 每一類選中的項目，記在該類第一次出現的位置
  void choose(uint32_t now) {
    for (unsigned i = 0; i < objects.count(); ++i) {
      const uint8_t* a = objects.item(i);
      chosen[i] = -1;
      bool first = true;
      for (unsigned j = 0; j < i; ++j) if (objects.item(j)[0] == a[0]) first = false;
      if (!first) continue;
      Track &t = track[a[0]];
      const bool lock = t.on && t.used && now - t.seen < kTrackMs && now - t.wanted < kTrackMs;
      long best = lock ? long(kTrackRange) * kTrackRange + 1 : 1;
      for (unsigned j = i; j < objects.count(); ++j) {
        const uint8_t* b = objects.item(j);
        if (b[0] != a[0]) continue;
        const long dx = long(b[2]) - t.x, dy = long(b[3]) - t.y;
        const long cost = lock ? dx*dx + dy*dy : -long(b[1]);
        if (cost < best) { best = cost; chosen[i] = int8_t(j); }
      }
      if (chosen[i] < 0) continue;
      const uint8_t* b = objects.item(chosen[i]);
      t.x = b[2]; t.y = b[3]; t.seen = now; t.on = true;
    }
  }
  bool found = false;
  int angle = 0, mm = 0;
  uint32_t received = 0;
public:
  void clear() { mode = Mode::Waiting; }
  Status status(uint32_t now) {
    if (mode != Mode::Waiting && now - received >= freshMs(mode == Mode::Tag || mode == Mode::Objects)) mode = Mode::Stale;
    const bool target = mode == Mode::Color ? found : mode == Mode::Tag ? tag.found() :
                        mode == Mode::Objects && objects.count() != 0;
    return {mode, target};
  }
  void receive(const uint8_t *frame, int len, uint32_t now) {
    if (len >= 2 && frame[0] == 0x6c) {
      if (len & 1) { nextSizes.decode(frame + 1, len - 1); return; }   // 下一筆物件的寬高
      if (!objects.decode(frame + 1, len - 1)) return;
      sizes = nextSizes;
      sizes.valid = sizes.matches(objects);
      nextSizes.valid = false;
      choose(now);
      mode = Mode::Objects;
      received = now;
      return;
    }
    if (len == 16 && frame[0] == 0x6b) {
      if (!tag.decode(frame + 1)) return;
      mode = Mode::Tag;
      received = now;
      return;
    }
    if (len != 6 || frame[0] != 0x6a || frame[1] > 1) return;
    int bearing = int16_t((frame[2] << 8) | frame[3]);
    int distance = (frame[4] << 8) | frame[5];
    if (bearing < -900 || bearing > 900 || (!frame[1] && (bearing || distance))) return;
    mode = Mode::Color;
    found = frame[1];
    angle = bearing;
    mm = distance;
    received = now;
  }
  int read(int field, uint32_t now, int classId = -1) {
    const auto current = status(now).mode;
    const bool tagMode = current == Mode::Tag, objectMode = current == Mode::Objects;
    if (field == 20) return current == Mode::Color;
    if (field >= 13 && field <= 22) {
      if (field == 13) return objectMode;
      if (classId >= 0 && classId < 80) { track[classId].wanted = now; track[classId].used = true; }
      int best = -1;
      int count = 0;
      for (unsigned i = 0; objectMode && i < objects.count(); ++i) {
        const uint8_t* item = objects.item(i);
        if (classId >= 0 && item[0] != classId) continue;
        if (classId >= 0) { if (!count) best = chosen[i]; }
        else if (best < 0 || item[1] > objects.item(best)[1]) best = int(i);
        ++count;
      }
      if (field == 14) return count;
      if (field == 15) return best >= 0;
      if (field >= 21) return best >= 0 && sizes.valid ? sizes.item(best)[field - 21] : -1;
      return best >= 0 ? objects.item(best)[field - 16] : (field == 17 ? 0 : -1);
    }
    if (field >= 3) {
      if (field == 3) return tagMode;
      if (field == 4) return tagMode && tag.found();
      if (field == 5) return tagMode && tag.poseValid();
      if (field == 6) return tagMode && tag.found() ? tag.word(0) : -1;
      return tagMode && tag.poseValid() && field <= 12 ? tag.word(field - 6) : 0;
    }
    if (current != Mode::Color || !found) return field == 2 ? -1 : 0;
    return field == 0 ? 1 : field == 1 ? angle : mm;
  }
};
