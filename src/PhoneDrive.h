#ifndef PHONE_DRIVE_H
#define PHONE_DRIVE_H
// 手機開車頁（/drive）的核心：兩輪換算、逾時停車、錄影旗標。
// 不碰 Arduino、網路或馬達，方便在電腦上測試（tests/phone_drive.cpp）。跨工作使用時由呼叫端加鎖。
//
// - 油門與方向為 -100..100；往前、往左為正。
// - 混合方式和 Donkey Car 的 TwoWheelSteeringThrottle 相同：外側輪 = 油門，內側輪依方向減速，
//   方向打滿時停住、不倒轉；油門為 0 時不會原地打轉。自動駕駛也要用同一個 mix()。
// - 左右輪以馬達編號表示，負號代表反向，例如 -2 是反轉的 M2。
// - 逾時、停止或換人後，必須先收到一次「油門放開」才會再動，避免斷線恢復時突然起步。
#include <stdint.h>
#include <stdlib.h>
#include "DriveRelay.h"

namespace phonedrive {
constexpr uint32_t kTimeoutMs = 500;      // 這麼久沒收到手機命令就停車並停止錄影
constexpr uint32_t kFrameMs = 50;         // 駕駛值至少每 50 ms 送一次
constexpr uint32_t kChangeFrameMs = 20;   // 值有變化時可提早送
constexpr uint32_t kTailMs = 3000;        // 放手後再送一段時間的「未駕駛、未錄影」
constexpr uint32_t kRecordGraceMs = 1500; // 按下錄影後，相機更新狀態所需的時間

constexpr int kDefaultLeft = -3, kDefaultRight = -4;   // 左輪 M3 反向、右輪 M4 反向

enum class Notice : uint8_t { None, Lost, Halted, Blocked };

struct Wheels { int left, right; };        // 馬達輸出 -100..100（尚未套用反向）

inline int clampTo(int value, int limit) { return value > limit ? limit : value < -limit ? -limit : value; }
inline Wheels mix(int throttle, int steering) {
  throttle = clampTo(throttle, 100);
  steering = clampTo(steering, 100);
  const int inner = throttle * (100 - abs(steering)) / 100;
  return steering > 0 ? Wheels{inner, throttle} : Wheels{throttle, inner};
}
inline bool validMotors(int left, int right) {
  return abs(left) >= 1 && abs(left) <= 4 && abs(right) >= 1 && abs(right) <= 4 && abs(left) != abs(right);
}

struct Output {
  int stop[2] = {0, 0};                    // 要停下的馬達編號，0 = 無
  int motor[2] = {0, 0}, duty[2] = {0, 0}; // 要寫入的馬達編號與輸出，0 = 無
  bool send = false;
  uint8_t packet[1 + driverelay::kBytes] = {0};   // 車子的動作（@D）
  uint8_t detail[driverelay::kBytes] = {0};       // 油門、方向、輪子設定（@W）
};

class Controller {
public:
  // 回傳 nullptr 代表接受。
  const char *drive(uint32_t client, int throttle, int steering, uint32_t now) {
    if (!client) return "client";
    if (blocked_) return "blocked";
    if (owner_ && owner_ != client) return "busy";
    if (!owner_) { owner_ = client; armed_ = false; }
    lastAt_ = now;
    if (!throttle) { armed_ = true; notice_ = Notice::None; }
    throttle_ = armed_ ? clampTo(throttle, 100) : 0;
    steering_ = armed_ ? clampTo(steering, 100) : 0;
    return nullptr;
  }
  // 換馬達設定時先停車，之後要重新放開油門。client 為 0 代表開機載入。
  const char *configure(uint32_t client, int left, int right, bool apply = true) {
    if (!validMotors(left, right)) return "motors";
    if (client && owner_ != client) return "busy";
    if (!apply || (left == left_ && right == right_)) return nullptr;
    left_ = left; right_ = right;
    throttle_ = steering_ = 0;
    armed_ = false;
    return nullptr;
  }
  const char *record(uint32_t client, bool on, bool cameraReady, uint32_t now) {
    if (!on) {                             // 停止錄影任何人都可以按
      record_ = false;
      return nullptr;
    }
    if (!owner_ || owner_ != client) return "busy";
    if (!cameraReady) return "camera";
    if (!record_) recordAt_ = now;
    record_ = true;
    return nullptr;
  }
  // 相機回報錯誤時取消錄影，修好後要重新按。
  void cameraError(uint32_t now) { if (record_ && now - recordAt_ >= kRecordGraceMs) record_ = false; }
  void halt() { if (owner_) release(Notice::Halted, false); }
  void disconnected(uint32_t client) { if (client && owner_ == client) release(Notice::Lost, true); }

