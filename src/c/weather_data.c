#include "weather_data.h"
#include <string.h>

static WeatherData s_data;

// The state before any reading has arrived. Everything is zero except the fields
// whose zero is a claim: a rain alert of 0 means "rain now" and an AQI or
// pollen level of 0 means "good" / "none", so those start at -1.
//
// This used to be a sample forecast flagged valid (sunny, 72, rain in 15M), and
// anyone whose phone could not send weather saw it as real.
void weather_data_init_empty(void) {
  memset(&s_data, 0, sizeof(s_data));
  s_data.rain_alert_min = -1;
  s_data.aqi = -1;
  s_data.pollen_level = -1;
}

bool weather_data_has_reading(void) {
  return s_data.valid && s_data.last_updated != 0;
}

WeatherData *weather_data_get(void) { return &s_data; }

const char *wind_unit_label(const WeatherData *d) {
  // "M/S" and not "MS": the slash is what stops it reading as an abbreviation
  // of something else, and all three labels are 3 chars, so the conditions
  // row's width budget does not move.
  //
  // One packed literal indexed by a shift, rather than a switch or an array of
  // three pointers — the whole function is a shift and an add.
  //
  // Safe to index unguarded ONLY because comm.c clamps wind_units on receipt.
  static const char k[] = "MPH\0KMH\0M/S";
  return k + (d->wind_units << 2);
}

const char *uv_label(int uv) {
  if (uv <= 2) return "LOW";
  if (uv <= 5) return "MODERATE";
  if (uv <= 7) return "HIGH";
  if (uv <= 10) return "V.HIGH";
  return "EXTREME";
}

const char *aqi_label(int aqi) {
  if (aqi <= 50) return "GOOD";
  if (aqi <= 100) return "MODERATE";
  if (aqi <= 150) return "UNHEALTHY";
  if (aqi <= 200) return "V.UNHEALTHY";
  if (aqi <= 300) return "HAZARDOUS";
  return "EXTREME";
}

// Band boundaries in tenths of degC, converted from the canonical Fahrenheit
// table (82.0 / 87.0 / 90.1 / 92.1 F). Held in degC so the bands do not shift
// when the user flips display units — a heat-safety threshold must not depend
// on which unit the watch happens to be showing.
WbgtBand wbgt_band(int16_t c10) {
  if (c10 >= 334) return WBGT_BAND_CANCEL;   // 92.1 F
  if (c10 >= 323) return WBGT_BAND_EXTREME;  // 90.1 F
  if (c10 >= 306) return WBGT_BAND_HIGH;     // 87.0 F
  if (c10 >= 278) return WBGT_BAND_CAUTION;  // 82.0 F
  return WBGT_BAND_NORMAL;
}

const char *wbgt_band_label(WbgtBand band) {
  switch (band) {
    case WBGT_BAND_CAUTION: return "CAUTION";
    case WBGT_BAND_HIGH:    return "HIGH";
    case WBGT_BAND_EXTREME: return "EXTREME";
    case WBGT_BAND_CANCEL:  return "STOP";
    default:                return "NORMAL";
  }
}
