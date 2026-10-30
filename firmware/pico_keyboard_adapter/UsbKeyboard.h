#pragma once
#include <stdint.h>
void usb_init();
void usb_task();
void usb_report(const uint8_t report[8]);
void usb_release();
void usb_message(const char *format, ...);
bool usb_read_command(char *command, unsigned capacity);
