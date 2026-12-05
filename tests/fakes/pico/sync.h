// Fake pico/sync.h: the tests are single-threaded, critical sections are no-ops.
#pragma once
typedef struct { int unused; } critical_section_t;
inline void critical_section_init(critical_section_t *) {}
inline void critical_section_enter_blocking(critical_section_t *) {}
inline void critical_section_exit(critical_section_t *) {}
