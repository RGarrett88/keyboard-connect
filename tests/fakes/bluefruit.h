#pragma once
#include <stdint.h>
#include <string.h>

enum {
  BLE_GAP_ADDR_TYPE_PUBLIC = 0, BLE_GAP_ADDR_TYPE_RANDOM_STATIC = 1,
  BLE_GAP_ADDR_TYPE_RANDOM_PRIVATE_RESOLVABLE = 2,
  BLE_GAP_ADDR_TYPE_RANDOM_PRIVATE_NON_RESOLVABLE = 3,
  BLE_GAP_ROLE_CENTRAL = 2
};
struct ble_gap_addr_t { uint8_t addr_type; uint8_t addr[6]; };
struct ble_gap_irk_t { uint8_t irk[16]; };
struct ble_gap_id_key_t { ble_gap_irk_t id_info; ble_gap_addr_t id_addr_info; };
struct BLEConnection {
  ble_gap_addr_t identity = {};
  bool is_bonded = true, is_secured = true;
  bool bonded() const { return is_bonded; }
  bool secured() const { return is_secured; }
  ble_gap_addr_t getPeerAddr() const { return identity; }
};
struct FakeSecurity {
  unsigned calls = 0;
  bool resolveAddress(const ble_gap_addr_t *address, const ble_gap_irk_t *irk) {
    ++calls;
    // Test double only: a marker identifies which IRK the resolver accepts.
    return address->addr[0] == irk->irk[0];
  }
};
struct FakeBluefruit { FakeSecurity Security; };
extern FakeBluefruit Bluefruit;
