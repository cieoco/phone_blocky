// Host test for the AMB82 direct UART path: camera bytes -> VisionFrame decoder ->
// Amb82Link observation frame -> VisionObservation (the same object the blocks read).
// Run: bash tools/check_amb82_direct.sh (Windows: wsl bash ...). No board access.
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>
#include "Amb82Link.h"
#include "VisionObservation.h"

static uint8_t crc8(const uint8_t *p, size_t n) {
  uint8_t crc = 0;
  for (size_t i = 0; i < n; ++i) {
    crc ^= p[i];
    for (int b = 0; b < 8; ++b) crc = (crc << 1) ^ ((crc & 0x80) ? 7 : 0);
  }
  return crc;
}
static std::vector<uint8_t> colorFrame(bool found, int16_t bearing, uint16_t mm) {
  std::vector<uint8_t> f = {0xa5, 0x5a, uint8_t(found), uint8_t(uint16_t(bearing) >> 8),
                            uint8_t(bearing), uint8_t(mm >> 8), uint8_t(mm)};
  f.push_back(crc8(f.data() + 2, 5));
  return f;
}
static std::vector<uint8_t> hexLine(char start, std::vector<uint8_t> payload) {
  payload.push_back(crc8(payload.data(), payload.size()));
  std::vector<uint8_t> out = {uint8_t(start)};
  const char *digits = "0123456789ABCDEF";
  for (uint8_t b : payload) { out.push_back(digits[b >> 4]); out.push_back(digits[b & 15]); }
  out.push_back('\n');
  return out;
}
static std::vector<uint8_t> word(int16_t v) { return {uint8_t(uint16_t(v) >> 8), uint8_t(v)}; }

struct Link {
  vision::Decoder decoder;
  vision::Sample sample;
  VisionObservation obs;
  int frames = 0;
  void feed(const std::vector<uint8_t> &bytes, uint32_t now) {
    for (uint8_t b : bytes) {
      if (!decoder.push(b, sample)) continue;
      uint8_t frame[30];
      obs.receive(frame, amb82link::toObservationFrame(sample, frame), now);
      ++frames;
    }
  }
};

int main() {
  // Color: found, negative bearing, then timeout clears to 0/0/-1.
  Link link;
  link.feed(colorFrame(true, -123, 850), 1000);
  assert(link.frames == 1);
  assert(link.obs.read(0, 1010) == 1 && link.obs.read(1, 1010) == -123 && link.obs.read(2, 1010) == 850);
  assert(link.obs.read(0, 1349) == 1);
  assert(link.obs.read(0, 1350) == 0 && link.obs.read(1, 1350) == 0 && link.obs.read(2, 1350) == -1);
  link.feed(colorFrame(false, 0, 0), 2000);
  assert(link.obs.read(0, 2001) == 0 && link.obs.read(2, 2001) == -1);

  // Corrupt CRC and truncated frames are ignored; the next whole frame still decodes.
  auto bad = colorFrame(true, 100, 500); bad.back() ^= 1;
  link.feed(bad, 3000);
  auto cut = colorFrame(true, 200, 600); cut.resize(5);
  link.feed(cut, 3000);
  assert(link.frames == 2);
  link.feed(colorFrame(true, 900, 65535), 3000);
  assert(link.frames == 3 && link.obs.read(1, 3001) == 900 && link.obs.read(2, 3001) == 65535);
  link.feed(colorFrame(true, 901, 1), 3000);   // out of range bearing rejected
  assert(link.frames == 3);

  // AprilTag ID 0 with pose.
  std::vector<uint8_t> tag = {3, 0, 0};
  for (int16_t v : {41, 50, 1574, -39, -98, -1556}) { auto w = word(v); tag.insert(tag.end(), w.begin(), w.end()); }
  link.feed(hexLine('!', tag), 4000);
  assert(link.frames == 4);
  assert(link.obs.read(3, 4001) == 1 && link.obs.read(4, 4001) == 1 && link.obs.read(5, 4001) == 1);
  assert(link.obs.read(6, 4001) == 0 && link.obs.read(7, 4001) == 41 && link.obs.read(9, 4001) == 1574);
  assert(link.obs.read(12, 4001) == -1556);
  assert(link.obs.read(0, 4001) == 0);   // color reading cleared by the mode change
  // No tag: ID -1.
  std::vector<uint8_t> none = {0, 0xff, 0xff};
  none.resize(15, 0);
  link.feed(hexLine('!', none), 4100);
  assert(link.obs.read(3, 4101) == 1 && link.obs.read(4, 4101) == 0 && link.obs.read(6, 4101) == -1);
  // AprilTag stays fresh for 700 ms; a slow camera must not make the block flicker.
  assert(link.obs.read(3, 4799) == 1 && link.obs.read(3, 4800) == 0);

  // Objects: person 71% at (28,57) and a cup; class filter picks the right one.
  link.feed(hexLine('#', {2, 0, 71, 28, 57, 41, 60, 70, 20}), 5000);
  assert(link.obs.read(13, 5001) == 1 && link.obs.read(14, 5001) == 2 && link.obs.read(15, 5001) == 1);
  assert(link.obs.read(16, 5001) == 0 && link.obs.read(17, 5001) == 71 && link.obs.read(18, 5001) == 28);
  assert(link.obs.read(16, 5001, 41) == 41 && link.obs.read(19, 5001, 41) == 20);
  assert(link.obs.read(15, 5001, 39) == 0 && link.obs.read(16, 5001, 39) == -1);
  assert(link.obs.read(3, 5001) == 0);   // AprilTag cleared
  // Empty but fresh result.
  link.feed(hexLine('#', {0}), 5100);
  assert(link.obs.read(13, 5101) == 1 && link.obs.read(14, 5101) == 0);
  assert(link.obs.read(13, 5449) == 1 && link.obs.read(13, 5450) == 0);   // objects keep 350 ms
  // Interleaved noise (kit-net lines, partial frames) does not desynchronise decoding.
  const std::string noise = "@N0102\nXYZ!12\n#ZZ\n";
  link.feed(std::vector<uint8_t>(noise.begin(), noise.end()), 5200);
  link.feed(colorFrame(true, 5, 10), 5200);
  assert(link.obs.read(1, 5201) == 5);

  // Mode command throttle: new mode at once, same mode at most once a second.
  amb82link::ModeThrottle throttle;
  assert(!throttle.shouldSend(0, 0) && !throttle.shouldSend(4, 0));
  assert(throttle.shouldSend(2, 100));
  assert(!throttle.shouldSend(2, 110) && !throttle.shouldSend(2, 1099));
  assert(throttle.shouldSend(2, 1100));
  assert(throttle.shouldSend(1, 1110));
  throttle.reset();
  assert(throttle.shouldSend(1, 1120));
  assert(std::string(amb82link::modeLine(1)) == "@MODE:COLOR\n");
  assert(std::string(amb82link::modeLine(2)) == "@MODE:APRILTAG\n");
  assert(std::string(amb82link::modeLine(3)) == "@MODE:OBJECTS\n");
  std::puts("AMB82 direct UART: color/AprilTag/objects decode, CRC/truncation/noise, timeout and mode throttle PASS");
}
