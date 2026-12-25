#pragma once
#include <pebble.h>

typedef enum {
  COND_SUNNY = 0,
  COND_PARTLY_CLOUDY = 1,
  COND_CLOUDY = 2,
  COND_RAIN = 3,
  COND_SNOW = 4,
  COND_STORM = 5,
  COND_FOG = 6,
} WeatherCondition;

typedef enum {
  UNITS_IMPERIAL = 0,
  UNITS_METRIC = 1,
} Units;

// Wind speed unit, INDEPENDENT of `units` above. m/s is the everyday wind unit
// across Scandinavia while °C was never in question there, so folding this into
// `units` would have been the wrong axis. The phone resolves the user's choice
// (including "auto") and sends the RESOLVED value, because the Open-Meteo
// request has to name a concrete unit anyway — so the face never derives the
// label from `units`, and carries no AUTO case at all.
//
// MPH = 0 so the zero value is the pre-existing imperial behaviour.
typedef enum {
  WIND_UNITS_MPH = 0,
  WIND_UNITS_KMH = 1,
  WIND_UNITS_MS  = 2,
} WindUnits;

typedef struct {
  int temp;            // current, in selected unit
  int feels_like;
  int high;
  int low;
  WeatherCondition condition;
  int wind_speed;      // mph or km/h
  char wind_dir[4];    // "NW", "ENE", etc.
  int humidity;        // %
  int dew_point;       // °F or °C (matches `units`)
  bool use_dew_point;  // true → main card shows dew point instead of humidity
  bool show_location;  // true → main card shows the location name (Clay toggle)
  int precip[5];       // 0..100 % for now / +1h / +2h / +3h / +4h
  int uv;              // 0..11+ — current UV (live)
  int uv_max;          // 0..11+ — today's forecast peak (for "PEAK n" subtitle)
  int aqi;             // US AQI 0..500, -1 = unknown (draw nothing)
  char sunrise[8];     // "6:14 AM"
  char sunset[8];      // "7:45 PM"
  char location_name[32]; // human-readable city, e.g. "San Francisco"
  int rain_alert_min;  // minutes until rain, -1 if none
  Units units;
  uint32_t last_updated; // unix seconds when last refresh was received
  bool valid;          // true once a real payload has populated this

  // Phase 10A: Next 6 Hours card. Hours offset 1..6 from current hour.
  // Index 0 = +1h, index 5 = +6h. Hour 0 (now) lives on Main card.
  char hours_label[6][6];   // "2 PM", "11 AM", etc.
  int  hours_temp[6];
  WeatherCondition hours_cond[6];
  uint8_t hours_pop[6];     // precipitation probability 0..100
  int  hours_wind[6];       // wind speed in selected unit (mph/kmh)
  char hours_wind_dir[6][4];// "NW", "ENE", etc.
  int  hours_precip_x10[6]; // precip amount, tenths of in/mm (5 = 0.5)

  // Phase 10B: Week Ahead card. Day 0 = today, day 4 = today+4.
  // Day 0's high/low duplicate `high`/`low` above but are kept here
  // so the card draws uniformly.
  char days_label[5][4];    // "MON", "TUE", "WED", "THU", "FRI"
  int  days_high[5];
  int  days_low[5];
  WeatherCondition days_cond[5];
  uint8_t days_pop[5];      // max precipitation probability 0..100

  // Phase 7: Night Sky card. Phase 0..8 enum, illum 0..100, name like
  // "WAXING CRESCENT" or "FULL".
  uint8_t moon_phase;       // 0=NEW,1=WAX_CRESCENT,2=FIRST_Q,3=WAX_GIBBOUS,
                            // 4=FULL,5=WAN_GIBBOUS,6=LAST_Q,7=WAN_CRESCENT,8=NEW
  uint8_t moon_illum;       // 0..100
  char    moon_name1[10];   // "WAXING" / "FIRST" / "FULL" / "NEW" / "LAST" / "WANING"
  char    moon_name2[10];   // "GIBBOUS" / "QUARTER" / "CRESCENT" / "MOON" / ""

  // Phase 11: Golden Hour card. Four chronological milestones bracketing
  // the morning and evening "magic light" periods. All formatted "h:MM AM/PM".
  //   blue_am  = morning blue hour begins (sun at -6°, civil dawn)
  //   gold_am  = morning golden hour begins (sun at -0.833°, sunrise)
  //   gold_pm  = evening golden hour begins (sun at +6°)
  //   blue_pm  = evening blue hour begins  (sun at -0.833°, sunset)
  // (Evening blue hour ends at civil dusk; we don't store it separately.)
  // Buffer sizes accommodate "12:11 PM" (8 chars + null) plus a byte of
  // slack for safety.
  char    blue_am[10];
  char    gold_am[10];
  char    gold_pm[10];
  char    blue_pm[10];

  // Pollen severity 0..5 (Google Pollen API UPI scale), max of
  // grass/tree/weed indexes. -1 means "unknown / not covered" — the
  // air quality card should skip the pollen badge in that case.
  int pollen_level;

  // Phase 4 detail modals (UV TODAY / AIR DETAIL).
  //   hours_uv[6] — UV index for +1h..+6h, mirroring the 6 Hours window,
  //                 for the UV modal's hourly curve.
  //   pm2_5/pm10/o3/no2 — air-quality pollutant concentrations in µg/m³
  //                 (the US-AQI inputs) for the AIR DETAIL breakdown.
  //                 0 = missing/unavailable (Open-Meteo field was null).
  uint8_t hours_uv[6];
  int pm2_5;
  int pm10;
  int o3;
  int no2;

  // WindUnits — the unit `wind_speed` and `hours_wind` above arrive in.
  //
  // Deliberately APPENDED, not tucked into existing padding. This face's cache
  // guard (comm.c) is size-only — it accepts any blob whose length equals
  // sizeof(WeatherData) and has no layout-version key to fall back on. Hiding
  // this byte in padding would leave sizeof unmoved, so a pre-update blob would
  // be accepted verbatim and this field would read whatever that padding held:
  // a 2 there relabels a 12 km/h reading as "12M/S", a storm. At the tail,
  // sizeof moves 440 -> 444, the existing guard rejects the old blob, and the
  // cost is one refresh with no stale reading shown — which is exactly what
  // that guard's comment already says it is for. 4 bytes, no new code.
  uint8_t wind_units;

  // Wet Bulb Globe Temperature — solar-corrected heat-stress estimate, in
  // TENTHS of degC regardless of the display unit. The phone computes it
  // (src/pkjs/wbgt.js, Liljegren et al. 2008) because the model is iterative
  // and needs irradiance the watch never sees; the band table below is
  // authored once in degC and clock_zone.c converts for display.
  //
  // `wbgt_valid` is a separate byte rather than a sentinel in wbgt_c10 ON
  // PURPOSE. The struct is zeroed by weather_data_init_empty, and 0 tenths is
  // a perfectly plausible 0 degC / 32 degF — zero is a CLAIM. A zeroed struct
  // must read as "no reading", so absence has to be the zero value, and that
  // means the flag, not the value, carries validity.
  //
  // Appended at the TAIL for the same reason wind_units was: this face's cache
  // guard is size-only, so a new field must move sizeof (444 -> 448) for the
  // pre-update blob to be rejected. Hiding it in padding would let an old blob
  // through and this flag would read whatever that padding held — a stray 1
  // would draw an invented heat-stress reading, which is the one failure this
  // feature must never have.
  int16_t wbgt_c10;
  uint8_t wbgt_valid;   // 0 = no reading; nothing may draw wbgt_c10
} WeatherData;

