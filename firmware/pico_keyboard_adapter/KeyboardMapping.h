#pragma once
#include <stdint.h>

// Bluetooth input enters here; UsbKeyboard is the output sink.
void mapping_init();
void mapping_task();
void mapping_input(const uint8_t report[8]);
void mapping_release();
void mapping_status();
