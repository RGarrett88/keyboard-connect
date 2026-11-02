#include "KeyboardMapping.h"
#include "UsbKeyboard.h"
#include "pico/stdlib.h"
#include "hardware/watchdog.h"

#if KEYBOARD_ADAPTER_KANATA
#include "kanata-config.h"
extern "C" {
void kanata_reset();
void kanata_input(const uint8_t *report);
void kanata_tick();
void adapter_keyboard_output(const uint8_t *report) { usb_report(report); }
void adapter_mouse_output(uint8_t buttons, int16_t x, int16_t y, int8_t wheel, int8_t pan) {
  usb_mouse_report(buttons, x, y, wheel, pan);
}
[[noreturn]] void adapter_mapping_fault() {
  usb_release();
  usb_mouse_release();
  watchdog_reboot(0, 0, 100);
  while (true) { usb_task(); tight_loop_contents(); }
}
}
namespace {
uint32_t last_tick;
void advance() {
  const uint32_t now = to_ms_since_boot(get_absolute_time());
  uint32_t elapsed = now - last_tick;
  last_tick = now;
  // A long stall cannot be replayed with accurate real-time USB timing.
  if (elapsed > 1000) {
    kanata_reset(); usb_release(); usb_mouse_release();
    usb_message("ERROR\tMapping reset after a processing stall");
    return;
  }
  while (elapsed--) kanata_tick();
}
}
#endif
void mapping_init() {
#if KEYBOARD_ADAPTER_KANATA
  last_tick = to_ms_since_boot(get_absolute_time());
  kanata_reset();
#endif
}
void mapping_task() {
#if KEYBOARD_ADAPTER_KANATA
  advance();
#endif
}
void mapping_input(const uint8_t report[8]) {
#if KEYBOARD_ADAPTER_KANATA
  advance();
  kanata_input(report);
#else
  usb_report(report);
#endif
}
void mapping_release() {
#if KEYBOARD_ADAPTER_KANATA
  kanata_reset();
  last_tick = to_ms_since_boot(get_absolute_time());
#endif
  usb_release();
  usb_mouse_release();
}
void mapping_status() {
#if KEYBOARD_ADAPTER_KANATA
  usb_message("KEYMAP\tkanata\t1.12.0\t%s\t%d\t%d\t%d", KEYMAP_FINGERPRINT,
      KEYMAP_LAYER_COUNT, KEYMAP_KEY_COUNT, KEYBOARD_ADAPTER_HAS_MOUSE);
#else
  usb_message("KEYMAP\tpassthrough");
#endif
}
