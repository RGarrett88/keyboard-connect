#include "../firmware/keyboard_adapter/RememberedKeyboard.h"
#include <Adafruit_LittleFS.h>
#include <utility/bonding.h>
#include <assert.h>
#include <stdio.h>
#include <vector>

FakeBluefruit Bluefruit;
FakeFileSystem InternalFS;
static std::vector<ble_gap_id_key_t> bonds;

bool bond_load_keys(uint8_t role, ble_gap_addr_t *identity, bond_keys_t *keys) {
  assert(role == BLE_GAP_ROLE_CENTRAL);
  for (const auto &bond : bonds) {
    if (identity->addr_type == bond.id_addr_info.addr_type &&
        memcmp(identity->addr, bond.id_addr_info.addr, 6) == 0) {
      keys->peer_id = bond;
      return true;
    }
  }
  return false;
}

int main() {
  ble_gap_id_key_t first = {}, second = {};
  first.id_addr_info.addr_type = second.id_addr_info.addr_type = BLE_GAP_ADDR_TYPE_RANDOM_STATIC;
  first.id_addr_info.addr[0] = 10; first.id_info.irk[0] = 11;
  second.id_addr_info.addr[0] = 20; second.id_info.irk[0] = 21;
  bonds = {first, second};
  BLEConnection connection;
  connection.identity = first.id_addr_info;
  RememberedKeyboard chosen;
  assert(!chosen.load() && !chosen.hasPeer());
  assert(chosen.remember(connection));
  assert(chosen.matches(first.id_addr_info));
  assert(!chosen.matches(second.id_addr_info));
  unsigned writes = InternalFS.writes;
  assert(chosen.remember(connection) && InternalFS.writes == writes); // Avoid flash wear.

  RememberedKeyboard rebooted;
  assert(rebooted.load() && rebooted.matches(first.id_addr_info));
  ble_gap_addr_t rotating = {};
  rotating.addr_type = BLE_GAP_ADDR_TYPE_RANDOM_PRIVATE_RESOLVABLE;
  rotating.addr[0] = 11; rotating.addr[5] = 0x40;
  assert(rebooted.matches(rotating));
  rotating.addr[1] = 99;
  assert(rebooted.matches(rotating)); // Same bond, different advertising address.
  rotating.addr[0] = 21;
  assert(!rebooted.matches(rotating)); // Another bonded keyboard is not selected.
  unsigned calls = Bluefruit.Security.calls;
  rotating.addr_type = BLE_GAP_ADDR_TYPE_RANDOM_PRIVATE_NON_RESOLVABLE;
  assert(!rebooted.matches(rotating) && Bluefruit.Security.calls == calls);

  connection.identity = second.id_addr_info;
  InternalFS.short_write = true;
  assert(!chosen.remember(connection));
  RememberedKeyboard after_power_loss;
  assert(after_power_loss.load() && after_power_loss.matches(first.id_addr_info));
  InternalFS.short_write = false;
  InternalFS.fail_rename = true;
  assert(!chosen.remember(connection));
  assert(after_power_loss.load() && after_power_loss.matches(first.id_addr_info));
  InternalFS.fail_rename = false;
  assert(chosen.remember(connection));
  assert(after_power_loss.load() && after_power_loss.matches(second.id_addr_info));

  connection.is_secured = false;
  assert(!chosen.remember(connection));
  connection.is_secured = true;
  connection.is_bonded = false;
  assert(!chosen.remember(connection));
  connection.is_bonded = true;

  // Corrupt or truncated records never authorize an automatic connection.
  auto good_record = InternalFS.files["/keyboard-peer"];
  InternalFS.files["/keyboard-peer"][5] ^= 1;
  assert(!after_power_loss.load());
  InternalFS.files["/keyboard-peer"] = {1,2,3};
  assert(!after_power_loss.load());
  InternalFS.files["/keyboard-peer"] = good_record;
  bonds.clear();
  assert(!after_power_loss.load()); // A remembered identity needs its matching bond.
  bonds = {first, second};
  assert(after_power_loss.load());
  assert(chosen.forget() && !chosen.hasPeer());
  assert(!after_power_loss.load() && !after_power_loss.matches(second.id_addr_info));
  puts("PASS: persistence across reboot, identity selection, private-address matching, no repeated flash writes, interrupted writes, corrupt records, missing bonds, forget");
}
