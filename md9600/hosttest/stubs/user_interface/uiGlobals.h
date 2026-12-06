#ifndef HOSTTEST_UIGLOBALS_H
#define HOSTTEST_UIGLOBALS_H
#include "main.h"
#include "functions/settings.h"
#define DISPLAY_SIZE_X 128
#define DISPLAY_SIZE_Y 64
typedef enum { FONT_SIZE_1 = 0, FONT_SIZE_1_BOLD, FONT_SIZE_2, FONT_SIZE_3, FONT_SIZE_4 } ucFont_t;
typedef enum { TEXT_ALIGN_LEFT = 0, TEXT_ALIGN_CENTER, TEXT_ALIGN_RIGHT } ucTextAlign_t;
typedef uint32_t time_t_custom;
#define MPS_PER_KNOT            0.51444444
#define MPS_TO_MPH              2.23693629
#define MPS_PER_KMPH            0.277778
#define MILLISECS_PER_SEC       1000L
#define DEG_TO_RAD              0.017453292519943295769236907684886f
#define RAD_TO_DEG              57.295779513082320876798154814105f
#define SCREEN_LINE_BUFFER_SIZE 17
#define FONT_SIZE_3_HEIGHT      16
#define FONT_SIZE_4_HEIGHT      32
#define DISPLAY_Y_POS_CONTACT   16
#define DISPLAY_Y_POS_TX_TIMER  12
extern bool PTTToggledDown;
void displayClearBuf(void);
void displayRender(void);
void displayPrintCentered(uint16_t y, const char *text, ucFont_t fontSize);
void displayPrintAt(uint16_t x, uint16_t y, const char *text, ucFont_t fontSize);
int  displayPrintCore(int16_t x, int16_t y, const char *szMsg, ucFont_t fontSize, ucTextAlign_t alignment, bool isInverted);
void displayFillRect(int16_t x, int16_t y, int16_t width, int16_t height, bool isInverted);
enum { QSO_DISPLAY_IDLE = 0, QSO_DISPLAY_DEFAULT_SCREEN };
typedef struct { int displayQSOState; time_t_custom dateTimeSecs; struct { bool active; } Scan;
	struct { int currentSatellite; } SatelliteAndAlarmData; bool sk2latched; } uiDataGlobal_t;
extern uiDataGlobal_t uiDataGlobal;
#endif
