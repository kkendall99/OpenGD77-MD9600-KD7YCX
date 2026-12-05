#ifndef HOSTTEST_UIGLOBALS_H
#define HOSTTEST_UIGLOBALS_H
#include "main.h"
#include "functions/settings.h"
#define DISPLAY_SIZE_X 128
#define DISPLAY_SIZE_Y 64
typedef enum { FONT_SIZE_1 = 0, FONT_SIZE_1_BOLD, FONT_SIZE_2, FONT_SIZE_3, FONT_SIZE_4 } ucFont_t;
typedef enum { TEXT_ALIGN_LEFT = 0, TEXT_ALIGN_CENTER, TEXT_ALIGN_RIGHT } ucTextAlign_t;
typedef uint32_t time_t_custom;
void displayClearBuf(void);
void displayRender(void);
void displayPrintCentered(uint16_t y, const char *text, ucFont_t fontSize);
void displayPrintAt(uint16_t x, uint16_t y, const char *text, ucFont_t fontSize);
int  displayPrintCore(int16_t x, int16_t y, const char *szMsg, ucFont_t fontSize, ucTextAlign_t alignment, bool isInverted);
void displayFillRect(int16_t x, int16_t y, int16_t width, int16_t height, bool isInverted);
enum { QSO_DISPLAY_IDLE = 0, QSO_DISPLAY_DEFAULT_SCREEN };
typedef struct { int displayQSOState; time_t_custom dateTimeSecs; } uiDataGlobal_t;
extern uiDataGlobal_t uiDataGlobal;
#endif
