// 開車頁的連線層：兩條連線、逾時、關閉。用假的網路與馬達，真的 PhoneDriveSocket.h。
// 執行：bash tools/check_phone_drive_socket.sh
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <cstring>
#include <cstdint>
#include <cstdlib>
#include "PhoneDriveSocket.h"

uint32_t fakeNow = 1000;
uint32_t millis() { return fakeNow; }
FakeEsp ESP;
AsyncWebSocket *AsyncWebSocket::last = nullptr;

int main() {
  AsyncWebServer server; CommandProcessor proc; PhoneDriveSocket drive; drive.begin(server);
  AsyncWebSocket &ws = *AsyncWebSocket::last;
  AsyncWebSocketClient a(1), b(2), c(3), d(4);
  auto say = [&](AsyncWebSocketClient &w, const std::string &t) { ws.data(w, t); };
  auto run = [&](uint32_t ms) { for (uint32_t end = fakeNow + ms; fakeNow != end;) { fakeNow += 10; drive.service(proc, false); } };
  auto moving = [&] { return proc.motor[3] || proc.motor[4]; };
  ws.connect(a); ws.connect(b); say(a, "H,70001"); say(b, "H,70001");
  say(a, "D,0,0,1"); say(b, "D,60,0,2"); run(50); assert(moving());
  assert(a.out.find("\"mine\":true") != std::string::npos);

  // a 卡住：b 每 100 ms 一筆就能繼續開。
  int n = 2;
  for (int i = 0; i < 20; ++i) { say(b, "D,60,0," + std::to_string(++n)); run(100); assert(moving()); }
  // a 晚到的舊命令不影響方向，也不算心跳。
  say(a, "D,-60,0,3"); run(50); assert(proc.motor[3] == -60);
  for (int i = 0; i < 7; ++i) { say(a, "D,60,0,4"); run(100); }
  assert(!moving());                                  // 只有舊命令：0.5 秒停車

  // 停車先從 b 到：停下；a 晚到同一個停車與舊命令都不會讓車子再動。
  say(b, "D,0,0,100"); say(b, "D,60,0,101"); run(50); assert(moving());
  say(b, "E,102"); run(30); assert(!moving());
  say(a, "D,60,0,99"); say(a, "E,102"); say(a, "D,60,0,103"); run(50); assert(!moving());   // 還沒放開油門
  say(a, "D,0,0,104"); say(b, "D,60,0,105"); run(50); assert(moving());
  say(a, "D,60,0,110"); say(b, "E,107"); run(30); assert(!moving());                       // 晚到的停車仍然有效

  // 關掉一條不停車，兩條都關才立刻停。
  say(a, "D,0,0,120"); say(a, "D,60,0,121"); run(50); assert(moving());
  ws.disconnect(b); run(50); assert(moving()); ws.disconnect(a); run(30); assert(!moving());

  // 另一支手機不能搶；沒報編號就送命令會被關掉。
  ws.connect(a); say(a, "H,70001"); say(a, "D,0,0,200"); say(a, "D,60,0,201"); run(50); assert(moving());
  ws.connect(c); say(c, "H,70002"); say(c, "D,0,0,1"); say(c, "D,-60,0,2"); run(50); assert(proc.motor[3] == -60);
  assert(c.out.find("\"mine\":false") != std::string::npos);
  say(c, "E,3"); run(30); assert(!moving());          // 但任何人都能停車
  ws.connect(d); say(d, "D,0,0,1"); assert(d.closed);

  // 真的沒訊號：0.5 秒內停車。
  say(a, "D,0,0,210"); say(a, "D,60,0,211"); run(490); assert(moving()); run(40); assert(!moving());

  // 分得出手機從熱點還是基地台連進來
  assert(!drive.directPage(fakeNow)); run(3000); drive.networkStatus(-50, -40, 0x0104a8c0);
  say(a, "D,0,0,300"); assert(drive.routerDriver(fakeNow) && !drive.directPage(fakeNow));
  c.ip = 0x0204a8c0; say(c, "D,0,0,300"); assert(drive.directPage(fakeNow));
  assert(c.out.find("\"direct\":true") != std::string::npos && c.out.find("\"rssi\":-40") != std::string::npos);
  run(3000); assert(!drive.routerDriver(fakeNow) && !drive.directPage(fakeNow));

  // 不停重連也不會把位置用完。
  for (int i = 10; i < 200; ++i) {
    std::unique_ptr<AsyncWebSocketClient> w(new AsyncWebSocketClient(i)); fakeNow += 1000; ws.connect(*w);
    ws.data(*w, "H," + std::to_string(80000 + i)); assert(!w->closed);
    ws.data(*w, "D,0,0,1"); assert(!w->out.empty() && w->out.back() == '}' && w->out.size() < 700);
  }
  puts("PASS phone drive socket");
}
