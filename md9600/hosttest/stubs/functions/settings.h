#ifndef HOSTTEST_SETTINGS_H
#define HOSTTEST_SETTINGS_H
#include "main.h"
#include "functions/codeplug.h"
enum { GPS_NOT_DETECTED = 0, GPS_MODE_OFF, GPS_MODE_ON, GPS_MODE_ON_NMEA };
enum BAND_LIMITS_ENUM { BAND_LIMITS_NONE = 0, BAND_LIMITS_ON_LEGACY_DEFAULT, BAND_LIMITS_FROM_CPS };
enum HOTSPOT_TYPE { HOTSPOT_TYPE_OFF = 0, HOTSPOT_TYPE_MMDVM, HOTSPOT_TYPE_BLUEDV };
enum USB_MODE { USB_MODE_CPS, USB_MODE_HOTSPOT, USB_MODE_DEBUG };
typedef enum { BIT_PTT_LATCH = (1 << 1), BIT_POWER_ON_WITH_DC = (1 << 2), BIT_USB_KISS = (1 << 10), BIT_TX_LIMIT_LOW = (1 << 25), BIT_TX_LIMIT_HIGH = (1 << 26) } bitfieldOptions_t;
typedef struct { int gps; uint32_t locationLat; uint32_t locationLon; int16_t UNUSED_1; uint8_t timezone;
	uint32_t aprsBeaconingSettingsPart1[2]; uint16_t aprsBeaconingSettingsPart2; uint8_t txFreqLimited;
	uint32_t bitfieldOptions; uint8_t hotspotType; int16_t UNUSED_2; } settingsStruct_t;
extern settingsStruct_t nonVolatileSettings;
extern const uint32_t SETTINGS_UNITIALISED_LOCATION_LAT;
extern struct_codeplugChannel_t *currentChannelData;
extern volatile int settingsUsbMode;
bool settingsIsOptionBitSet(bitfieldOptions_t bit);
void settingsSetOptionBit(bitfieldOptions_t bit, bool set);
#define settingsSet(S, V) do { S = V; } while (0)
#endif
