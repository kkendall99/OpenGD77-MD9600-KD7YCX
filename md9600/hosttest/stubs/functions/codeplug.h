#ifndef HOSTTEST_CODEPLUG_H
#define HOSTTEST_CODEPLUG_H
#include "main.h"
typedef struct { uint32_t rxFreq; } struct_codeplugChannel_t;
void codeplugGetRadioName(char *buf);
bool codeplugDTMFContactFindNameForCode(const char *code, char *nameOut);
#endif
