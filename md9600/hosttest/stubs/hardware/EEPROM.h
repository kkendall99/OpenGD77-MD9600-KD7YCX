#ifndef HOSTTEST_EEPROM_H
#define HOSTTEST_EEPROM_H
#include "main.h"
bool EEPROM_Read(int address, uint8_t *buf, int size);
bool EEPROM_Write(int address, uint8_t *buf, int size);
#endif
