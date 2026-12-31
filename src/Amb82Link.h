#ifndef AMB82_LINK_H
#define AMB82_LINK_H
// AMB82 直連的純邏輯（無 Arduino 依賴，可在電腦上測）：
// UART 觀測 → 與 I2C 0x6A/0x6B/0x6C 相同的內部幀，以及模式切換指令的節流。
#include <stdint.h>
#include <string.h>
#include "VisionFrame.h"

namespace amb82link {

// 轉成 VisionObservation::receive() 吃的格式；回傳長度。
inline int toObservationFrame(const vision::Sample &s, uint8_t out[30]) {
  if (s.objectMode) {
    const unsigned size = s.objects.length();
    out[0] = 0x6c;
    memcpy(out + 1, s.objects.bytes, size);
    return int(size + 1);
  }
  if (s.tagMode) {
    out[0] = 0x6b;
    memcpy(out + 1, s.tag.bytes, sizeof(s.tag.bytes));
    return 16;
  }
  const uint16_t angle = uint16_t(s.bearing10);
  out[0] = 0x6a;
  out[1] = s.found ? 1 : 0;
  out[2] = uint8_t(angle >> 8);
  out[3] = uint8_t(angle);
  out[4] = uint8_t(s.distanceMm >> 8);
  out[5] = uint8_t(s.distanceMm);
  return 6;
}

// 物件框寬高：0x6C 的第二種長度，要在物件幀之前送。相機沒送寬高時回傳 0。
inline int toSizeFrame(const vision::Sample &s, uint8_t out[30]) {
  if (!s.objectMode || !s.sizes.valid) return 0;
  out[0] = 0x6c;
  memcpy(out + 1, s.sizes.bytes, s.sizes.length());
  return int(s.sizes.length() + 1);
}

// 1 色標、2 AprilTag、3 物件；與主控轉送的 ASCII 指令相同。
inline const char *modeLine(uint8_t mode) {
  return mode == 1 ? "@MODE:COLOR\n" : mode == 2 ? "@MODE:APRILTAG\n" :
         mode == 3 ? "@MODE:OBJECTS\n" : nullptr;
}

// 積木放在 loop 時每 10 ms 就會執行一次；同一模式每秒最多重送一次，
// 換模式立即送。相機本身也會略過重複指定的目前模式。
class ModeThrottle {
  uint8_t last = 0;
  uint32_t at = 0;
public:
  static const uint32_t kRepeatMs = 1000;
  bool shouldSend(uint8_t mode, uint32_t now) {
    if (!modeLine(mode)) return false;
    if (mode == last && now - at < kRepeatMs) return false;
    last = mode;
    at = now;
    return true;
  }
  void reset() { last = 0; at = 0; }
};

} // namespace amb82link
#endif
