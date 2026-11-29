#include "../src/WsTextInbox.h"
#include <cassert>
#include <string>

int main() {
  WsTextInbox inbox;
  const char *out = nullptr;
  std::string program(4483, 'x');
  auto put = [&](unsigned id, unsigned op, size_t offset, size_t frame, bool fin,
                 const char *data, size_t n) {
    return inbox.append(id, op, offset, frame, fin,
                        reinterpret_cast<const uint8_t *>(data), n, out);
  };
  assert(put(1,1,0,4483,true,program.data(),1460) == WsTextInbox::More);
  assert(put(2,1,0,1,false,"a",1) == WsTextInbox::More);
  assert(put(3,1,0,1,true,"b",1) == WsTextInbox::Busy);
  assert(put(2,0,0,1,true,"b",1) == WsTextInbox::Complete && std::string(out)=="ab");
  inbox.discard(2);
  assert(put(1,1,1460,4483,true,program.data()+1460,3023) == WsTextInbox::Complete);
  assert(std::string(out)==program);
  inbox.discard(1);
  assert(put(1,1,0,32769,true,"",0) == WsTextInbox::TooLarge);
  assert(put(1,0,0,0,true,"",0) == WsTextInbox::Invalid);
  assert(put(1,1,0,3,true,"a",1) == WsTextInbox::More);
  assert(put(1,1,2,3,true,"c",1) == WsTextInbox::Invalid);
  inbox.discard(1);
  assert(put(1,1,0,2,true,"{}",2) == WsTextInbox::Complete);
}
