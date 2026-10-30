#pragma once
#include <bluefruit.h>
struct bond_keys_t { ble_gap_id_key_t peer_id; };
bool bond_load_keys(uint8_t role, ble_gap_addr_t *identity, bond_keys_t *keys);
