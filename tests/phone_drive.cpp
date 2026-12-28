// g++ -std=c++11 -Wall -Wextra -Werror -Isrc tests/phone_drive.cpp -o /tmp/pd && /tmp/pd
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <initializer_list>
#include "PhoneDrive.h"
using namespace phonedrive;

struct Rig {
  Controller c;
  int motor[5] = {0};
  int frames = 0;
  int8_t forward = 0, turn = 0;
  uint8_t flags = 0, sequence = 0, detail[6] = {0};
  void run(uint32_t now, bool blocked = false) {
    const Output o = c.tick(now, blocked);
    for (int i = 0; i < 2; ++i) if (o.stop[i]) motor[o.stop[i]] = 0;
    for (int i = 0; i < 2; ++i) if (o.motor[i]) motor[o.motor[i]] = o.duty[i];
    if (!o.send) return;
    assert(driverelay::valid(o.packet, sizeof o.packet) && o.packet[4] == 0);
    assert(driverelay::crc8(o.detail, 5) == o.detail[5]); memcpy(detail, o.detail, 6); sequence = o.packet[1];
    ++frames; flags = o.packet[2]; forward = int8_t(o.packet[3]); turn = int8_t(o.packet[5]);
  }
};

int main() {
  // 和 Donkey Car 的 TwoWheelSteeringThrottle 相同：內側輪減速，打滿時停住；油門 0 時不動。
  auto is = [](Wheels w, int left, int right) { return w.left == left && w.right == right; };
  assert(is(mix(60, 0), 60, 60) && is(mix(60, 50), 30, 60) && is(mix(60, -50), 60, 30));
  assert(is(mix(60, 100), 0, 60) && is(mix(60, -100), 60, 0) && is(mix(0, 100), 0, 0));
  assert(is(mix(-60, 50), -30, -60) && is(mix(32000, -32000), 100, 0));
  for (int throttle = -100; throttle <= 100; ++throttle)      // 任何操作都不會讓兩輪反向轉
    for (int steering = -100; steering <= 100; ++steering) {
      const Wheels w = mix(throttle, steering); assert(w.left * w.right >= 0);
    }

  for (uint32_t base : {1000u, 0xfffffe00u}) {   // 含 millis 歸零
    Rig r; uint32_t t = base;
    r.run(t); assert(!r.frames);                 // 沒人開車時不送、不碰馬達
    assert(r.c.leftMotor() == -3 && r.c.rightMotor() == -4);   // 預設
    assert(r.c.configure(0, 1, -1) && r.c.configure(0, 5, 1) && r.c.configure(0, 0, 1));   // 左右輪不可同一顆
    assert(r.c.configure(1, 1, -2));             // 沒在控制的手機不能改
    assert(!r.c.configure(0, 1, -2));            // 開機載入
    assert(!r.c.drive(1, 50, 0, t)); r.run(t);
    assert(r.motor[1] == 0 && !(r.flags & 1));   // 必須先放開油門
    assert(!r.c.drive(1, 0, 0, t += 50)); r.run(t);
    assert(!r.c.drive(1, 50, 30, t += 50)); r.run(t);
    assert(r.motor[1] == 35 && r.motor[2] == -50 && r.flags == 1);
    assert(r.forward == 53 && r.turn == 9);     // 車子的動作不受反向設定影響
    assert(r.detail[0] == 1 && int8_t(r.detail[1]) == -2 && r.detail[2] == 63 && r.detail[3] == 38 && r.detail[4] == r.sequence);
    assert(r.c.drive(2, 0, 0, t));         // 第二支手機不能搶
    assert(r.c.record(2, true, true, t) && r.c.record(1, true, false, t));
    assert(!r.c.record(1, true, true, t)); r.run(t += 20); assert(r.flags == 3);

    // 值不變時每 50 ms 一筆。
    const int before = r.frames;
    for (int i = 0; i < 40; ++i) { t += 10; r.c.drive(1, 50, 30, t); r.run(t); }
    assert(r.frames - before == 8);

    // 換馬達：舊的停下，且要重新放開油門。
    assert(!r.c.configure(1, 3, 4, false) && r.c.leftMotor() == 1);   // 只檢查，不套用
    assert(r.c.configure(2, 3, 4) && !r.c.configure(1, 3, 4));
    r.c.drive(1, 50, 30, t += 10); r.run(t); r.run(t += 50);
    assert(!r.motor[1] && !r.motor[2] && !r.motor[3] && !r.motor[4]);
    r.c.drive(1, 0, 0, t); r.c.drive(1, 50, 0, t); r.run(t += 50);
    assert(r.motor[3] == 50 && r.motor[4] == 50 && r.c.recording());

    // 499 ms 還在開，500 ms 停車並取消錄影；之後仍送「未駕駛、未錄影」，3 秒後安靜。
    r.c.drive(1, 50, 0, t); const uint32_t last = t;
    r.run(last + 499); assert(r.motor[3] == 50 && r.c.recording());
    r.run(last + 500); assert(!r.motor[3] && !r.motor[4] && !r.c.recording());
    r.run(last + 520); assert(r.flags == 0 && r.forward == 0 && r.c.notice() == Notice::Lost);
    for (t = last + 530; t != last + 3490; t += 10) r.run(t);
    int count = r.frames; r.run(last + 3600); r.run(last + 3700); assert(r.frames == count);

    // 恢復連線時油門仍推著：不動也不自動恢復錄影，放開後才能再開。
    t = last + 4000;
    r.c.drive(1, 50, 0, t); r.run(t); assert(!r.motor[3] && !(r.flags & 2));
    r.c.drive(1, 0, 0, t += 50); r.c.drive(1, 50, 0, t); r.run(t); assert(r.motor[3] == 50);

    // 停車命令：停止錄影，放開前不動。
    r.c.record(1, true, true, t); r.c.halt(); r.run(t += 20); assert(!r.motor[3] && !r.flags);
    r.c.drive(1, 50, 0, t); r.run(t += 50); assert(!r.motor[3] && r.c.notice() == Notice::Halted);
    r.c.drive(1, 0, 0, t); r.c.drive(1, 50, 0, t); r.run(t += 50); assert(r.motor[3] == 50);

    // 相機錯誤：剛按下時忽略舊狀態，之後取消錄影，車子照開。
    r.c.record(1, true, true, t); r.c.cameraError(t + 1499); assert(r.c.recording());
    r.c.cameraError(t + 1500); assert(!r.c.recording() && r.c.owner() == 1);

    // 積木程式開始或主控接手：停車並放棄控制。
    r.run(t += 50, true); assert(!r.motor[3] && !r.motor[4] && !r.c.owner());
    assert(r.c.drive(1, 0, 0, t)); r.run(t += 50);
    assert(!r.c.drive(2, 0, 0, t));        // 換人
    r.c.drive(2, 40, 0, t); r.run(t += 50); assert(r.motor[3] == 40);
    r.c.disconnected(1); r.run(t += 20); assert(r.motor[3] == 40);
    r.c.disconnected(2); r.run(t += 1); assert(!r.motor[3] && !r.motor[4]);
  }

  // 相機回報
  driverelay::RecorderParser p; driverelay::RecorderStatus s;
  uint8_t b[6] = {0x24, 0x01, 0x23, 0x04, 0xD2, 0}; b[5] = driverelay::crc8(b, 5);
  char line[24]; auto push = [&]{ bool ok = false; for (const char *c = line; *c; ++c) ok = p.push(uint8_t(*c), s) || ok; return ok; };
  snprintf(line, sizeof line, "xx@R%02X%02X%02X%02X%02X%02X\n", b[0], b[1], b[2], b[3], b[4], b[5]);
  assert(push() && s.card == 2 && s.drive == 4 && !s.error && s.run == 0x123 && s.photos == 1234);
  line[6] ^= 1; assert(!push());
  snprintf(line, sizeof line, "@D%02X%02X%02X%02X%02X%02X\n", b[0], b[1], b[2], b[3], b[4], b[5]); assert(!push());
  puts("PASS phone drive");
}
