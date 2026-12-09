#pragma once
#include <Wire.h>
#include "config.h"

// jsonTask owns this bus. Drivers never end/reinitialize Wire independently.
class PeripheralI2cBus {
  TwoWire &wire_;
  const int sda_, scl_;
  bool started_ = false;
public:
  PeripheralI2cBus(TwoWire &wire = Wire, int sda = I2C_SLAVE_SDA_PIN, int scl = I2C_SLAVE_SCL_PIN)
      : wire_(wire), sda_(sda), scl_(scl) {}
  TwoWire &wire() { return wire_; }
  bool ensure() {
    if (started_) return true;
    if (!wire_.begin(sda_, scl_, 100000)) return false;
    wire_.setTimeOut(20);
    started_ = true;
    return true;
  }
  void end() {
    if (started_) wire_.end();
    started_ = false;
  }
};
