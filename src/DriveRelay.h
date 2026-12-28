#ifndef DRIVE_RELAY_H
#define DRIVE_RELAY_H
// 主控 → I2C 0x6E → 本板 → UART → AMB82 D22：把手把駕駛值轉給錄影程式。
// 六個 bytes 與主控 include/DriveReport.h 相同（序號、旗標、前進、橫移、轉向、CRC-8/ATM），
// 本板檢查 CRC 後原樣轉成 "@D" + 12 個十六進位字元 + LF，不改內容。
#include <stdint.h>
#include <string.h>

namespace driverelay {
constexpr uint8_t kCommand = 0x6E;
constexpr uint8_t kVersion = 1;
constexpr int kBytes = 6, kLine = 15;
constexpr uint32_t kExpiryMs = 50;   // 過時的駕駛值不補送，否則會配到錯的照片

inline bool valid(const uint8_t *packet, int length) {
  if (length != 1 + kBytes || packet[0] != kCommand) return false;
  uint8_t crc = 0;
  for (int i = 1; i < kBytes; ++i) {
    crc ^= packet[i];
    for (int bit = 0; bit < 8; ++bit) crc = uint8_t((crc << 1) ^ ((crc & 0x80) ? 7 : 0));
  }
  return crc == packet[kBytes];
}

inline void format(const uint8_t *bytes, char *out) {
  static const char hex[] = "0123456789ABCDEF";
  out[0] = '@';
  out[1] = 'D';
  for (int i = 0; i < kBytes; ++i) {
    out[2 + 2 * i] = hex[bytes[i] >> 4];
    out[3 + 2 * i] = hex[bytes[i] & 15];
  }
  out[kLine - 1] = '\n';
}

// 只留最新一筆。跨工作使用時由呼叫端加鎖。
class Slot {
public:
  void offer(const uint8_t *bytes, uint32_t now) {
    memcpy(bytes_, bytes, kBytes);
    at_ = now;
    pending_ = true;
  }
  bool take(uint8_t *bytes, uint32_t now) {
    if (!pending_) return false;
    pending_ = false;
    if (now - at_ >= kExpiryMs) return false;
    memcpy(bytes, bytes_, kBytes);
    return true;
  }
private:
  uint8_t bytes_[kBytes] = {0};
  uint32_t at_ = 0;
  bool pending_ = false;
};
} // namespace driverelay
#endif
