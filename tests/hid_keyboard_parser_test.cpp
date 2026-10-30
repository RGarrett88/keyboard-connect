#include "../firmware/keyboard_adapter/HidKeyboardParser.h"
#include <assert.h>
#include <stdio.h>

static const uint8_t standard[] = {
  0x05,0x01,0x09,0x06,0xa1,0x01,
  0x05,0x07,0x19,0xe0,0x29,0xe7,0x15,0x00,0x25,0x01,0x75,0x01,0x95,0x08,0x81,0x02,
  0x95,0x01,0x75,0x08,0x81,0x01,
  0x95,0x05,0x75,0x01,0x05,0x08,0x19,0x01,0x29,0x05,0x91,0x02,
  0x95,0x01,0x75,0x03,0x91,0x01,
  0x05,0x07,0x19,0x00,0x29,0x65,0x15,0x00,0x25,0x65,0x95,0x06,0x75,0x08,0x81,0x00,0xc0
};

int main() {
  HidKeyboardParser parser;
  KeyboardState state = {};
  assert(parser.parse(standard, sizeof(standard)));
  uint8_t keys[] = {0x22,0,4,5,0,0,0,0};
  assert(parser.decode(0, keys, sizeof(keys), state));
  assert(state.pressed(4) && state.pressed(5) && state.pressed(0xe1) && state.pressed(0xe5));
  uint8_t modifiers, usb_keys[6];
  state.bootReport(modifiers, usb_keys);
  assert(modifiers == 0x22 && usb_keys[0] == 4 && usb_keys[1] == 5 && usb_keys[2] == 0);
  assert(!parser.decode(0, keys, 7, state));
  assert(state.pressed(4)); // A short notification must not replace the current state.
  memset(keys, 0, sizeof(keys));
  assert(parser.decode(0, keys, sizeof(keys), state));
  state.bootReport(modifiers, usb_keys);
  assert(modifiers == 0 && usb_keys[0] == 0);

  // Report IDs come from HOGP metadata, not a prefix in the notification.
  uint8_t multi[sizeof(standard) + 20] = {0x85,1};
  memcpy(multi + 2, standard, sizeof(standard));
  const uint8_t consumer[] = {0x85,2,0x05,0x0c,0x09,0xe9,0x15,0,0x25,1,0x75,1,0x95,1,0x81,2};
  memcpy(multi + 2 + sizeof(standard), consumer, sizeof(consumer));
  assert(parser.parse(multi, 2 + sizeof(standard) + sizeof(consumer)));
  assert(parser.hasKeyboardReport(1) && !parser.hasKeyboardReport(2));
  keys[2] = 6;
  assert(parser.decode(1, keys, sizeof(keys), state) && state.pressed(6));
  assert(!parser.decode(2, keys, sizeof(keys), state));

  // A keyboard bitmap can begin at an unaligned bit offset.
  const uint8_t bitmap[] = {
    0x75,1,0x95,3,0x81,1,
    0x05,7,0x19,4,0x29,11,0x15,0,0x25,1,0x75,1,0x95,8,0x81,2
  };
  assert(parser.parse(bitmap, sizeof(bitmap)));
  uint8_t bits[] = {0x08,0x04}; // Usage 4 at bit 3, usage 11 at bit 10.
  assert(parser.decode(0, bits, sizeof(bits), state));
  assert(state.pressed(4) && state.pressed(11) && !state.pressed(5));

  // Inputs on other usage pages still consume bits; Output items do not.
  const uint8_t mixed[] = {
    0x05,1,0x09,0x30,0x75,8,0x95,2,0x81,2,
    0x05,7,0x19,4,0x29,5,0x15,0,0x25,1,0x75,1,0x95,2,0x81,2
  };
  assert(parser.parse(mixed, sizeof(mixed)));
  uint8_t mouse_and_keys[] = {0xff,0xff,2};
  assert(parser.decode(0, mouse_and_keys, sizeof(mouse_and_keys), state));
  assert(state.pressed(5) && !state.pressed(4));

  // Explicit variable usage lists and global Push/Pop.
  const uint8_t explicit_usages[] = {
    0x05,7,0x75,1,0x95,2,0xa4,0x05,0x0c,0xb4,
    0x09,4,0x09,7,0x81,2
  };
  assert(parser.parse(explicit_usages, sizeof(explicit_usages)));
  uint8_t both[] = {3};
  assert(parser.decode(0, both, 1, state));
  assert(state.pressed(4) && state.pressed(7));

  const uint8_t signed_array[] = {
    0x05,7,0x19,4,0x29,6,0x15,0xff,0x25,1,0x75,8,0x95,1,0x81,0
  };
  assert(parser.parse(signed_array, sizeof(signed_array)));
  uint8_t negative[] = {0xff};
  assert(parser.decode(0, negative, 1, state) && state.pressed(4));

  KeyboardState second = {};
  state.clear(); state.press(4); second.press(0xe0); second.press(7);
  state.merge(second); state.bootReport(modifiers, usb_keys);
  assert(modifiers == 1 && usb_keys[0] == 4 && usb_keys[1] == 7);
  for (uint16_t usage = 4; usage <= 10; ++usage) state.press(usage);
  state.bootReport(modifiers, usb_keys);
  for (int i = 0; i < 6; ++i) assert(usb_keys[i] == 1);

  const uint8_t truncated[] = {0x75};
  const uint8_t long_truncated[] = {0xfe,4,0};
  const uint8_t oversized[] = {0x05,7,0x19,0,0x29,0xff,0x75,32,0x96,0xff,0xff,0x81,0};
  assert(!parser.parse(truncated, sizeof(truncated)));
  assert(!parser.parse(long_truncated, sizeof(long_truncated)));
  assert(!parser.parse(oversized, sizeof(oversized)));
  puts("PASS: arrays, modifiers, releases, truncation, report IDs, bitmaps, usage pages, push/pop, signed values, merge, rollover, malformed maps");
}
