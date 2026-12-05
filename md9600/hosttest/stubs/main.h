// Host-test stand-in for the firmware's main.h (which pulls in the STM32 HAL).
#ifndef HOSTTEST_MAIN_H
#define HOSTTEST_MAIN_H
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

typedef enum { GPIO_PIN_RESET = 0, GPIO_PIN_SET } GPIO_PinState;
#define GPIOA       ((void *) 0)
#define GPIO_PIN_15 ((uint16_t) 0x8000)
GPIO_PinState HAL_GPIO_ReadPin(void *port, uint16_t pin);
#define HAS_GPS 1

// Interrupt masking: on the PC the "interrupts" are ordinary calls from the
// simulated main loop, so there is nothing to mask.
static inline void __disable_irq(void) { }
static inline void __enable_irq(void) { }
#endif
