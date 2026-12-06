#ifndef HOSTTEST_SETTINGS_H
#define HOSTTEST_SETTINGS_H
#include "main.h"
#include "functions/codeplug.h"
enum { GPS_NOT_DETECTED = 0, GPS_MODE_OFF, GPS_MODE_ON };
enum BAND_LIMITS_ENUM { BAND_LIMITS_NONE = 0, BAND_LIMITS_ON_LEGACY_DEFAULT, BAND_LIMITS_FROM_CPS };
typedef struct { int gps; uint32_t locationLat; uint32_t locationLon; int16_t UNUSED_1; uint8_t timezone;
	uint32_t aprsBeaconingSettingsPart1[2]; uint16_t aprsBeaconingSettingsPart2; uint8_t txFreqLimited; } settingsStruct_t;
extern settingsStruct_t nonVolatileSettings;
extern const uint32_t SETTINGS_UNITIALISED_LOCATION_LAT;
extern struct_codeplugChannel_t *currentChannelData;
#define settingsSet(S, V) do { S = V; } while (0)
#endif
