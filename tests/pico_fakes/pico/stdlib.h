#pragma once
#include <stdint.h>
extern uint32_t test_now;
using absolute_time_t = uint64_t;
inline absolute_time_t get_absolute_time() { return test_now; }
inline uint32_t to_ms_since_boot(absolute_time_t time) { return uint32_t(time); }
inline void sleep_ms(uint32_t) {}
inline void tight_loop_contents() {}
