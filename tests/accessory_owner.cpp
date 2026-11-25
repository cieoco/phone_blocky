// 主機端測試：bash tools/check_accessory_owner.sh
#include <cstdint>
#include <cassert>
#include <cstdio>
#include <cstring>
#include "AccessoryOwner.h"
int main(){
  AccessoryOwner a;
  assert(!a.hostOwns());
  // host absent: web give refused
  assert(strcmp(a.webRequest(true,100,false),"host_absent")==0);
  a.noteHostTraffic(1000);
  assert(a.webRequest(true,1500,false)==nullptr);
  assert(a.service(1500,false)==AccessoryOwner::BecameHost);
  assert(a.hostOwns());
  // reclaim during match refused
  assert(strcmp(a.webRequest(false,1600,true),"match_active")==0);
  assert(a.service(1600,true)==AccessoryOwner::Same);
  // host silence -> auto local
  a.markZeroOnLoss(3,true);
  assert(a.service(4100,false)==AccessoryOwner::BecameLocal);
  assert(a.takeZeroOnLoss()==(1u<<3));
  assert(a.takeZeroOnLoss()==0);
  // host take via I2C
  a.noteHostTraffic(5000); a.hostRequest(true);
  assert(a.service(5001,false)==AccessoryOwner::BecameHost);
  a.noteHostTraffic(5500);
  assert(a.webRequest(false,5600,false)==nullptr);
  assert(a.service(5600,false)==AccessoryOwner::BecameLocal);
  a.hostRequest(true); a.noteHostTraffic(6000); a.service(6000,false);
  a.hostRequest(false);
  assert(a.service(6100,false)==AccessoryOwner::BecameLocal);
  // wraparound of millis
  AccessoryOwner b; b.noteHostTraffic(0xFFFFFF00u); b.hostRequest(true);
  assert(b.service(0xFFFFFF10u,false)==AccessoryOwner::BecameHost);
  assert(b.service(0x00000100u,false)==AccessoryOwner::Same);
  // match: auto host (old host firmware sends no 0x68), auto local afterwards
  AccessoryOwner m; m.noteHostTraffic(100);
  assert(m.service(100,true)==AccessoryOwner::BecameHost);
  m.hostRequest(false);
  assert(m.service(200,true)==AccessoryOwner::Same && m.hostOwns());
  assert(m.webRequest(false,200,true)!=nullptr);
  assert(m.service(300,false)==AccessoryOwner::BecameLocal);
  // host owned before match: stays host after
  m.noteHostTraffic(400); m.hostRequest(true); m.service(400,false);
  assert(m.service(500,true)==AccessoryOwner::Same);
  m.noteHostTraffic(600);
  assert(m.service(600,false)==AccessoryOwner::Same && m.hostOwns());
  assert(!a.hostOwns());
  assert(a.allowsOutput(true,true));    // Bench PWM or a marked motor stop.
  assert(!a.allowsOutput(true,false));
  assert(!a.allowsOutput(false,true));  // An angle of zero is still a servo motion.
  assert(m.allowsOutput(false,true));   // The actual owner may set that angle.
  puts("AccessoryOwner OK");
}
