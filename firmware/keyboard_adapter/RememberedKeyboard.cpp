#include "RememberedKeyboard.h"
#include <Adafruit_LittleFS.h>
#include <InternalFileSystem.h>
#include <utility/bonding.h>

using namespace Adafruit_LittleFS_Namespace;

namespace {
const char *const kPath = "/keyboard-peer";
const char *const kTemporaryPath = "/keyboard-peer.tmp";

bool sameIdentity(const ble_gap_addr_t &a, const ble_gap_addr_t &b) {
  return a.addr_type == b.addr_type && memcmp(a.addr, b.addr, 6) == 0;
}
uint8_t checksum(const uint8_t *record) {
  uint8_t value = 0;
  for (uint8_t i = 0; i < 11; ++i) value ^= record[i];
  return value;
}
}

bool RememberedKeyboard::load() {
  valid = false;
  File file(InternalFS);
  if (!file.open(kPath, FILE_O_READ)) return false;
  uint8_t record[12];
  bool complete = file.size() == sizeof(record) && file.read(record, sizeof(record)) == int(sizeof(record));
  file.close();
  if (!complete || record[0] != 'X' || record[1] != 'K' || record[2] != 'B' ||
      record[3] != 1 || record[4] > BLE_GAP_ADDR_TYPE_RANDOM_STATIC ||
      record[11] != checksum(record)) return false;
  ble_gap_addr_t identity = {};
  identity.addr_type = record[4];
  memcpy(identity.addr, record + 5, 6);
  bond_keys_t keys = {};
  if (!bond_load_keys(BLE_GAP_ROLE_CENTRAL, &identity, &keys) ||
      !sameIdentity(identity, keys.peer_id.id_addr_info)) return false;
  peer = keys.peer_id;
  valid = true;
  return true;
}

bool RememberedKeyboard::remember(BLEConnection &connection) {
  if (!connection.bonded() || !connection.secured()) return false;
  ble_gap_addr_t identity = connection.getPeerAddr();
  bond_keys_t keys = {};
  if (!bond_load_keys(BLE_GAP_ROLE_CENTRAL, &identity, &keys)) return false;
  if (valid && sameIdentity(peer.id_addr_info, keys.peer_id.id_addr_info)) {
    peer = keys.peer_id; // Refresh the IRK if the same keyboard was paired again.
    return true;
  }
  uint8_t record[12] = {'X', 'K', 'B', 1, keys.peer_id.id_addr_info.addr_type};
  memcpy(record + 5, keys.peer_id.id_addr_info.addr, 6);
  record[11] = checksum(record);
  File file(InternalFS);
  if (!file.open(kTemporaryPath, FILE_O_WRITE)) return false;
  bool written = file.truncate(0) && file.seek(0) && file.write(record, sizeof(record)) == sizeof(record);
  file.flush();
  file.close();
  // LittleFS rename replaces the old record atomically, preserving it if a
  // power interruption happens while the temporary file is being written.
  if (!written || !InternalFS.rename(kTemporaryPath, kPath)) return false;
  peer = keys.peer_id;
  valid = true;
  return true;
}

bool RememberedKeyboard::forget() {
  valid = false;
  memset(&peer, 0, sizeof(peer));
  bool removed = !InternalFS.exists(kPath) || InternalFS.remove(kPath);
  if (InternalFS.exists(kTemporaryPath)) InternalFS.remove(kTemporaryPath);
  return removed;
}

bool RememberedKeyboard::matches(const ble_gap_addr_t &address) const {
  if (!valid) return false;
  if (sameIdentity(address, peer.id_addr_info)) return true;
  return address.addr_type == BLE_GAP_ADDR_TYPE_RANDOM_PRIVATE_RESOLVABLE &&
      Bluefruit.Security.resolveAddress(&address, &peer.id_info);
}
