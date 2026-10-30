#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

// HID report IDs are supplied by the BLE Report Reference descriptor; HOGP
// report values do not contain the report-ID byte used on USB.
struct KeyboardState {
  uint8_t keys[32];
  void clear() { memset(keys, 0, sizeof(keys)); }
  void press(uint16_t usage) {
    if (usage && usage < 256) keys[usage / 8] |= uint8_t(1u << (usage % 8));
  }
  bool pressed(uint16_t usage) const {
    return usage < 256 && (keys[usage / 8] & uint8_t(1u << (usage % 8)));
  }
  void merge(const KeyboardState &other) {
    for (size_t i = 0; i < sizeof(keys); ++i) keys[i] |= other.keys[i];
  }
  void bootReport(uint8_t &modifiers, uint8_t keycodes[6]) const {
    modifiers = 0;
    memset(keycodes, 0, 6);
    for (uint16_t i = 0; i < 8; ++i) if (pressed(0xe0 + i)) modifiers |= 1u << i;
    uint8_t count = 0;
    for (uint16_t usage = 1; usage < 0xe0; ++usage) {
      if (!pressed(usage)) continue;
      if (usage <= 3 || count == 6) {
        memset(keycodes, 1, 6); // USB ErrorRollOver, rather than silently losing keys.
        return;
      }
      keycodes[count++] = uint8_t(usage);
    }
  }
};

class HidKeyboardParser {
 public:
  bool parse(const uint8_t *descriptor, size_t length);
  bool hasKeyboardReport(uint8_t id) const;
  bool decode(uint8_t id, const uint8_t *data, size_t length, KeyboardState &state) const;

 private:
  struct Layout { uint8_t id; uint16_t bits; bool keyboard; };
  struct Field {
    uint16_t offset, count, usage_min, usage_max;
    int32_t logical_min;
    uint8_t id, size;
    bool variable;
  };
  Layout layouts[16];
  Field fields[256];
  uint16_t field_count = 0;
  uint8_t layout_count = 0;
};
