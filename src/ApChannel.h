#pragma once
#include <stdint.h>

// 車子熱點的頻道選擇。只用 1、6、11，彼此不重疊。不碰 Arduino，測試在 tests/phone_drive.cpp。
namespace apchannel {
constexpr uint8_t kChoices[3] = {1, 6, 11};

inline bool valid(int channel) { return channel == 0 || channel == 1 || channel == 6 || channel == 11; }   // 0 = 自動

// 累加掃描到的熱點對三個頻道的干擾。
class Survey {
  float load_[3] = {0, 0, 0};
public:
  void add(int channel, int rssi) {
    float power = 1;                       // -95 dBm 以下當成一樣弱，每強 10 dB 加倍
    for (int level = rssi; level > -95; level -= 10) power *= 2;
    for (int i = 0; i < 3; ++i) {
      const int apart = channel > kChoices[i] ? channel - kChoices[i] : kChoices[i] - channel;
      if (apart < 5) load_[i] += power * (5 - apart) / 5;
    }
  }
  // 很多台車同時開機時掃不到彼此，所以差不多空的頻道用板子編號分散。
  uint8_t pick(uint8_t id) const {
    float best = load_[0];
    for (float v : load_) if (v < best) best = v;
    for (int n = 0; n < 3; ++n) {
      const int i = (id + n) % 3;
      if (load_[i] <= best * 1.25f + 4) return kChoices[i];
    }
    return kChoices[0];
  }
};
}