  Output tick(uint32_t now, bool blocked) {
    blocked_ = blocked;
    if (owner_ && blocked) release(Notice::Blocked, true);
    // 命令可能在取得 now 之後才寫入，所以用有號數比較。
    if (owner_ && int32_t(now - lastAt_) >= int32_t(kTimeoutMs)) release(Notice::Lost, true);
    Output out;
    const Wheels w = mix(throttle_, steering_);
    const bool active = owner_ != 0;
    const int next[2] = {active ? abs(left_) : 0, active ? abs(right_) : 0};
    for (int i = 0; i < 2; ++i) {
      const int old = applied_[i];
      if (old && (!active || (old != next[0] && old != next[1]))) out.stop[i] = old;
      applied_[i] = next[i];
    }
    if (active) tailUntil_ = now + kTailMs;
    else if (!sending_) return out;
    const bool changed = w.left != sent_.left || w.right != sent_.right || steering_ != sentSteering_ || active != sentActive_ || record_ != sentRecord_;
    const uint32_t since = now - sentAt_;
    if (active && !sending_) sending_ = true;
    else if (since < (changed ? kChangeFrameMs : kFrameMs)) {
      // 還沒到下一次輸出；馬達和駕駛值一起更新，標籤才會等於實際輸出。
      return out;
    }
    if (!active && int32_t(now - tailUntil_) >= 0) { sending_ = false; return out; }
    sentAt_ = now; sent_ = w; sentSteering_ = steering_; sentActive_ = active; sentRecord_ = record_;
    if (active) {
      out.motor[0] = next[0]; out.duty[0] = left_ < 0 ? -w.left : w.left;
      out.motor[1] = next[1]; out.duty[1] = right_ < 0 ? -w.right : w.right;
    }
    driverelay::packDetail(left_, right_, throttle_ * 127 / 100, steering_ * 127 / 100, sequence_, out.detail);
    pack(w, active && armed_, out.packet);
    out.send = true;
    return out;
  }

  uint32_t owner() const { return owner_; }
  bool recording() const { return record_; }
  bool armed() const { return armed_; }
  Notice notice() const { return notice_; }
  int leftMotor() const { return left_; }
  int rightMotor() const { return right_; }
  Wheels wheels() const { return mix(throttle_, steering_); }

private:
  uint32_t owner_ = 0, lastAt_ = 0, sentAt_ = 0, tailUntil_ = 0, recordAt_ = 0;
  int throttle_ = 0, steering_ = 0, sentSteering_ = 0, left_ = kDefaultLeft, right_ = kDefaultRight;
  int applied_[2] = {0, 0};
  Wheels sent_{0, 0};
  bool armed_ = false, record_ = false, blocked_ = false;
  bool sending_ = false, sentActive_ = false, sentRecord_ = false;
  uint8_t sequence_ = 0;
  Notice notice_ = Notice::None;

  void release(Notice why, bool drop) {
    throttle_ = steering_ = 0;
    armed_ = record_ = false;
    notice_ = why;
    if (drop) owner_ = 0;
  }
  void pack(const Wheels &w, bool driving, uint8_t *out) {
    out[0] = driverelay::kCommand;
    out[1] = sequence_++;
    out[2] = (driving ? 1 : 0) | (record_ ? 2 : 0);
    out[3] = uint8_t(int8_t((w.left + w.right) * 127 / 200));
    out[4] = 0;                            // 兩輪車不能橫移
    out[5] = uint8_t(int8_t((w.right - w.left) * 127 / 200));
    out[6] = driverelay::crc8(out + 1, driverelay::kBytes - 1);
  }
};
} // namespace phonedrive
#endif
