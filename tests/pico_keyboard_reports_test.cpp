#include "KeyboardReports.h"
#include "SavedKeyboard.h"
#include <assert.h>
#include <stdio.h>

static const uint8_t boot_descriptor[] = {
  0x05,1,0x09,6,0xa1,1,
  0x05,7,0x19,0xe0,0x29,0xe7,0x15,0,0x25,1,0x75,1,0x95,8,0x81,2,
  0x75,8,0x95,1,0x81,1,
  0x19,0,0x29,0x65,0x15,0,0x25,0x65,0x75,8,0x95,6,0x81,0,0xc0
};

int main() {
  const uint8_t classic_identity[] = {1,1,0xfd,1,2,3,4,5,6};
  const uint8_t public_identity[] = {1,0,0,1,2,3,4,5,6};
  const uint8_t random_identity[] = {1,0,1,1,2,3,4,5,6};
  assert(validSavedKeyboard(classic_identity, 9));
  assert(validSavedKeyboard(public_identity, 9));
  assert(validSavedKeyboard(random_identity, 9));
  assert(!validSavedKeyboard(classic_identity, 8));
  uint8_t corrupt[9]; memcpy(corrupt, classic_identity, 9);
  corrupt[0] = 2; assert(!validSavedKeyboard(corrupt, 9));
  corrupt[0] = 1; corrupt[1] = 0; assert(!validSavedKeyboard(corrupt, 9));
  corrupt[1] = 2; assert(!validSavedKeyboard(corrupt, 9));
  KeyboardReports reports;
  uint8_t output[8] = {};
  assert(reports.configure(boot_descriptor, sizeof(boot_descriptor)));
  assert(reports.hasKeyboard() && !reports.usesIds());
  // HOGP events carry an ID byte even for unnumbered report 0.
  const uint8_t hogp[] = {0, 2,0,4,0,0,0,0,0};
  assert(reports.decodeHogp(hogp, sizeof(hogp), output));
  assert(output[0] == 2 && output[1] == 0 && output[2] == 4);
  // Classic carries the HIDP input header, then only IDs used by the map.
  const uint8_t hidp[] = {0xa1, 1,0,5,0,0,0,0,0};
  assert(reports.decodeHidp(hidp, sizeof(hidp), output));
  assert(output[0] == 1 && output[2] == 5);
  assert(!reports.decodeHidp(hogp, sizeof(hogp), output));
  assert(!reports.decodeHogp(hogp, sizeof(hogp) - 1, output));
  assert(!reports.decodeHidp(nullptr, 0, output));
  assert(output[0] == 1 && output[2] == 5); // Bad packets preserve held state.
  const uint8_t release[] = {0xa1,0,0,0,0,0,0,0,0};
  assert(reports.decodeHidp(release, sizeof(release), output));
  for (auto value : output) assert(!value);

  // Separate modifier and key reports must merge until each is released.
  const uint8_t split[] = {
    0x85,1,0x05,7,0x19,0xe0,0x29,0xe7,0x15,0,0x25,1,0x75,1,0x95,8,0x81,2,
    0x85,2,0x19,0,0x29,0x65,0x15,0,0x25,0x65,0x75,8,0x95,6,0x81,0
  };
  assert(reports.configure(split, sizeof(split)) && reports.usesIds());
  const uint8_t modifier[] = {0xa1,1,2};
  const uint8_t keys[] = {0xa1,2,4,5,0,0,0,0};
  assert(reports.decodeHidp(modifier, sizeof(modifier), output));
  assert(reports.decodeHidp(keys, sizeof(keys), output));
  assert(output[0] == 2 && output[2] == 4 && output[3] == 5);
  const uint8_t modifier_release[] = {1,0};
  assert(reports.decodeHogp(modifier_release, sizeof(modifier_release), output));
  assert(!output[0] && output[2] == 4 && output[3] == 5);
  const uint8_t key_release[] = {2,0,0,0,0,0,0};
  assert(reports.decodeHogp(key_release, sizeof(key_release), output));
  for (auto value : output) assert(!value);
  // A new connection clears all previously held reports.
  assert(reports.decodeHidp(keys, sizeof(keys), output));
  assert(reports.configure(split, sizeof(split)));
  assert(reports.decodeHogp(modifier_release, sizeof(modifier_release), output));
  for (auto value : output) assert(!value);
  const uint8_t invalid[] = {0x75};
  assert(!reports.configure(invalid, sizeof(invalid)));
  assert(!reports.hasKeyboard() && !reports.decodeHidp(keys, sizeof(keys), output));
  puts("PASS: Pico HOGP/HIDP framing, report IDs, split reports, releases, reconnect reset, malformed input");
}
