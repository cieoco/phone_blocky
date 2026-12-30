// g++ -std=c++11 -Wall -Wextra -Werror -Isrc tests/phone_drive.cpp -o /tmp/pd && /tmp/pd
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <initializer_list>
#include "ApChannel.h"
#include "PhoneDrive.h"
#include "StaPause.h"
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
  // 兩條連線：晚到的舊命令不生效，停車只執行一次，但再晚到也會執行。
  { Order o; assert(o.newer(1) && o.newer(3) && !o.newer(2) && !o.newer(3));
    assert(o.stop(4) && !o.stop(4) && !o.newer(4) && o.newer(5));
    assert(o.newer(20) && o.stop(10) && !o.stop(10) && !o.newer(15) && o.newer(21)); }
  // 暫停基地台：開車頁從熱點開啟才暫停；手機短暫斷線不恢復，連續 30 秒沒有裝置才恢復。
  for (uint32_t t : {1000u, 0xffffff00u}) {
    StaPause p; assert(p.update(t, false, false, true) == StaPause::None && !p.paused());
    assert(p.update(t, true, true, true) == StaPause::None);          // 有人從基地台開車，不切斷
    assert(p.update(t, true, false, true) == StaPause::Pause && p.paused());
    assert(p.update(t += 60000, false, false, true) == StaPause::None && p.paused());   // 頁面關了但手機還在
    assert(p.update(t += 29999, false, false, false) == StaPause::None);
    assert(p.update(t += 10, true, false, false) == StaPause::None);  // 又連上，重新計時
    assert(p.update(t += 29999, false, false, false) == StaPause::None && p.paused());
    assert(p.update(t += 1, false, false, false) == StaPause::Resume && !p.paused());
  }
  // 熱點頻道：避開吵的，差不多空時用板子編號分散。
  { apchannel::Survey empty; assert(empty.pick(0) == 1 && empty.pick(1) == 6 && empty.pick(2) == 11);
    apchannel::Survey s; s.add(1, -40); s.add(6, -45); for (int id = 0; id < 9; ++id) assert(s.pick(id) == 11);
    apchannel::Survey m; m.add(3, -40); for (int id = 0; id < 9; ++id) assert(m.pick(id) == 11);
    assert(apchannel::valid(0) && apchannel::valid(11) && !apchannel::valid(3) && !apchannel::valid(-1)); }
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

  // 自動駕駛
  for (uint32_t base : {1000u, 0xfffff000u}) {
    Rig r; uint32_t t = base; driverelay::AutoStatus a;
    auto step = [&](uint32_t ms, bool result) {   // 手機每 50 ms 送心跳，相機每 100 ms 一個結果
      for (uint32_t end = t + ms; t != end;) {
        t += 10;
        if ((t - base) % 50 == 0) r.c.drive(1, 0, 0, t);
        if (result && (t - base) % 100 == 0) ++a.sequence;
        r.c.autoReport(a, t); r.run(t);
      }
    };
    auto still = [&] { return !r.motor[3] && !r.motor[4]; };
    auto start = [&] { r.c.drive(1, 0, 0, t); return r.c.automatic(1, 30, true, t); };
    assert(r.c.automatic(1, 30, true, t));                   // 還沒接手
    r.c.drive(1, 0, 0, t);
    assert(r.c.automatic(2, 30, true, t) && r.c.automatic(1, 30, false, t));
    r.c.drive(1, 40, 0, t); assert(r.c.automatic(1, 30, true, t));   // 油門沒放開
    r.c.drive(1, 0, 0, t); r.c.record(1, true, true, t); assert(r.c.automatic(1, 30, true, t));   // 錄影中
    r.c.record(1, false, true, t);

    // 讀取模型時不動；第一個新結果後才走，用同一個 mix()。
    assert(!start()); a.state = 1; a.sequence = 250; a.steering = 127;
    step(2000, false); assert(still() && r.c.autoState() == 1 && r.flags == 4);
    a.state = 2; step(200, true);                            // 序號會跨過 255
    assert(r.c.autoState() == 2 && r.motor[3] == 0 && r.motor[4] == -30);   // 往左：左輪停、右輪前進（預設反向）
    a.steering = -64; step(1000, true); assert(r.motor[3] == -30 && r.motor[4] == -15 && r.flags == 4);
    assert(r.c.record(1, true, true, t));                    // 自動駕駛中不錄影

    // 相機停住但一直重送舊結果：最後一個結果後 400 ms 停車，之後恢復也不會自己動。
    while ((t - base) % 100) step(10, true);
    step(390, false); assert(!still());
    step(10, false); assert(still() && !r.c.autoState() && r.c.autoNotice() == AutoNotice::NoResult);
    step(1000, true); assert(still() && r.flags == 1);   // 回到手動

    // 手機斷線：500 ms 停車。
    assert(!start()); step(300, true); assert(!still());
    uint32_t last = t; r.c.drive(1, 0, 0, t);
    for (int i = 1; i < 50; ++i) { if (i % 10 == 0) ++a.sequence; r.c.autoReport(a, last + i * 10); r.run(last + i * 10); }
    assert(!still()); ++a.sequence; r.c.autoReport(a, last + 500); r.run(last + 500);
    assert(still() && !r.c.owner() && !r.c.autoState() && r.c.losses() == 1); t = last + 1000;
    while ((t - base) % 50) t += 10;

    assert(!r.c.halts());
    // 停車、碰搖桿、停止、換輪子、程式接手、網頁關閉都會停。
    for (int why = 0; why < 6; ++why) {
      assert(!start()); step(300, true); assert(!still());
      if (why == 0) r.c.halt();
      if (why == 1) r.c.drive(1, 0, 20, t);
      if (why == 2) r.c.automatic(2, 0, true, t);
      if (why == 3) r.c.configure(1, -4, -3);
      if (why == 5) r.c.disconnected(1);
      r.c.autoReport(a, t + 10); r.run(t += 10, why == 4); r.run(t += 10); assert(still() && !r.c.autoState());
      if (why == 1) assert(r.c.autoNotice() == AutoNotice::Touched);
      if (why == 3) r.c.configure(1, -3, -4);
      while ((t - base) % 50) t += 10;
      step(500, true); assert(still());
    }

    // 相機回報錯誤：剛開始的 1 秒可能是舊的，之後停止並留下原因。
    a.state = 3; a.error = 2; assert(!start()); step(900, false); assert(r.c.autoState() == 1);
    step(200, false); assert(!r.c.autoState() && r.c.autoNotice() == AutoNotice::CameraError && r.c.autoError() == 2);
    // 相機沒有回應：10 秒後放棄。
    a.state = 0; assert(!start()); step(9900, false); assert(r.c.autoState() == 1);
    step(200, false); assert(r.c.autoNotice() == AutoNotice::NoAnswer && still());
    // 速度限制在 20..100；之後手動開車照常。
    a.state = 2; r.c.drive(1, 0, 0, t); assert(!r.c.automatic(1, 150, true, t)); a.steering = 0; step(300, true);
    assert(r.motor[3] == -100 && r.motor[4] == -100);
    r.c.halt(); step(100, true); r.c.drive(1, 50, 0, t); r.run(t += 50);
    assert(r.motor[3] == -50 && r.flags == 1 && r.c.autoNotice() == AutoNotice::None);
  }

  // 相機回報
  driverelay::RecorderParser p; driverelay::RecorderStatus s;
  uint8_t b[6] = {0x24, 0x01, 0x23, 0x04, 0xD2, 0}; b[5] = driverelay::crc8(b, 5);
  char line[24]; auto push = [&]{ bool ok = false; for (const char *c = line; *c; ++c) ok = p.push(uint8_t(*c), s) || ok; return ok; };
  snprintf(line, sizeof line, "xx@R%02X%02X%02X%02X%02X%02X\n", b[0], b[1], b[2], b[3], b[4], b[5]);
  assert(push() && s.card == 2 && s.drive == 4 && !s.error && s.run == 0x123 && s.photos == 1234);
  line[6] ^= 1; assert(!push());
  snprintf(line, sizeof line, "@D%02X%02X%02X%02X%02X%02X\n", b[0], b[1], b[2], b[3], b[4], b[5]); assert(!push());
  driverelay::AutoStatus a; char kind = 0;
  auto feed = [&]{ kind = 0; for (const char *c = line; *c; ++c) if (char k = p.push(uint8_t(*c), s, a)) kind = k; return kind; };
  snprintf(line, sizeof line, "@A20B4035807%02X\n", [] { uint8_t v[5] = {0x20, 0xB4, 3, 0x58, 7}; return driverelay::crc8(v, 5); }());
  assert(feed() == 'A' && a.state == 2 && !a.error && a.steering == -76 && a.label == 3 && a.confidence == 88 && a.sequence == 7);
  assert(!push()); line[3] ^= 1; assert(!feed());
  // 每個方向的張數：十個都收到才顯示，不合理的不收
  driverelay::Coverage c;
  auto count = [&](unsigned v0, unsigned v1, unsigned n) {
    const uint8_t v[5] = {uint8_t(v0), uint8_t(v1), uint8_t(n >> 8), uint8_t(n), 0};
    snprintf(line, sizeof line, "@C%02X%02X%02X%02X00%02X\n", v[0], v[1], v[2], v[3], driverelay::crc8(v, 5));
    kind = 0; for (const char *t = line; *t; ++t) if (char k = p.push(uint8_t(*t), s, a, c)) kind = k; return kind;
  };
  for (unsigned i = 0; i < 10; ++i) { assert(!c.complete()); assert(count(i / 5 << 4 | i % 5, 1, 1000 * i) == 'C'); }
  assert(c.complete() && c.state == 1 && c.count[0][3] == 3000 && c.count[1][4] == 9000 && s.photos == 1234);
  assert(count(0, 0, 1) == 'C' && !c.complete());
  for (unsigned i = 0; i < 10; ++i) count(i / 5 << 4 | i % 5, 1, 1000 * i);
  assert(c.complete());
  assert(!count(0x20, 1, 5) && !count(0x05, 1, 5) && !count(0x10, 3, 5) && c.count[1][0] == 5000);
  uint8_t clock[6]; driverelay::packClock(0x6B341256u, clock);
  assert(clock[0] == 0x6B && clock[3] == 0x56 && driverelay::crc8(clock, 5) == clock[5]);
  puts("PASS phone drive");
}
