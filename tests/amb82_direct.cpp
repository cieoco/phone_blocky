// Host test for the AMB82 direct UART path: camera bytes -> VisionFrame decoder ->
// Amb82Link observation frame -> VisionObservation (the same object the blocks read).
// Run: bash tools/check_amb82_direct.sh (Windows: wsl bash ...). No board access.
#include <algorithm>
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
// Camera output with box sizes: '%' line, then the unchanged '#' line.
struct Box { uint8_t cls, score, x, y, w, h; };
static std::vector<uint8_t> boxes(const std::vector<Box> &list) {
  std::vector<uint8_t> objects = {uint8_t(list.size())}, sizes = objects;
  for (auto &b : list) objects.insert(objects.end(), {b.cls, b.score, b.x, b.y});
  sizes.push_back(crc8(objects.data(), objects.size()));
  for (auto &b : list) sizes.insert(sizes.end(), {b.w, b.h});
  auto out = hexLine('%', sizes), second = hexLine('#', objects);
  out.insert(out.end(), second.begin(), second.end());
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
      if (const int size = amb82link::toSizeFrame(sample, frame)) obs.receive(frame, size, now);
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
  assert(link.obs.read(13, 5799) == 1 && link.obs.read(13, 5800) == 0);   // about 3 results a second: 700 ms
  // Box sizes: a camera without them reads -1; a '%' line counts only for its own '#' line.
  {
    Link box;
    box.feed(hexLine('#', {1, 0, 80, 50, 50}), 100);
    assert(box.obs.read(22, 101, 0) == -1 && box.obs.read(18, 101, 0) == 50);
    box.feed(boxes({{0, 80, 50, 50, 20, 60}, {41, 90, 10, 10, 5, 8}}), 200);
    assert(box.obs.read(21, 201, 0) == 20 && box.obs.read(22, 201, 0) == 60);
    assert(box.obs.read(21, 201, 41) == 5 && box.obs.read(22, 201) == 8);
    assert(box.obs.read(22, 201, 39) == -1 && box.obs.read(22, 900, 0) == -1);
    box.feed(hexLine('#', {1, 0, 80, 50, 50}), 600);
    assert(box.obs.read(22, 601, 0) == -1);
    auto lines = boxes({{0, 80, 50, 50, 20, 60}});
    box.feed(std::vector<uint8_t>(lines.begin(), std::find(lines.begin(), lines.end(), '\n') + 1), 700);
    box.feed(hexLine('#', {1, 0, 80, 51, 50}), 700);   // different result: sizes dropped
    assert(box.obs.read(18, 701, 0) == 51 && box.obs.read(22, 701, 0) == -1);
    const std::vector<Box> seven(7, Box{0, 100, 50, 50, 100, 100});
    assert(boxes(seven).size() == 98);   // must fit the camera's 100-byte frame
    box.feed(boxes(seven), 800);
    assert(box.obs.read(14, 801, 0) == 7 && box.obs.read(22, 801, 0) == 100);
    box.feed(boxes({}), 900);
    assert(box.obs.read(13, 901) == 1 && box.obs.read(15, 901, 0) == 0 && box.obs.read(22, 901, 0) == -1);
  }
  // Same person: nearest box wins over the most confident one while the program keeps reading.
  {
    Link box;
    auto x = [&](uint32_t t) { return box.obs.read(18, t, 0); };
    box.feed(boxes({{0, 90, 30, 50, 10, 50}, {0, 60, 70, 50, 20, 80}}), 100);
    assert(x(100) == 30);
    box.feed(boxes({{0, 95, 85, 50, 20, 80}, {0, 40, 34, 50, 11, 51}}), 200);
    assert(x(200) == 34 && box.obs.read(22, 200, 0) == 51 && box.obs.read(17, 200, 0) == 40);
    assert(box.obs.read(18, 200) == 85);                // "all classes" still means most confident
    box.feed(boxes({{0, 95, 85, 50, 20, 80}}), 300);    // our person missed once: do not jump
    assert(x(300) == -1 && box.obs.read(15, 300, 0) == 0 && box.obs.read(14, 300, 0) == 1);
    box.feed(boxes({{0, 95, 85, 50, 20, 80}, {0, 40, 40, 50, 11, 51}}), 400);
    assert(x(400) == 40);
    for (uint32_t t = 500; t < 1400; t += 100) { box.feed(boxes({{0, 95, 88, 50, 20, 80}}), t); assert(x(t) == -1); }
    box.feed(boxes({{0, 95, 88, 50, 20, 80}}), 1400);   // gone for a second: take the other one
    assert(x(1400) == 88);
    // Nobody reading for a second (program restarted): choose the most confident again.
    box.feed(boxes({{0, 95, 20, 50, 20, 80}, {0, 50, 75, 50, 20, 80}}), 2400);
    assert(x(2400) == 20);
  }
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
