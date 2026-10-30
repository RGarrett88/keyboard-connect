#pragma once
#include <stdint.h>
struct TestWatchdog { uint32_t scratch[8] = {}; };
extern TestWatchdog test_watchdog;
static TestWatchdog *const watchdog_hw = &test_watchdog;
