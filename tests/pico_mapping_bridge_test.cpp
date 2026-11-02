#include "KeyboardMapping.h"
#include "UsbKeyboard.h"
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string>
#include <vector>

uint32_t test_now = 100;
unsigned resets = 0, ticks = 0, inputs = 0, releases = 0, mouse_releases = 0;
std::vector<std::string> events;
std::string message;
extern "C" void kanata_reset() { ++resets; events.push_back("reset"); }
extern "C" void kanata_tick() { ++ticks; events.push_back("tick"); }
extern "C" void kanata_input(const uint8_t *) { ++inputs; events.push_back("input"); }
void usb_report(const uint8_t *) {}
void usb_release() { ++releases; }
void usb_mouse_report(uint8_t, int16_t, int16_t, int8_t, int8_t) {}
void usb_mouse_release() { ++mouse_releases; }
void usb_task() {}
void usb_message(const char *format, ...) {
  char text[256]; va_list args; va_start(args, format);
  vsnprintf(text, sizeof(text), format, args); va_end(args); message = text;
}
void watchdog_reboot(uint32_t, uint32_t, uint32_t) { assert(false); }

int main() {
  mapping_init();
  assert(resets == 1 && ticks == 0);
  const uint8_t report[8] = {0, 0, 4};
  test_now += 5;
  mapping_input(report);
  assert(ticks == 5 && inputs == 1 && events.back() == "input");
  mapping_task(); assert(ticks == 5); // do not tick twice within a millisecond
  ++test_now; mapping_task(); assert(ticks == 6);

  mapping_release();
  assert(resets == 2 && releases == 1 && mouse_releases == 1);
  ++test_now; mapping_task(); assert(ticks == 7);
  test_now += 1001; mapping_task();
  assert(resets == 3 && releases == 2 && mouse_releases == 2 && ticks == 7);
  assert(message.find("Mapping reset after") != std::string::npos);
  ++test_now; mapping_task(); assert(ticks == 8);

  test_now = 0xfffffffe; mapping_init();
  const unsigned before = ticks;
  test_now = 2; mapping_task(); assert(ticks == before + 4);
  mapping_status(); assert(message == "KEYMAP\tkanata\t1.12.0\ttest-fixture\t5\t63\t1");
}
