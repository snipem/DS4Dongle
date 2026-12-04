// Fake pico/time.h: a manual clock driven by the tests (hw.now_us).
#pragma once
#include <cstdint>
#include "fake_hw.h"
typedef uint64_t absolute_time_t;
inline uint64_t time_us_64(void) { return hw.now_us; }
inline absolute_time_t get_absolute_time(void) { return hw.now_us; }
inline uint32_t to_ms_since_boot(absolute_time_t t) { return static_cast<uint32_t>(t / 1000); }
