#pragma once
#include <stdint.h>
#include <string.h>

// State for HID class control requests, independent of USB transport details.
class UsbKeyboardState {
 public:
  void sent(const void *report, uint32_t now) {
    memcpy(input, report, sizeof(input));
    input[1] = 0; // Reserved byte in the boot keyboard format.
    last_sent = now;
  }
  uint16_t getReport(uint8_t id, uint8_t type, uint8_t *buffer, uint16_t requested) const {
    if (id || !buffer || !requested) return 0;
    if (type == 1) { // HID input report.
      uint16_t length = requested < sizeof(input) ? requested : sizeof(input);
      memcpy(buffer, input, length);
      return length;
    }
    if (type == 2) { buffer[0] = leds; return 1; } // HID output report.
    return 0;
  }
  void setReport(uint8_t id, uint8_t type, const uint8_t *buffer, uint16_t length) {
    if (!id && type == 2 && buffer && length) leds = buffer[0];
  }
  void setIdle(uint8_t rate) { idle_ms = uint16_t(rate) * 4; }
  bool idleDue(uint32_t now) const { return idle_ms && uint32_t(now - last_sent) >= idle_ms; }
  void copyInput(void *report) const { memcpy(report, input, sizeof(input)); }

 private:
  uint8_t input[8] = {};
  uint8_t leds = 0;
  uint16_t idle_ms = 0;
  uint32_t last_sent = 0;
};
