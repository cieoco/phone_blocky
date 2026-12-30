#ifndef PHONE_DRIVE_H
#define PHONE_DRIVE_H
// 手機開車頁（/drive）的核心：兩輪換算、逾時停車、錄影旗標、自動駕駛。
// 不碰 Arduino、網路或馬達，方便在電腦上測試（tests/phone_drive.cpp）。跨工作使用時由呼叫端加鎖。
//
// - 油門與方向為 -100..100；往前、往左為正。
// - 混合方式和 Donkey Car 的 TwoWheelSteeringThrottle 相同：外側輪 = 油門，內側輪依方向減速，
//   方向打滿時停住、不倒轉；油門為 0 時不會原地打轉。自動駕駛也用同一個 mix()。
// - 左右輪以馬達編號表示，負號代表反向，例如 -2 是反轉的 M2。
// - 逾時、停止或換人後，必須先收到一次「油門放開」才會再動，避免斷線恢復時突然起步。
// - 自動駕駛：相機只送方向，油門固定。手機要一直送「D,0,0」，斷線一樣在 kTimeoutMs 停車；
//   相機太久沒有新結果、回報錯誤、碰到搖桿或按停車，也都會停車，而且不會自己恢復。
#include <stdint.h>
#include <stdlib.h>
#include "DriveRelay.h"

namespace phonedrive {
constexpr uint32_t kTimeoutMs = 500;      // 這麼久沒收到手機命令就停車並停止錄影
constexpr uint32_t kFrameMs = 50;         // 駕駛值至少每 50 ms 送一次
constexpr uint32_t kChangeFrameMs = 20;   // 值有變化時可提早送
constexpr uint32_t kTailMs = 3000;        // 放手後再送一段時間的「未駕駛、未錄影」
constexpr uint32_t kRecordGraceMs = 1500; // 按下錄影後，相機更新狀態所需的時間

constexpr int kAutoMin = 20, kAutoMax = 100;    // 自動駕駛的油門範圍（%）
constexpr uint32_t kAutoLoadMs = 10000;   // 等相機讀完模型、送出第一個結果的時間
constexpr uint32_t kAutoResultMs = 400;   // 相機約每 100 ms 一個結果，這麼久沒有新的就停車
constexpr uint32_t kAutoGraceMs = 1000;   // 剛開始時，相機的回報可能還是上一次的錯誤

constexpr int kDefaultLeft = -3, kDefaultRight = -4;   // 左輪 M3 反向、右輪 M4 反向

enum class Notice : uint8_t { None, Lost, Halted, Blocked };
// 自動駕駛停下的原因。保留到下次開始或手動開車，手機才來得及顯示。
enum class AutoNotice : uint8_t { None, NoAnswer, NoResult, CameraError, Touched, Stopped };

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

// 同一支手機會開兩條連線，其中一條卡住時另一條照常。每個命令帶遞增的序號：
// 卡住的連線之後才送到的舊命令不能再生效，但「停」不管多晚到都要執行一次。
class Order {
  uint32_t last_ = 0, stop_ = 0;
public:
  bool newer(uint32_t sequence) {
    if (sequence <= last_) return false;
    last_ = sequence;
    return true;
  }
  bool stop(uint32_t sequence) {
    newer(sequence);
    if (sequence <= stop_) return false;   // 另一條連線已經送到
    stop_ = sequence;
    return true;
  }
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
    if (auto_) {                           // 手機只當心跳；碰到搖桿就停車，由人接手
      if (throttle || steering) stopAuto(AutoNotice::Touched);
      return nullptr;
    }
    if (throttle && armed_) autoNotice_ = AutoNotice::None;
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
    if (auto_) stopAuto(AutoNotice::Stopped);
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
    if (auto_) return "auto";
    if (!cameraReady) return "camera";
    if (!record_) recordAt_ = now;
    record_ = true;
    return nullptr;
  }
  // 開始自動駕駛。throttle 為 0 代表停止，任何人都可以停。
  const char *automatic(uint32_t client, int throttle, bool cameraReady, uint32_t now) {
    if (throttle <= 0) {
      if (auto_) stopAuto(AutoNotice::Stopped);
      return nullptr;
    }
    if (!owner_ || owner_ != client) return "busy";
    if (auto_) return nullptr;
    if (!cameraReady) return "camera";
    if (record_) return "recording";
    if (!armed_ || throttle_ || steering_) return "release";
    auto_ = true;
    autoLive_ = autoKnown_ = false;
    autoStart_ = now;
    autoNotice_ = AutoNotice::None;
    autoError_ = 0;
    autoThrottle_ = throttle < kAutoMin ? kAutoMin : clampTo(throttle, kAutoMax);
    return nullptr;
  }
  // 相機的最新回報，tick() 之前呼叫。只有序號改變才算新結果，相機卡住時重送舊值也會停車。
  void autoReport(const driverelay::AutoStatus &report, uint32_t now) {
    if (!auto_) return;
    if (report.state == 3 && int32_t(now - autoStart_) >= int32_t(kAutoGraceMs)) {
      autoError_ = report.error;
      stopAuto(AutoNotice::CameraError);
      return;
    }
    if (autoKnown_ && report.sequence != autoSequence_ && report.state == 2) {
      autoLive_ = true;
      autoAt_ = now;
      autoSteering_ = report.steering * 100 / 127;
    }
    autoKnown_ = true;
    autoSequence_ = report.sequence;
  }
  // 相機回報錯誤時取消錄影，修好後要重新按。
  void cameraError(uint32_t now) { if (record_ && now - recordAt_ >= kRecordGraceMs) record_ = false; }
  void halt() { if (owner_) { ++halts_; release(Notice::Halted, false); } }
  void disconnected(uint32_t client) { if (client && owner_ == client) release(Notice::Lost, true); }

