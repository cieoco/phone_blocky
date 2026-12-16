#pragma once
#include "Amb82Input.h"
#include "Amb82UartFrame.h"
#include <driver/uart.h>

namespace amb82Direct {
static vision::Decoder decoder;
static bool ready;
static uint32_t lastPoll;
inline void begin() {
  if (!amb82Input::direct()) return;
  uart_config_t cfg{};
  cfg.baud_rate = 115200;
  cfg.data_bits = UART_DATA_8_BITS;
  cfg.parity = UART_PARITY_DISABLE;
  cfg.stop_bits = UART_STOP_BITS_1;
  cfg.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
  cfg.source_clk = UART_SCLK_APB;
  ready = uart_param_config(UART_NUM_1, &cfg) == ESP_OK &&
          uart_set_pin(UART_NUM_1, UART_PIN_NO_CHANGE, amb82Input::rxPin,
                       UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) == ESP_OK &&
          uart_driver_install(UART_NUM_1, 512, 0, 0, nullptr, 0) == ESP_OK;
  if (!ready) Serial.println("[AMB82] UART RX init failed");
}
template<class Processor>
void poll(Processor &processor, uint32_t now) {
  if (!ready) return;
  if (now - lastPoll >= 350) {
    uart_flush_input(UART_NUM_1);
    decoder = vision::Decoder{};
  }
  lastPoll = now;
  uint8_t bytes[256];
  const int count = uart_read_bytes(UART_NUM_1, bytes, sizeof bytes, 0);
  vision::Sample s;
  for (int i = 0; i < count; ++i) {
    if (!decoder.push(bytes[i], s)) continue;
    uint8_t frame[30];
    int size;
    if (s.objectMode || s.tagMode) {
      frame[0] = s.objectMode ? 0x6c : 0x6b;
      size = s.objectMode ? s.objects.length() : sizeof(s.tag.bytes);
      memcpy(frame + 1,s.objectMode ? s.objects.bytes : s.tag.bytes,size);
    } else {
      const uint16_t bearing = static_cast<uint16_t>(s.bearing10);
      frame[0] = 0x6a; frame[1] = s.found;
      frame[2] = bearing >> 8; frame[3] = bearing;
      frame[4] = s.distanceMm >> 8; frame[5] = s.distanceMm;
      size = 5;
    }
    processor.receiveVision(frame,size + 1,true);
  }
}
}
