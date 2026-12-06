/*
 * hardware/adc.h stand-in for host/tests/test_sensing.c: the light reading is
 * set by the test (test_sensing.c defines these functions).
 */
#ifndef FAKE_SENSING_HARDWARE_ADC_H
#define FAKE_SENSING_HARDWARE_ADC_H

#include <stdint.h>

void     adc_init(void);
void     adc_gpio_init(uint32_t gpio);
void     adc_select_input(uint32_t input);
uint16_t adc_read(void);

#endif

/*** end of file ***/

