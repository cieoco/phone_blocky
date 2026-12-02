// g++ -Itests/module_address -Isrc tests/module_address/check.cpp -o
// /tmp/check-address
#include "ModuleAddress.h"
#include <cassert>
int openError = 0, readError = 0, writeError = 0, commitError = 0;
uint8_t flash = 0x36, buffer = 0;
int main() {
  openError = ESP_ERR_NVS_NOT_FOUND;
  assert(moduleAddress::stored() == 0x36);
  openError = 0;
  readError = ESP_ERR_NVS_NOT_FOUND;
  assert(moduleAddress::stored() == 0x36);
  readError = 0;
  moduleAddress::active() = moduleAddress::stored();
  assert(moduleAddress::save(0x37) && moduleAddress::stored() == 0x37 &&
         moduleAddress::active() == 0x36);
  assert(moduleAddress::save(0x3b));
  assert(!moduleAddress::save(0x35) && !moduleAddress::save(0x3c) &&
         flash == 0x3b);
  writeError = ERROR;
  assert(!moduleAddress::save(0x37) && flash == 0x3b);
  writeError = 0;
  commitError = ERROR;
  assert(!moduleAddress::save(0x37) && flash == 0x3b);
  commitError = 0;
  flash = 0x35;
  assert(moduleAddress::stored() == 0);
  readError = ERROR;
  assert(!moduleAddress::save(0x37) && moduleAddress::stored() == 0);
  readError = 0;
  assert(moduleAddress::save(0x38));
  moduleAddress::active() = moduleAddress::stored();
  assert(moduleAddress::active() == 0x38);
}
