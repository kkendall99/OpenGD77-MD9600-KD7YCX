#ifndef HOSTTEST_MENUSYSTEM_H
#define HOSTTEST_MENUSYSTEM_H
#include "main.h"
#include "io/keyboard.h"
typedef enum { NO_EVENT = 0, KEY_EVENT = (1 << 0), BUTTON_EVENT = (1 << 1), FUNCTION_EVENT = (1 << 2) } uiEventInput_t;
#define FUNC_REDRAW 0x4003
typedef enum { MENU_STATUS_SUCCESS = 0, MENU_STATUS_LIST_TYPE = (1 << 1) } menuStatus_t;
typedef struct { uint32_t buttons; keyboardCode_t keys; uint32_t rotary; uint16_t function; uiEventInput_t events; bool hasEvent; uint32_t time; } uiEvent_t;

// The list menu machinery, as menuSystem.h has it for the MD-9600's display.
#define MENU_MAX_DISPLAYED_ENTRIES 3
#define MENU_START_ITERATION_VALUE (-1)
#define MENU_END_ITERATION_VALUE   1
#define MENU_OFFSET_BEFORE_FIRST_ENTRY -1
#define MENU_OFFSET_AFTER_LAST_ENTRY   -2
typedef enum { THEME_ITEM_FG_MENU_ITEM = 0, THEME_ITEM_FG_OPTIONS_VALUE, THEME_ITEM_BG, THEME_ITEM_FG_TX_COUNTER } themeItem_t;
void displayThemeApply(themeItem_t fgItem, themeItem_t bgItem);
void displayThemeResetToDefault(void);

// Buttons, as io/buttons.h and menuSystem.h have them. P1 on the front panel,
// and D on the microphone, are SK2.
#define BUTTON_PTT          0x00000001
#define BUTTON_SK2          0x00000020
#define BUTTON_SK2_SHORT_UP 0x00000040
#define BUTTONCHECK_SHORTUP(e, sk) (((e)->keys.key == 0) && ((e)->buttons & sk ## _SHORT_UP))
uint32_t buttonsRead(uint16_t *frontPanelButtons, bool sk2IsLatched);

// The screens aprs.c asks about, and the notification it can put up.
enum { UI_TX_SCREEN = 1, UI_HOTSPOT_MODE, MENU_SATELLITE, UI_APRS_LOG };
int menuSystemGetCurrentMenuNumber(void);
enum { NOTIFICATION_TYPE_MESSAGE = 0 };
enum { NOTIFICATION_ID_MESSAGE = 0 };
void uiNotificationShow(int type, int id, uint32_t durationInMs, const char *message, bool immediateRender);
typedef struct { int32_t currentItemIndex; int32_t numItems; } menuDataGlobal_t;
extern menuDataGlobal_t menuDataGlobal;
void menuDisplayTitle(const char *title);
void menuDisplayEntry(int loopOffset, int focusedItem, const char *entryText, int32_t optStart, themeItem_t fgItem, themeItem_t fgOptItem, themeItem_t bgItem);
int  menuGetMenuOffset(int maxMenuItems, int loopOffset);
void menuSystemMenuIncrement(int32_t *O, int32_t M);
void menuSystemMenuDecrement(int32_t *O, int32_t M);

void menuSystemPopPreviousMenu(void);
void displayLightTrigger(bool fromKeyEvent);
menuStatus_t menuAPRSLog(uiEvent_t *ev, bool isFirstRun);
void aprsLogPageOpen(uiEvent_t *ev);
bool aprsLogPageHandle(uiEvent_t *ev);
void aprsSendPageOpen(uiEvent_t *ev);
bool aprsSendPageHandle(uiEvent_t *ev);
#endif
