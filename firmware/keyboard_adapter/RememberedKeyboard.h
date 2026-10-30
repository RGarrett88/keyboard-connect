#pragma once

#include <bluefruit.h>

// Only the chosen identity is stored here. Bluefruit owns the pairing keys.
class RememberedKeyboard {
 public:
  bool load();
  bool remember(BLEConnection &connection);
  bool forget();
  bool hasPeer() const { return valid; }
  bool matches(const ble_gap_addr_t &address) const;

 private:
  ble_gap_id_key_t peer = {};
  bool valid = false;
};
