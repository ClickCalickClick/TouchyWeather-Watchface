#include "weather_data.h"
#include <string.h>

static WeatherData s_data;

void weather_data_init_mock(void) {
  s_data.temp = 72;
  s_data.feels_like = 75;
  s_data.high = 5;   // shown as ↑5° relative-ish per render
  s_data.low = 2;    // shown as ↓2°
  s_data.condition = COND_SUNNY;
  s_data.wind_speed = 12;
  strncpy(s_data.wind_dir, "NW", sizeof(s_data.wind_dir));
  s_data.humidity = 15;
  s_data.dew_point = 52;
  s_data.use_dew_point = false;
  s_data.show_location = false;
  s_data.precip[0] = 25;
  s_data.precip[1] = 90;
  s_data.precip[2] = 65;
  s_data.precip[3] = 45;
  s_data.precip[4] = 20;
  s_data.uv = 4;
  s_data.uv_max = 7;
  s_data.aqi = 42;
  // Phase 4 UV modal: hourly UV curve (+1h..+6h), a plausible afternoon
  // decline toward evening.
  s_data.hours_uv[0] = 6; s_data.hours_uv[1] = 5; s_data.hours_uv[2] = 4;
  s_data.hours_uv[3] = 3; s_data.hours_uv[4] = 1; s_data.hours_uv[5] = 0;
  // Phase 4 AIR DETAIL: pollutant concentrations (µg/m³).
  s_data.pm2_5 = 12;
  s_data.pm10  = 24;
  s_data.o3    = 68;
  s_data.no2   = 18;
  strncpy(s_data.sunrise, "6:14 AM", sizeof(s_data.sunrise));
  strncpy(s_data.sunset, "7:45 PM", sizeof(s_data.sunset));
  strncpy(s_data.location_name, "San Francisco", sizeof(s_data.location_name));
  // -1, NOT a live alert. This struct is what the face draws before the first
  // payload lands, and mock data must never assert a WEATHER EVENT: an alert
  // here is indistinguishable from a real one to everything downstream, and
  // face_state.c's rain auto-peek duly fired on it at every launch, throwing
  // the hourly page up unasked. Placeholder readings are fine; placeholder
  // alerts are not.
  s_data.rain_alert_min = -1;
  s_data.units = UNITS_IMPERIAL;
  s_data.last_updated = 0;
  s_data.valid = true;

  // Phase 10A: Next 6 Hours mock (extends the original 4-hour set with
  // two more hours so we can verify both rect + round layouts before
  // PKJS sends real data).
  strncpy(s_data.hours_label[0], "2 PM", sizeof(s_data.hours_label[0]));
  strncpy(s_data.hours_label[1], "3 PM", sizeof(s_data.hours_label[1]));
  strncpy(s_data.hours_label[2], "4 PM", sizeof(s_data.hours_label[2]));
  strncpy(s_data.hours_label[3], "5 PM", sizeof(s_data.hours_label[3]));
  strncpy(s_data.hours_label[4], "6 PM", sizeof(s_data.hours_label[4]));
  strncpy(s_data.hours_label[5], "7 PM", sizeof(s_data.hours_label[5]));
  s_data.hours_temp[0] = 74; s_data.hours_temp[1] = 75;
  s_data.hours_temp[2] = 73; s_data.hours_temp[3] = 68;
  s_data.hours_temp[4] = 66; s_data.hours_temp[5] = 63;
  s_data.hours_cond[0] = COND_SUNNY;
  s_data.hours_cond[1] = COND_SUNNY;
  s_data.hours_cond[2] = COND_CLOUDY;
  s_data.hours_cond[3] = COND_RAIN;
  s_data.hours_cond[4] = COND_RAIN;
  s_data.hours_cond[5] = COND_PARTLY_CLOUDY;
  // Pop is shown only when >= 30%. Mock includes a few rainy hours.
  s_data.hours_pop[0] = 5;  s_data.hours_pop[1] = 10;
  s_data.hours_pop[2] = 35; s_data.hours_pop[3] = 80;
  s_data.hours_pop[4] = 60; s_data.hours_pop[5] = 20;
  // Wind (mph) for dry hours; direction varies to exercise the arrow.
  s_data.hours_wind[0] = 8;  s_data.hours_wind[1] = 12;
  s_data.hours_wind[2] = 15; s_data.hours_wind[3] = 10;
  s_data.hours_wind[4] = 6;  s_data.hours_wind[5] = 9;
  strncpy(s_data.hours_wind_dir[0], "N",  sizeof(s_data.hours_wind_dir[0]));
  strncpy(s_data.hours_wind_dir[1], "NE", sizeof(s_data.hours_wind_dir[1]));
  strncpy(s_data.hours_wind_dir[2], "E",  sizeof(s_data.hours_wind_dir[2]));
  strncpy(s_data.hours_wind_dir[3], "SE", sizeof(s_data.hours_wind_dir[3]));
  strncpy(s_data.hours_wind_dir[4], "SW", sizeof(s_data.hours_wind_dir[4]));
  strncpy(s_data.hours_wind_dir[5], "W",  sizeof(s_data.hours_wind_dir[5]));
  // Precip amount (tenths of in/mm). Only the rainy hours have an amount;
  // those rows show the amount instead of the wind column.
  s_data.hours_precip_x10[0] = 0; s_data.hours_precip_x10[1] = 0;
  s_data.hours_precip_x10[2] = 0; s_data.hours_precip_x10[3] = 3;
  s_data.hours_precip_x10[4] = 2; s_data.hours_precip_x10[5] = 0;

  // Phase 10B: Week Ahead mock — 5 days.
  strncpy(s_data.days_label[0], "TUE", sizeof(s_data.days_label[0]));
  strncpy(s_data.days_label[1], "WED", sizeof(s_data.days_label[1]));
  strncpy(s_data.days_label[2], "THU", sizeof(s_data.days_label[2]));
  strncpy(s_data.days_label[3], "FRI", sizeof(s_data.days_label[3]));
  strncpy(s_data.days_label[4], "SAT", sizeof(s_data.days_label[4]));
  s_data.days_high[0] = 78; s_data.days_low[0] = 58; s_data.days_cond[0] = COND_SUNNY;        s_data.days_pop[0] = 5;
  s_data.days_high[1] = 72; s_data.days_low[1] = 60; s_data.days_cond[1] = COND_RAIN;         s_data.days_pop[1] = 80;
  s_data.days_high[2] = 68; s_data.days_low[2] = 54; s_data.days_cond[2] = COND_CLOUDY;       s_data.days_pop[2] = 25;
  s_data.days_high[3] = 75; s_data.days_low[3] = 56; s_data.days_cond[3] = COND_PARTLY_CLOUDY; s_data.days_pop[3] = 10;
  s_data.days_high[4] = 80; s_data.days_low[4] = 59; s_data.days_cond[4] = COND_SUNNY;        s_data.days_pop[4] = 0;

  // Phase 7: Night Sky mock — Waning Gibbous, 73% illuminated.
  s_data.moon_phase = 5;
  s_data.moon_illum = 73;
  strncpy(s_data.moon_name1, "WANING", sizeof(s_data.moon_name1));
  strncpy(s_data.moon_name2, "GIBBOUS", sizeof(s_data.moon_name2));

  // Phase 11: Golden Hour mock — typical late-spring NA latitudes.
  strncpy(s_data.blue_am, "5:42 AM", sizeof(s_data.blue_am));
  strncpy(s_data.gold_am, "6:14 AM", sizeof(s_data.gold_am));
  strncpy(s_data.gold_pm, "7:32 PM", sizeof(s_data.gold_pm));
  strncpy(s_data.blue_pm, "8:18 PM", sizeof(s_data.blue_pm));

  // Pollen unknown until PKJS proxy responds; -1 hides the badge.
  s_data.pollen_level = -1;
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
