#ifndef HOSTTEST_C6000_SPI_H
#define HOSTTEST_C6000_SPI_H
#include "main.h"
int SPI0WritePageRegByte(uint8_t page, uint8_t reg, uint8_t val);
int SPI0ReadPageRegByte(uint8_t page, uint8_t reg, volatile uint8_t *val);
int SPI0WritePageRegByteExtended(uint8_t page, uint16_t reg, uint8_t val);
#endif