// WBGT activity bands. Thresholds are the ACSM-derived table adopted by Texas
// UIL, Oklahoma OSSAA and Missouri MSHSAA, in tenths of degC converted from the
// canonical Fahrenheit figures (82.0 / 87.0 / 90.1 / 92.1 F). State policies
// genuinely vary — the Clay page names the source and says to check local rules.
typedef enum {
  WBGT_BAND_NORMAL = 0,   // < 82.0 F
  WBGT_BAND_CAUTION = 1,  // 82.0 - 86.9 F
  WBGT_BAND_HIGH = 2,     // 87.0 - 90.0 F
  WBGT_BAND_EXTREME = 3,  // 90.1 - 92.0 F
  WBGT_BAND_CANCEL = 4,   // >= 92.1 F
} WbgtBand;

WbgtBand wbgt_band(int16_t c10);
const char *wbgt_band_label(WbgtBand band);

// "MPH" / "KMH" / "M/S" for d->wind_units. ONE definition on purpose: this
// string was an inline ternary in page_conditions.c, and adding a third case
// inline is the duplicated-helper shape that has produced repeated defects in
// the sibling app. Callers must not re-derive it from d->units.
const char *wind_unit_label(const WeatherData *d);

void weather_data_init_empty(void);
// False until the first real payload (or a cached one) is in. Nothing may draw a
// WeatherData field while this is false: the struct is zeroed then, and a zero
// reads as a claim (0 degrees, sunny, AQI "GOOD").
bool weather_data_has_reading(void);
WeatherData *weather_data_get(void);

const char *uv_label(int uv);
const char *aqi_label(int aqi);
