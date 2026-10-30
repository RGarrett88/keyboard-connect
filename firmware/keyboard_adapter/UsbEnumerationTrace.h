#pragma once
#include <stdint.h>

// Highest standard control-transfer stage handled since power-up. Retained
// across USB bus resets so a failing host's retry loop still yields a clue.
class UsbEnumerationTrace {
 public:
  void controlComplete(uint8_t request_type, uint8_t request, uint16_t value) {
    if (request_type & 0x60) return; // Only standard requests.
    uint8_t reached = 0;
    if (request == 6 && (request_type & 0x80)) {
      if ((value >> 8) == 1) reached = 1;      // Device descriptor.
      else if ((value >> 8) == 2) reached = 3; // Configuration descriptor.
    } else if (request == 5) reached = 2;       // SET_ADDRESS.
    else if (request == 9 && value) reached = 4; // SET_CONFIGURATION.
    if (reached > highest_stage) highest_stage = reached;
  }
  void addressAssigned() { if (highest_stage < 2) highest_stage = 2; }
  uint8_t stage() const { return highest_stage; }
  uint8_t redPulseCount() const { return highest_stage + 1; }

 private:
  uint8_t highest_stage = 0;
};
