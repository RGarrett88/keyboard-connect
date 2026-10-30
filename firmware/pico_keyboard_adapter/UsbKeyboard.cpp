#include "UsbKeyboard.h"
#include "UsbKeyboardState.h"
#include "pico/unique_id.h"
#include "tusb.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

namespace {
UsbKeyboardState state;
uint8_t reports[64][8] = {};
unsigned head = 0, count = 0;
uint8_t latest[8] = {};
const uint8_t report_descriptor[] = {TUD_HID_REPORT_DESC_KEYBOARD()};
enum { HID_INTERFACE, CDC_CONTROL, CDC_DATA };
constexpr uint16_t config_length = TUD_CONFIG_DESC_LEN + TUD_HID_DESC_LEN +
    (KEYBOARD_ADAPTER_KEYBOARD_ONLY ? 0 : TUD_CDC_DESC_LEN);
const uint8_t config[] = {
    TUD_CONFIG_DESCRIPTOR(1, KEYBOARD_ADAPTER_KEYBOARD_ONLY ? 1 : 3, 0,
        config_length, TUSB_DESC_CONFIG_ATT_REMOTE_WAKEUP, 100),
    TUD_HID_DESCRIPTOR(HID_INTERFACE, 4, HID_ITF_PROTOCOL_KEYBOARD,
        sizeof(report_descriptor), 0x81, 8, 10),
#if !KEYBOARD_ADAPTER_KEYBOARD_ONLY
    TUD_CDC_DESCRIPTOR(CDC_CONTROL, 5, 0x82, 8, 0x03, 0x83, 64),
#endif
};
const tusb_desc_device_t device = {
    sizeof(tusb_desc_device_t), TUSB_DESC_DEVICE, 0x0200,
    KEYBOARD_ADAPTER_KEYBOARD_ONLY ? 0 : TUSB_CLASS_MISC,
    KEYBOARD_ADAPTER_KEYBOARD_ONLY ? 0 : MISC_SUBCLASS_COMMON,
    KEYBOARD_ADAPTER_KEYBOARD_ONLY ? 0 : MISC_PROTOCOL_IAD, CFG_TUD_ENDPOINT0_SIZE,
    0xcafe, uint16_t(KEYBOARD_ADAPTER_KEYBOARD_ONLY ? 0x4011 : 0x4010),
    0x0100, 1, 2, 3, 1
};
}

void usb_init() { tusb_init(); }
void usb_report(const uint8_t report[8]) {
  memcpy(latest, report, 8); latest[1] = 0;
  // Overflow drops the backlog, preserving the newest complete key state.
  if (count == 64) { head = 0; count = 0; }
  memcpy(reports[(head + count) % 64], report, 8);
  reports[(head + count) % 64][1] = 0;
  ++count;
}
void usb_release() {
  head = count = 0;
  const uint8_t released[8] = {};
  usb_report(released);
}
void usb_task() {
  tud_task();
  uint32_t now = to_ms_since_boot(get_absolute_time());
  if (!count && state.idleDue(now)) {
    uint8_t current[8]; state.copyInput(current); usb_report(current);
  }
  if (count && tud_suspended()) {
    static uint32_t last_wake = 0;
    bool pressed = false;
    for (unsigned r = 0; r < count && !pressed; ++r) {
      unsigned slot = (head + r) % 64;
      pressed = reports[slot][0] != 0;
      for (unsigned i = 2; i < 8; ++i) pressed |= reports[slot][i] != 0;
    }
    if (pressed && now - last_wake >= 250) { last_wake = now; tud_remote_wakeup(); }
  }
  if (count && tud_hid_ready() && tud_hid_report(0, reports[head], 8)) {
    state.sent(reports[head], now);
    head = (head + 1) % 64;
    --count;
  }
#if !KEYBOARD_ADAPTER_KEYBOARD_ONLY
  tud_cdc_write_flush();
#endif
}
void usb_message(const char *format, ...) {
#if !KEYBOARD_ADAPTER_KEYBOARD_ONLY
  if (!tud_cdc_connected()) return;
  char text[256];
  va_list args; va_start(args, format);
  vsnprintf(text, sizeof(text), format, args); va_end(args);
  // Never block radio processing if the browser stops consuming serial data.
  unsigned length = strlen(text);
  if (tud_cdc_write_available() >= length + 2) {
    tud_cdc_write(text, length); tud_cdc_write_str("\r\n");
  }
#else
  (void)format;
#endif
}
bool usb_read_command(char *command, unsigned capacity) {
#if !KEYBOARD_ADAPTER_KEYBOARD_ONLY
  static unsigned used = 0;
  static bool overflow = false;
  while (tud_cdc_available()) {
    char c = char(tud_cdc_read_char());
    if (c == '\r') continue;
    if (c == '\n') {
      command[used] = 0;
      bool complete = used && !overflow;
      used = 0; overflow = false;
      if (complete) return true;
    } else if (used + 1 < capacity) command[used++] = c;
    else overflow = true;
  }
#else
  (void)command; (void)capacity;
#endif
  return false;
}
extern "C" {
const uint8_t *tud_descriptor_device_cb() { return reinterpret_cast<const uint8_t *>(&device); }
const uint8_t *tud_descriptor_configuration_cb(uint8_t) { return config; }
const uint8_t *tud_hid_descriptor_report_cb(uint8_t) { return report_descriptor; }
const uint16_t *tud_descriptor_string_cb(uint8_t index, uint16_t) {
  static uint16_t buffer[64];
  static char serial[PICO_UNIQUE_BOARD_ID_SIZE_BYTES * 2 + 1];
  if (index == 0) { buffer[0] = 0x0304; buffer[1] = 0x0409; return buffer; }
  pico_get_unique_board_id_string(serial, sizeof(serial));
  const char *strings[] = {"", "Keyboard Connect", "Pico 2 W Keyboard Adapter",
      serial, "Boot Keyboard", "Adapter Configuration"};
  if (index >= sizeof(strings) / sizeof(strings[0])) return nullptr;
  size_t length = strlen(strings[index]);
  if (length > 63) length = 63;
  buffer[0] = uint16_t(0x0300 | (2 * length + 2));
  for (size_t i = 0; i < length; ++i) buffer[i + 1] = uint8_t(strings[index][i]);
  return buffer;
}
uint16_t tud_hid_get_report_cb(uint8_t, uint8_t id, hid_report_type_t type,
                              uint8_t *buffer, uint16_t requested) {
  return state.getReport(id, uint8_t(type), buffer, requested);
}
void tud_hid_set_report_cb(uint8_t, uint8_t id, hid_report_type_t type,
                           const uint8_t *buffer, uint16_t length) {
  state.setReport(id, uint8_t(type), buffer, length);
}
bool tud_hid_set_idle_cb(uint8_t, uint8_t rate) { state.setIdle(rate); return true; }
void tud_mount_cb() { head = count = 0; usb_report(latest); }
void tud_umount_cb() { head = count = 0; }
}
