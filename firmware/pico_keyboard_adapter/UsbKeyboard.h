#pragma once
#include <stdint.h>
void usb_init();
void usb_task();
void usb_report(const uint8_t report[8]);
void usb_release();
void usb_mouse_report(uint8_t buttons, int16_t x, int16_t y, int8_t wheel, int8_t pan);
void usb_mouse_release();
void usb_message(const char *format, ...);
bool usb_read_command(char *command, unsigned capacity);
