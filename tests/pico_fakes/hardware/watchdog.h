#pragma once
#include <stdint.h>
bool watchdog_caused_reboot();
void watchdog_reboot(uint32_t pc, uint32_t sp, uint32_t delay_ms);
