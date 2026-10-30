#include "../firmware/keyboard_adapter/UsbKeyboardState.h"
#include <assert.h>
#include <stdio.h>

int main() {
  UsbKeyboardState state;
  uint8_t buffer[16];
  memset(buffer, 0xff, sizeof(buffer));
  assert(state.getReport(0, 1, buffer, sizeof(buffer)) == 8);
  for (unsigned i = 0; i < 8; ++i) assert(buffer[i] == 0);
  assert(buffer[8] == 0xff); // Do not overwrite beyond the eight-byte report.
  uint8_t input[] = {2,0xff,4,5,0,0,0,0};
  state.sent(input, 100);
  assert(state.getReport(0, 1, buffer, 8) == 8);
  assert(buffer[0] == 2 && buffer[1] == 0 && buffer[2] == 4 && buffer[3] == 5);
  assert(state.getReport(0, 1, buffer, 3) == 3);
  assert(state.getReport(1, 1, buffer, 8) == 0); // No numbered reports in boot format.
  assert(state.getReport(0, 3, buffer, 8) == 0); // No feature reports.
  assert(state.getReport(0, 1, buffer, 0) == 0);
  assert(state.getReport(0, 1, nullptr, 8) == 0);

  // TMK's host writes keyboard LEDs during initialization and during use.
  uint8_t leds = 2;
  state.setReport(0, 2, &leds, 1);
  assert(state.getReport(0, 2, buffer, 8) == 1 && buffer[0] == 2);
  leds = 7;
  state.setReport(1, 2, &leds, 1);
  state.setReport(0, 1, &leds, 1);
  state.setReport(0, 2, &leds, 0);
  assert(state.getReport(0, 2, buffer, 1) == 1 && buffer[0] == 2);

  // SET_IDLE uses four-millisecond units; zero disables periodic duplicates.
  assert(!state.idleDue(10000));
  state.setIdle(5);
  assert(!state.idleDue(119) && state.idleDue(120));
  state.sent(input, 120);
  assert(!state.idleDue(139) && state.idleDue(140));
  state.setIdle(255);
  assert(!state.idleDue(1139) && state.idleDue(1140));
  state.setIdle(5);
  state.sent(input, 0xfffffff0u);
  assert(!state.idleDue(3) && state.idleDue(4)); // Timer rollover.
  state.setIdle(0);
  assert(!state.idleDue(10000));
  memset(input, 0, sizeof(input));
  state.sent(input, 0);
  state.copyInput(buffer);
  for (unsigned i = 0; i < 8; ++i) assert(buffer[i] == 0);
  puts("PASS: GET_REPORT, boot report length, reserved byte, report IDs, LED writes, SET_IDLE timing, timer rollover, key release");
}
