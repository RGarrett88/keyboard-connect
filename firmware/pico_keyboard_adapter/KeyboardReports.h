#pragma once
#include "HidKeyboardParser.h"

// Keep each input report's state: a modifier-only report must not release keys
// held in another report. BTstack HOGP events always prepend a report ID (0 too).
class KeyboardReports {
 public:
  bool configure(const uint8_t *descriptor, size_t length) {
    memset(states, 0, sizeof(states));
    memset(used, 0, sizeof(used));
    return valid = descriptor && length && parser.parse(descriptor, length);
  }
  bool decode(uint8_t id, const uint8_t *data, size_t length,
              uint8_t output[8]) {
    if (!valid || !parser.hasKeyboardReport(id)) return false;
    size_t slot = 0;
    while (slot < 16 && used[slot] && ids[slot] != id) ++slot;
    if (slot == 16 || !parser.decode(id, data, length, states[slot])) return false;
    used[slot] = true;
    ids[slot] = id;
    KeyboardState merged = {};
    for (size_t i = 0; i < 16; ++i) if (used[i]) merged.merge(states[i]);
    output[1] = 0;
    merged.bootReport(output[0], output + 2);
    return true;
  }
  bool hasKeyboard() const {
    if (!valid) return false;
    for (unsigned id = 0; id < 256; ++id) if (parser.hasKeyboardReport(id)) return true;
    return false;
  }
  bool decodeHogp(const uint8_t *data, size_t length, uint8_t output[8]) {
    return data && length && decode(data[0], data + 1, length - 1, output);
  }
  bool decodeHidp(const uint8_t *data, size_t length, uint8_t output[8]) {
    if (!data || !length || *data++ != 0xa1) return false;
    --length;
    uint8_t id = 0;
    if (usesIds()) { if (!length) return false; id = *data++; --length; }
    return decode(id, data, length, output);
  }
  bool usesIds() const {
    // HID forbids mixing ID 0 and nonzero report IDs in a report descriptor.
    return valid && !parser.hasKeyboardReport(0);
  }
 private:
  HidKeyboardParser parser;
  KeyboardState states[16] = {};
  uint8_t ids[16] = {};
  bool used[16] = {}, valid = false;
};
