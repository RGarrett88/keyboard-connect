#pragma once
#include <stddef.h>
#include <stdint.h>

// Version, transport (0 BLE / 1 Classic), BTstack address type, six address bytes.
// Classic ACL uses 0xfd, not one of the LE public/random address types.
inline bool validSavedKeyboard(const uint8_t *record, size_t length) {
  return record && length == 9 && record[0] == 1 &&
      ((record[1] == 0 && record[2] <= 1) || (record[1] == 1 && record[2] == 0xfd));
}
