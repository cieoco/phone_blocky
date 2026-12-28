#ifndef DRIVE_RELAY_H
#define DRIVE_RELAY_H
// 主控 → I2C 0x6E → 本板 → UART → AMB82 D22：把手把駕駛值轉給錄影程式。
// 六個 bytes 與主控 include/DriveReport.h 相同（序號、旗標、前進、橫移、轉向、CRC-8/ATM），
// 沒有主控時，由本板的手機開車頁（PhoneDrive.h）產生同樣的六個 bytes。
// 本板檢查 CRC 後原樣轉成 "@D" + 12 個十六進位字元 + LF，不改內容。
#include <stdint.h>
#include <string.h>

namespace driverelay {
constexpr uint8_t kCommand = 0x6E;
constexpr uint8_t kVersion = 1;
constexpr int kBytes = 6, kLine = 15;
constexpr uint32_t kExpiryMs = 50;   // 過時的駕駛值不補送，否則會配到錯的照片

inline uint8_t crc8(const uint8_t *bytes, int length) {
  uint8_t crc = 0;
  for (int i = 0; i < length; ++i) {
    crc ^= bytes[i];
    for (int bit = 0; bit < 8; ++bit) crc = uint8_t((crc << 1) ^ ((crc & 0x80) ? 7 : 0));
  }
  return crc;
}
inline bool valid(const uint8_t *packet, int length) {
  return length == 1 + kBytes && packet[0] == kCommand && crc8(packet + 1, kBytes - 1) == packet[kBytes];
}

inline void format(const uint8_t *bytes, char *out, char type = 'D') {
  static const char hex[] = "0123456789ABCDEF";
  out[0] = '@';
  out[1] = type;
  for (int i = 0; i < kBytes; ++i) {
    out[2 + 2 * i] = hex[bytes[i] >> 4];
    out[3 + 2 * i] = hex[bytes[i] & 15];
  }
  out[kLine - 1] = '\n';
}

// 本板的手機開車頁在 "@D" 前面多送一行，讓錄影程式記下原始操作："@W" + 12 個十六進位字元 + LF。
// 六個 bytes：左輪馬達、右輪馬達（int8，負號代表反向）、油門、方向（int8，±127，往前、往左為正）、
// 對應 "@D" 的序號、CRC-8/ATM。
inline void packDetail(int left, int right, int throttle, int steering, uint8_t sequence, uint8_t *out) {
  out[0] = uint8_t(int8_t(left));
  out[1] = uint8_t(int8_t(right));
  out[2] = uint8_t(int8_t(throttle));
  out[3] = uint8_t(int8_t(steering));
  out[4] = sequence;
  out[5] = crc8(out, kBytes - 1);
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

// 錄影程式每 250 ms 回報一次："@R" + 12 個十六進位字元 + LF。
// 六個 bytes：狀態（高 4 位卡片、低 4 位駕駛）、錯誤（高 4 位）與段號（12 位）、張數（16 位）、CRC-8/ATM。
struct RecorderStatus {
  uint8_t card = 0;    // 0 啟動中、1 可錄影或拔卡、2 錄影中、3 處理中、4 錯誤
  uint8_t drive = 0;   // 0 無訊號、1 未駕駛、2 橫移、3 太慢、4 正常
  uint8_t error = 0;   // 0 無、1 沒有卡、2 卡滿或被拔出、3 寫入失敗、4 需重新啟動
  uint16_t run = 0, photos = 0;
};
class RecorderParser {
public:
  bool push(uint8_t c, RecorderStatus &out) {
    if (c == '@') { used_ = 0; active_ = true; return false; }
    if (!active_) return false;
    if (c == '\n') { active_ = false; return used_ == kLine - 2 && decode(out); }
    if (used_ >= kLine - 2) { active_ = false; return false; }
    text_[used_++] = char(c);
    return false;
  }
private:
  char text_[kLine - 2];
  uint8_t used_ = 0;
  bool active_ = false;
  static int nibble(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }
  bool decode(RecorderStatus &out) const {
    if (text_[0] != 'R') return false;
    uint8_t b[kBytes];
    for (int i = 0; i < kBytes; ++i) {
      const int hi = nibble(text_[1 + 2 * i]), lo = nibble(text_[2 + 2 * i]);
      if (hi < 0 || lo < 0) return false;
      b[i] = uint8_t(hi << 4 | lo);
    }
    if (crc8(b, kBytes - 1) != b[kBytes - 1] || (b[0] >> 4) > 4 || (b[0] & 15) > 4) return false;
    out.card = b[0] >> 4; out.drive = b[0] & 15; out.error = b[1] >> 4;
    out.run = uint16_t((b[1] & 15) << 8 | b[2]); out.photos = uint16_t(b[3] << 8 | b[4]);
    return true;
  }
};
} // namespace driverelay
#endif
