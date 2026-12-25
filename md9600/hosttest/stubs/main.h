// Host-test stand-in for the firmware's main.h (which pulls in the STM32 HAL).
#ifndef HOSTTEST_MAIN_H
#define HOSTTEST_MAIN_H
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <math.h>

typedef enum { GPIO_PIN_RESET = 0, GPIO_PIN_SET } GPIO_PinState;
#define GPIOA       ((void *) 0)
#define GPIO_PIN_15 ((uint16_t) 0x8000)
GPIO_PinState HAL_GPIO_ReadPin(void *port, uint16_t pin);
#define HAS_GPS 1

// TIM6 clocks the bits of an APRS transmission out (aprs.c). On the PC the
// test calls aprsBitStreamSender() itself while the "timer" is running.
typedef enum { HAL_OK = 0 } HAL_StatusTypeDef;
typedef struct { uint32_t Prescaler; uint32_t CounterMode; uint32_t Period; uint32_t AutoReloadPreload; } TIM_Base_InitTypeDef;
typedef struct { void *Instance; TIM_Base_InitTypeDef Init; } TIM_HandleTypeDef;
typedef struct { uint32_t MasterOutputTrigger; uint32_t MasterSlaveMode; } TIM_MasterConfigTypeDef;
#define TIM6                           ((void *) 6)
#define TIM_COUNTERMODE_UP             0U
#define TIM_AUTORELOAD_PRELOAD_DISABLE 0U
#define TIM_TRGO_RESET                 0U
#define TIM_MASTERSLAVEMODE_DISABLE    0U
extern TIM_HandleTypeDef htim6;
HAL_StatusTypeDef HAL_TIM_Base_Init(TIM_HandleTypeDef *htim);
HAL_StatusTypeDef HAL_TIMEx_MasterConfigSynchronization(TIM_HandleTypeDef *htim, TIM_MasterConfigTypeDef *config);
HAL_StatusTypeDef HAL_TIM_Base_Start_IT(TIM_HandleTypeDef *htim);
HAL_StatusTypeDef HAL_TIM_Base_Stop_IT(TIM_HandleTypeDef *htim);
void Error_Handler(void);

// FreeRTOS, the LEDs and the watchdog, as far as aprs.c uses them.
#define portTICK_PERIOD_MS 1U
void vTaskDelay(uint32_t ticks);
void watchdogRun(bool run);
enum { LED_GREEN = 0, LED_RED };
void LedWrite(int led, int on);
int  LedRead(int led);
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))

// Interrupt masking: on the PC the "interrupts" are ordinary calls from the
// simulated main loop, so there is nothing to mask.
static inline void __disable_irq(void) { }
static inline void __enable_irq(void) { }
static inline void taskENTER_CRITICAL(void) { }
static inline void taskEXIT_CRITICAL(void) { }
#endif
