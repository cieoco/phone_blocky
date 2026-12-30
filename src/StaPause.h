#pragma once
#include <stdint.h>

// 手機從車子的熱點開啟開車頁時，暫停和基地台的連線：電台不必兩邊跑，也不會掃描或換頻道把手機踢掉。
// 熱點連續 30 秒沒有任何裝置才恢復，手機短暫斷線不會恢復。不碰 Arduino，測試在 tests/phone_drive.cpp。
class StaPause {
  bool paused_ = false;
  uint32_t clientAt_ = 0;
public:
  enum Change { None, Pause, Resume };
  static constexpr uint32_t kResumeMs = 30000;
  // directPage：有手機從熱點開著開車頁。routerDriver：正在開車的手機是從基地台連進來的，不能切斷它。
  Change update(uint32_t now, bool directPage, bool routerDriver, bool hotspotClients) {
    if (!paused_) {
      if (!directPage || routerDriver) return None;
      paused_ = true;
      clientAt_ = now;
      return Pause;
    }
    if (hotspotClients || directPage) clientAt_ = now;
    else if (now - clientAt_ >= kResumeMs) { paused_ = false; return Resume; }
    return None;
  }
  void clear() { paused_ = false; }
  bool paused() const { return paused_; }
};
