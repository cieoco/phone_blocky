#pragma once
#include "DriveRelay.h"
namespace amb82direct {
constexpr uint32_t kRecognitionQuietMs = 1000;
struct Stats { uint32_t frames = 0, lastFrameMs = 0; };
inline Stats &stats() { static Stats s; return s; }
inline bool ready() { return false; }
inline bool recorder(driverelay::RecorderStatus &) { return false; }
inline bool autodrive(driverelay::AutoStatus &) { return false; }
inline bool coverage(driverelay::Coverage &) { return false; }
inline void setClock(uint32_t) {} inline void queueDrive(const uint8_t *, size_t, const uint8_t *) {}
}
