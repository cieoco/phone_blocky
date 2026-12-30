#pragma once
struct CommandProcessor {
  int motor[5] = {0};
  const char *phoneDriveBlockedBy(bool) { return nullptr; }
  bool takePhoneDriveHalt() { return false; } bool takeOtherPageClosed() { return false; }
  void setPhoneDriving(bool) {} void i2cSetPwm(int m, int duty) { motor[m] = duty; }
};
