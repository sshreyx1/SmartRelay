/*
 * pico/stdlib.h stand-in for host/tests/test_sensing.c: the clock is set by the
 * test (test_sensing.c defines these functions), so firmware/sensing/sensing.c
 * compiles and runs unchanged on the laptop.
 */
#ifndef FAKE_SENSING_PICO_STDLIB_H
#define FAKE_SENSING_PICO_STDLIB_H

#include <stdbool.h>
#include <stdint.h>

typedef uint64_t absolute_time_t;

absolute_time_t get_absolute_time(void);
uint32_t        to_ms_since_boot(absolute_time_t when);

#endif

/*** end of file ***/

