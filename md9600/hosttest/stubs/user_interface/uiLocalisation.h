#ifndef HOSTTEST_UILOCALISATION_H
#define HOSTTEST_UILOCALISATION_H
#include "main.h"
static inline bool languageIsRussian(void) { return false; }
typedef struct { const char *APRS; const char *location; const char *on; const char *off; } stringsTable_t;
extern const stringsTable_t *currentLanguage;
#endif
