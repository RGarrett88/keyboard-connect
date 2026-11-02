#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"
#include "tusb.h"
#include "BluetoothKeyboard.h"
#include "UsbKeyboard.h"
#include "KeyboardMapping.h"

int main() {
  usb_init();
  if (cyw43_arch_init()) {
    while (true) { usb_task(); usb_message("ERROR\tRadio initialization failed"); sleep_ms(500); }
  }
  mapping_init();
  bluetooth_init();
  char command[80] = {};
  uint32_t last_led = 0;
  while (true) {
    // Polling architecture keeps BTstack, flash writes, USB, and commands on
    // core 0. Do not switch to background callbacks without adding locking.
    cyw43_arch_poll();
    usb_task();
    while (usb_read_command(command, sizeof(command))) bluetooth_command(command);
    bluetooth_task();
    mapping_task();
    uint32_t now = to_ms_since_boot(get_absolute_time());
    if (now - last_led >= 100) {
      last_led = now;
      bool led = bluetooth_ready() && tud_mounted() && !tud_suspended();
      if (!led) led = now % (tud_mounted() ? 1000 : 250) < 100;
      cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, led);
    }
    sleep_ms(1);
  }
}
