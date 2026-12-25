#ifndef HOSTTEST_CODEPLUG_H
#define HOSTTEST_CODEPLUG_H
#include "main.h"
typedef struct { uint32_t rxFreq; uint32_t txFreq; uint16_t rxTone; uint8_t aprsConfigIndex; uint8_t tot; uint16_t txTone; } struct_codeplugChannel_t; // tot: the time-out timer, in 15s, 0 for none
#define CODEPLUG_CSS_TONE_NONE 0xFFFF
#define CODEPLUG_MIN_VARIABLE_SQUELCH 1
#define CODEPLUG_MAX_VARIABLE_SQUELCH 21
typedef enum { CSS_TYPE_NONE = (1 << 0), CSS_TYPE_CTCSS = (1 << 1), CSS_TYPE_DCS = (1 << 15), CSS_TYPE_DCS_INVERTED = (1 << 14), CSS_TYPE_DCS_MASK = (CSS_TYPE_DCS | CSS_TYPE_DCS_INVERTED) } CodeplugCSSTypes_t;
typedef enum { CHANNEL_FLAG_OUT_OF_BAND = 0, CHANNEL_FLAG_RX_ONLY } ChannelFlag_t;
uint8_t codeplugChannelGetFlag(struct_codeplugChannel_t *channelBuf, ChannelFlag_t flag);

// An APRS configuration, exactly as the firmware's codeplug.h has it.
typedef struct
{
	char 		name[6];
	uint8_t		SSID;
} APRS_Paths_t;

typedef struct
{
	char 			name[8];
	uint8_t 		senderSSID;
	char			latitude[3];
	char			longitude[3];
	APRS_Paths_t	paths[2];
	uint8_t			iconTable;
	uint8_t			iconIndex;
	char 			comment[24];
	uint8_t			reserved[6];
	uint8_t			flags;
	uint16_t		magicVer;
} 	codeplugAPRS_Config_t;

int  codeplugAPRSConfigGetCount(void);
bool codeplugAPRSGetDataForIndex(int index, codeplugAPRS_Config_t *APRS_Buf);
int  codeplugAPRSGetIndexOfName(char *configName);
void codeplugGetRadioName(char *buf);
bool codeplugDTMFContactFindNameForCode(const char *code, char *nameOut);
#endif
