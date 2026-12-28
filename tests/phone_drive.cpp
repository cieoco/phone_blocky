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
  uint8_t flags = 0;
  void run(uint32_t now, bool blocked = false) {
    const Output o = c.tick(now, blocked);
    for (int i = 0; i < 2; ++i) if (o.stop[i]) motor[o.stop[i]] = 0;
    for (int i = 0; i < 2; ++i) if (o.motor[i]) motor[o.motor[i]] = o.duty[i];
    if (!o.send) return;
    assert(driverelay::valid(o.packet, sizeof o.packet) && o.packet[4] == 0);
    ++frames; flags = o.packet[2]; forward = int8_t(o.packet[3]); turn = int8_t(o.packet[5]);
  }
};

int main() {
  // 兩輪換算：等比例縮小，左轉時右輪較快。
  Wheels w = mix(60, 0); assert(w.left == 60 && w.right == 60);
  w = mix(50, 30); assert(w.left == 20 && w.right == 80);
  w = mix(100, 50); assert(w.left == 33 && w.right == 100);
  w = mix(0, -40); assert(w.left == 40 && w.right == -40);
  w = mix(-32000, 32000); assert(w.left == -100 && w.right == 0);

  for (uint32_t base : {1000u, 0xfffffe00u}) {   // 含 millis 歸零
    Rig r; uint32_t t = base;
    r.run(t); assert(!r.frames);                 // 沒人開車時不送、不碰馬達
    assert(r.c.leftMotor() == -3 && r.c.rightMotor() == -4);   // 預設
    assert(r.c.configure(0, 1, -1) && r.c.configure(0, 5, 1) && r.c.configure(0, 0, 1));   // 左右輪不可同一顆
    assert(r.c.configure(1, 1, -2));             // 沒在控制的手機不能改
    assert(!r.c.configure(0, 1, -2));            // 開機載入
    assert(!r.c.drive(1, 50, 0, t)); r.run(t);
    assert(r.motor[1] == 0 && !(r.flags & 1));   // 必須先放開搖桿
    assert(!r.c.drive(1, 0, 0, t += 50)); r.run(t);
    assert(!r.c.drive(1, 50, 30, t += 50)); r.run(t);
    assert(r.motor[1] == 20 && r.motor[2] == -80 && r.flags == 1);
    assert(r.forward == 63 && r.turn == 38);     // 標籤來自實際輪速，反向設定不影響
    assert(r.c.drive(2, 0, 0, t));         // 第二支手機不能搶
    assert(r.c.record(2, true, true, t) && r.c.record(1, true, false, t));
    assert(!r.c.record(1, true, true, t)); r.run(t += 20); assert(r.flags == 3);

    // 值不變時每 50 ms 一筆。
    const int before = r.frames;
    for (int i = 0; i < 40; ++i) { t += 10; r.c.drive(1, 50, 30, t); r.run(t); }
    assert(r.frames - before == 8);

    // 換馬達：舊的停下，且要重新放開搖桿。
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

    // 恢復連線時搖桿仍推著：不動也不自動恢復錄影，放開後才能再開。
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

  char wl[driverelay::kLine]; driverelay::formatWheels(-3, -4, wl);
  assert(!memcmp(wl, "@WFDFC000000", 12) && wl[14] == '\n');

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
