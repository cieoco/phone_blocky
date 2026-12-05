#pragma once
#include <stdint.h>
#include <string.h>

// 0x77 over the kit's CRC-framed I2C, or CRC-framed ASCII hex over UART.
// Credentials exist only during this boot. A partial transfer cannot change Wi-Fi.
namespace kitnet {
constexpr uint8_t command = 0x77, signature = 0xd4;
enum Mode : uint8_t { Off, Station, Hotspot };
enum State : uint8_t { Down, Joining, Connected, Advertising, Error };
struct Config {
  uint8_t mode = Off;
  char ssid[33]{};
  char pass[65]{};
};
struct Status {
  uint8_t magic = signature, state = Down, tokenHi = 0, tokenLo = 0;
  uint8_t ip[4]{};
  uint16_t token() const { return (uint16_t(tokenHi) << 8) | tokenLo; }
};
static_assert(sizeof(Status) == 8, "wire format");

inline uint16_t checksum(const uint8_t *p, unsigned n) {
  uint16_t crc = 0xffff;
  while (n--) {
    crc ^= uint16_t(*p++) << 8;
    for (unsigned i = 0; i < 8; ++i)
      crc = (crc & 0x8000) ? (crc << 1) ^ 0x1021 : crc << 1;
  }
  return crc ? crc : 1;
}
inline unsigned encode(const Config &c, uint8_t *out) {
  unsigned s = strlen(c.ssid), p = strlen(c.pass);
  out[0] = c.mode; out[1] = s; out[2] = p;
  memcpy(out + 3, c.ssid, s); memcpy(out + 3 + s, c.pass, p);
  return 3 + s + p;
}
class Receiver {
  uint8_t bytes[99]{};
  unsigned used = 0;
public:
  // [command,1,offset,bytes...] followed by [command,2,CRC16 hi,lo].
  bool receive(const uint8_t *p, unsigned n, Config &c, uint16_t &token) {
    if (n < 4 || p[0] != command) return false;
    if (p[1] == 1) {
      if (p[2] == 0) used = 0;
      if (p[2] != used || n-3 > sizeof(bytes)-used) { used = 0; return false; }
      memcpy(bytes+used, p+3, n-3); used += n-3;
      return false;
    }
    if (p[1] != 2 || n != 4 || used < 3) return false;
    unsigned size = used; used = 0;
    uint16_t id = (uint16_t(p[2])<<8) | p[3];
    unsigned s = bytes[1], pass = bytes[2];
    if (checksum(bytes,size) != id || s > 32 || pass > 64 || size != 3+s+pass ||
        bytes[0] > Hotspot || (bytes[0] == Station ? !s : (s || pass)) ||
        memchr(bytes+3, 0, s+pass)) return false;
    c = Config{}; c.mode = bytes[0];
    memcpy(c.ssid, bytes+3, s); memcpy(c.pass, bytes+3+s, pass);
    token = id;
    memset(bytes,0,sizeof bytes);
    return true;
  }
};
}