  Output tick(uint32_t now, bool blocked) {
    blocked_ = blocked;
    if (owner_ && blocked) release(Notice::Blocked, true);
    // 命令可能在取得 now 之後才寫入，所以用有號數比較。
    if (owner_ && int32_t(now - lastAt_) >= int32_t(kTimeoutMs)) { ++losses_; release(Notice::Lost, true); }
    if (auto_) {
      if (!autoLive_ && int32_t(now - autoStart_) >= int32_t(kAutoLoadMs)) stopAuto(AutoNotice::NoAnswer);
      else if (autoLive_ && int32_t(now - autoAt_) >= int32_t(kAutoResultMs)) stopAuto(AutoNotice::NoResult);
      else if (autoLive_) { throttle_ = autoThrottle_; steering_ = autoSteering_; }
    }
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
    const bool changed = w.left != sent_.left || w.right != sent_.right || steering_ != sentSteering_ || active != sentActive_ || record_ != sentRecord_ || auto_ != sentAuto_;
    const uint32_t since = now - sentAt_;
    if (active && !sending_) sending_ = true;
    else if (since < (changed ? kChangeFrameMs : kFrameMs)) {
      // 還沒到下一次輸出；馬達和駕駛值一起更新，標籤才會等於實際輸出。
      return out;
    }
    if (!active && int32_t(now - tailUntil_) >= 0) { sending_ = false; return out; }
    sentAt_ = now; sent_ = w; sentSteering_ = steering_; sentActive_ = active; sentRecord_ = record_; sentAuto_ = auto_;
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
  uint16_t halts() const { return halts_; }     // 按停車或其他網頁要求停止的次數
  uint16_t losses() const { return losses_; }   // 開機後因為太久沒收到手機而停車的次數
  int autoState() const { return !auto_ ? 0 : autoLive_ ? 2 : 1; }   // 0 手動、1 等相機、2 自動駕駛中
  AutoNotice autoNotice() const { return autoNotice_; }
  uint8_t autoError() const { return autoError_; }
  int leftMotor() const { return left_; }
  int rightMotor() const { return right_; }
  Wheels wheels() const { return mix(throttle_, steering_); }

private:
  uint32_t owner_ = 0, lastAt_ = 0, sentAt_ = 0, tailUntil_ = 0, recordAt_ = 0;
  int throttle_ = 0, steering_ = 0, sentSteering_ = 0, left_ = kDefaultLeft, right_ = kDefaultRight;
  uint16_t losses_ = 0, halts_ = 0;
  int applied_[2] = {0, 0};
  Wheels sent_{0, 0};
  bool armed_ = false, record_ = false, blocked_ = false;
  bool sending_ = false, sentActive_ = false, sentRecord_ = false;
  bool auto_ = false, sentAuto_ = false, autoLive_ = false, autoKnown_ = false;
  uint32_t autoStart_ = 0, autoAt_ = 0;
  int autoThrottle_ = 0, autoSteering_ = 0;
  uint8_t autoSequence_ = 0, autoError_ = 0;
  AutoNotice autoNotice_ = AutoNotice::None;
  uint8_t sequence_ = 0;
  Notice notice_ = Notice::None;

  void stopAuto(AutoNotice why) {
    release(Notice::Halted, false);
    autoNotice_ = why;
  }
  void release(Notice why, bool drop) {
    throttle_ = steering_ = 0;
    armed_ = record_ = auto_ = false;
    notice_ = why;
    if (drop) owner_ = 0;
  }
  void pack(const Wheels &w, bool driving, uint8_t *out) {
    out[0] = driverelay::kCommand;
    out[1] = sequence_++;
    out[2] = (driving && !auto_ ? 1 : 0) | (record_ ? 2 : 0) | (auto_ ? 4 : 0);
    out[3] = uint8_t(int8_t((w.left + w.right) * 127 / 200));
    out[4] = 0;                            // 兩輪車不能橫移
    out[5] = uint8_t(int8_t((w.right - w.left) * 127 / 200));
    out[6] = driverelay::crc8(out + 1, driverelay::kBytes - 1);
  }
};
} // namespace phonedrive
#endif
