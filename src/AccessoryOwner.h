#ifndef ACCESSORY_OWNER_H
#define ACCESSORY_OWNER_H

// 配件控制權：本板的 M1～M4、S1～S2 與對外功能，同一時間只聽一邊。
//
//   Local（預設）  本板自己的網頁（搖桿、硬體測試、單一馬達指令）直接操控；
//                  主控經 I2C 送來的配件指令一律忽略。
//   Host           主控的手機面板操控；本板網頁的「直接操控」暫停，
//                  Blockly 的編寫、存檔、執行、停止照常。
//
// 切換來源：主控 0x68（接手／交還）、本板網頁（交給主控／收回）。
// 主控沉默 3 秒自動收回，上課不會因為拔掉主控而卡住。
// 雙階段任務進行中一律主控控制，結束自動收回；本板網頁在任務中不能收回。
//
// 純 C++、不依賴 Arduino：韌體與主機端測試用同一份（tests/accessory_owner.cpp，tools/check_accessory_owner.sh）。
// 執行環境：owner_／request_／lastHost_ 會被 I2C callback、Web 任務與主迴圈同時存取，
// 一律 atomic；zeroOnLoss_、matchTook_ 只由主迴圈讀寫。

#include <atomic>
#include <stdint.h>

class AccessoryOwner {
public:
  enum Owner : uint8_t { Local = 0, Host = 1 };
  enum Request : uint8_t { None = 0, HostTake, HostRelease, LocalGive, LocalReclaim };
  enum Change : uint8_t { Same, BecameHost, BecameLocal };
  static constexpr uint32_t kHostSilenceMs = 3000;

  bool hostOwns() const { return owner_.load() == Host; }
  bool allowsOutput(bool stopCapable, bool zero) const {
    return hostOwns() || (stopCapable && zero);
  }
  uint8_t owner() const { return owner_.load(); }

  // I2C callback：任何一筆主控交易都算主控在線（主控每 500 ms 至少輪詢一次）。
  void noteHostTraffic(uint32_t now) {
    lastHost_.store(now);
    seen_.store(true);
  }
  bool hostPresent(uint32_t now) const {
    return seen_.load() && now - lastHost_.load() < kHostSilenceMs;
  }

  // I2C callback：主控的 0x68。
  void hostRequest(bool take) { request_.store(take ? HostTake : HostRelease); }

  // Web 任務：先驗證再排入，讓網頁立刻拿到能看懂的拒絕原因。
  const char *webRequest(bool toHost, uint32_t now, bool matchActive) {
    if (toHost && !hostPresent(now)) return "host_absent";
    if (!toHost && matchActive) return "match_active";
    request_.store(toHost ? LocalGive : LocalReclaim);
    return nullptr;
  }

  // 主迴圈每拍呼叫一次；回傳這一拍是否換了控制者，呼叫端依此停掉舊控制者的輸出。
  //
  // 雙階段任務期間一律由主控控制：主控在計時交接，任務本身就是「交給主控」。
  // 任務若是這裡自動接手的，結束時自動收回；任務前就已交給主控的則維持。
  // 這條也讓舊主控韌體（不會送 0x68）照樣能跑雙階段任務。
  Change service(uint32_t now, bool matchActive) {
    const uint8_t r = request_.exchange(None);
    if (matchActive) {
      if (hostOwns()) return Same;
      owner_.store(Host);
      matchTook_ = true;
      return BecameHost;
    }
    if (matchTook_) {
      matchTook_ = false;
      if (r != HostTake && hostOwns()) {
        owner_.store(Local);
        return BecameLocal;
      }
    }
    const bool present = hostPresent(now);
    const bool toHost = r == HostTake || (r == LocalGive && present);
    const bool toLocal = r == HostRelease || (r == LocalReclaim && !matchActive) ||
                         (hostOwns() && !present);
    if (toLocal && hostOwns()) {
      owner_.store(Local);
      return BecameLocal;
    }
    if (toHost && !hostOwns()) {
      owner_.store(Host);
      return BecameHost;
    }
    return Same;
  }

  // 主控寫值時一起標記「主控不在時要歸零」（面板的「停止時歸零」與按住型元件）。
  void markZeroOnLoss(uint8_t idx, bool on) {
    if (idx >= 16) return;
    const uint16_t bit = static_cast<uint16_t>(1u << idx);
    zeroOnLoss_ = on ? static_cast<uint16_t>(zeroOnLoss_ | bit)
                     : static_cast<uint16_t>(zeroOnLoss_ & ~bit);
  }
  uint16_t takeZeroOnLoss() {
    const uint16_t mask = zeroOnLoss_;
    zeroOnLoss_ = 0;
    return mask;
  }

private:
  std::atomic<uint8_t> owner_{Local};
  std::atomic<uint8_t> request_{None};
  std::atomic<uint32_t> lastHost_{0};
  std::atomic<bool> seen_{false};
  uint16_t zeroOnLoss_ = 0;
  bool matchTook_ = false; // 只由主迴圈讀寫
};

inline AccessoryOwner &accessoryOwner() {
  static AccessoryOwner instance;
  return instance;
}

#endif // ACCESSORY_OWNER_H
