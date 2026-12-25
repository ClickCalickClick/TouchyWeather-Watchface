#include "comm.h"
#include "weather_data.h"
#include "theme.h"
#include "settings.h"
#include "anim.h"
#include <string.h>
#include <stdlib.h>

static CommUpdateCb s_update_cb = NULL;

// Face persist namespace (see settings.c for the full key map).
//
// The cache is SPLIT across several keys, because a single one cannot hold it:
// persist_write_data caps each value at PERSIST_DATA_MAX_LENGTH (256) and
// sizeof(WeatherData) is 448. The single-key version (key 30) did not fail — it
// wrote the first 256 bytes and RETURNED 256, and the return value was
// discarded. Every launch then measured 256 against 448, correctly rejected the
// blob, and set valid=false. So the face had no cache at all: it started from
// weather_data_init_mock() every time, refetched on every launch because
// last_updated was always 0, and ran the rain-alert edge detector against the
// mock's data. Anything that writes a struct here must check the return.
//
// Chunk keys come from the out-of-band 400..409 block (see update_notes.c),
// NOT the packed 10..36 settings range: 31 is KEY_BADGE2 and 32..36 are
// settings, so a cache key that grew into its neighbours would alias a user's
// setting to a weather blob.
#define PERSIST_KEY_CACHE_LEGACY 30   // dead 256-byte stub; deleted on sight
#define PERSIST_KEY_CACHE_BASE   402  // 402..(402 + CACHE_CHUNKS - 1)
#define CACHE_CHUNK_MAX          PERSIST_DATA_MAX_LENGTH
#define CACHE_CHUNKS \
  ((sizeof(WeatherData) + CACHE_CHUNK_MAX - 1) / CACHE_CHUNK_MAX)

// 402..409 is what the out-of-band block has left after 400 (update-notes
// version) and 401 (night-theme flag). If WeatherData ever outgrows that, the
// chunks would run into unallocated keys silently — fail the build instead.
_Static_assert(PERSIST_KEY_CACHE_BASE + CACHE_CHUNKS - 1 <= 409,
               "WeatherData cache outgrew the reserved 402..409 persist keys");

// Refetch when data is older than this (checked on the minute tick — the
// face is always running, so this replaces the app's wakeup machinery).
#define STALE_REFETCH_SECS (30 * 60)
// On-launch refresh threshold. Deliberately EQUAL to the tick threshold rather
// than the app's 15 minutes: a face relaunches every time the user opens an app
// and comes back, so the launch path is the high-frequency one, and a shorter
// window there meant an in-and-out user fetched twice as often as one who never
// left the face (~96 vs ~48 a day). Kept as its own constant because the two
// are different questions, not because they want different answers.
//
// index.js's FETCH_FRESH_MS mirrors this and MUST move with it. That guard sits
// on the PKJS 'ready' path, which runs on every launch independently of
// anything the watch asks for — leaving it at 15 minutes would have the phone
// fetch on its own at the 15-minute mark and make this constant a no-op.
#define LAUNCH_REFRESH_SECS (30 * 60)
// Don't spam PKJS: minimum spacing between staleness-triggered requests.
#define REQUEST_COOLDOWN_SECS 60

static uint32_t s_last_request = 0;

// Seconds elapsed since `then`, clamped at 0 when `then` is in the future.
//
// Load-bearing, not defensive noise. `last_updated` is the PHONE's clock (PKJS
// stamps Date.now() at fetch time) while `now` is the WATCH's, and the two are
// only ever approximately equal: the payload takes a few hundred ms to arrive,
// and Pebble's time sync leaves the watch a little either side of the phone.
// Plain unsigned subtraction turns a one-second lead into 4.29 billion, so
// EVERY freshness check reads "ancient" — the launch guard would refetch on
// every single return to the face, which is the exact cost the cache exists to
// avoid, and comm_data_is_stale would pin the UPDATED pill to stale forever.
// Both copies of prv_format_ago (ui.c, clock_zone.c) already guard this; comm.c
// is where the pattern was missing.
//
// Also covers s_last_request, which is the watch's own clock but can still jump
// backwards on a time sync — that underflow would wave a request past the
// cooldown rather than hold it.
static uint32_t prv_secs_since(uint32_t then) {
  uint32_t now = (uint32_t)time(NULL);
  return (then > now) ? 0 : (now - then);
}

static void prv_cache_delete(void) {
  for (uint32_t i = 0; i < CACHE_CHUNKS; ++i) {
    persist_delete(PERSIST_KEY_CACHE_BASE + i);
  }
}

// Size of chunk `i`; the last one is the remainder.
static size_t prv_chunk_size(uint32_t i) {
  size_t off = (size_t)i * CACHE_CHUNK_MAX;
  size_t left = sizeof(WeatherData) - off;
  return left < CACHE_CHUNK_MAX ? left : CACHE_CHUNK_MAX;
}

static void prv_save_cache(void) {
  WeatherData *d = weather_data_get();
  if (!d->valid) return;
  const uint8_t *src = (const uint8_t *)d;
  for (uint32_t i = 0; i < CACHE_CHUNKS; ++i) {
    size_t n = prv_chunk_size(i);
    // The return is the point of this whole rewrite — a short write is how the
    // old single-key cache failed silently. Half a struct is worse than none
    // (the load would splice a fresh tail onto a stale head), so bail as a unit.
    if (persist_write_data(PERSIST_KEY_CACHE_BASE + i, src, n) != (int)n) {
      prv_cache_delete();
      return;
    }
    src += n;
  }
}

// Clay toggles arrive as int 0/1 or (radiogroup/select) as CSTRING digits.
static bool prv_tuple_bool(Tuple *t) {
  return (t->type == TUPLE_CSTRING) ? (atoi(t->value->cstring) != 0)
                                    : (t->value->int32 != 0);
}

static int prv_tuple_int(Tuple *t) {
  return (t->type == TUPLE_CSTRING) ? atoi(t->value->cstring)
                                    : (int)t->value->int32;
}

static void prv_copy_str(char *dst, size_t n, Tuple *t) {
  strncpy(dst, t->value->cstring, n - 1);
  dst[n - 1] = '\0';
}

static void prv_inbox_received(DictionaryIterator *iter, void *context) {
  WeatherData *d = weather_data_get();
  bool got_anything = false;
  bool config_changed = false;
  Tuple *t;

  // --- Config (Clay) ---
  if ((t = dict_find(iter, MESSAGE_KEY_Theme))) {
    int theme_val = prv_tuple_int(t);
    theme_set(theme_val ? THEME_DARK : THEME_LIGHT);
    // Remember as the day theme so night mode restores this at sunrise.
    settings_set_day_theme(theme_val ? 1 : 0);
    config_changed = true;
  }
  if ((t = dict_find(iter, MESSAGE_KEY_AnimationsEnabled))) {
    settings_set_animations_enabled(prv_tuple_bool(t));
    anim_kick();
    config_changed = true;
  }
  if ((t = dict_find(iter, MESSAGE_KEY_GestureMode))) {
    settings_set_gesture_mode((GestureMode)prv_tuple_int(t));
    config_changed = true;
  }
  const struct { uint32_t key; FacePage page; } page_map[] = {
    { MESSAGE_KEY_PageEnabledHours,      PAGE_HOURS },
    { MESSAGE_KEY_PageEnabledWeek,       PAGE_WEEK },
    { MESSAGE_KEY_PageEnabledConditions, PAGE_CONDITIONS },
    { MESSAGE_KEY_PageEnabledSunMoon,    PAGE_SUN_MOON },
  };
  for (unsigned i = 0; i < sizeof(page_map) / sizeof(page_map[0]); ++i) {
    if ((t = dict_find(iter, page_map[i].key))) {
      settings_set_page_enabled(page_map[i].page, prv_tuple_bool(t));
      config_changed = true;
    }
  }
  if ((t = dict_find(iter, MESSAGE_KEY_RainAutoShow))) {
    settings_set_rain_auto_show(prv_tuple_bool(t));
    config_changed = true;
  }
  if ((t = dict_find(iter, MESSAGE_KEY_NightMode))) {
    settings_set_night_mode(prv_tuple_bool(t));
    config_changed = true;
  }
  if ((t = dict_find(iter, MESSAGE_KEY_QuickViewReflow))) {
    settings_set_quick_view_reflow(prv_tuple_bool(t));
    config_changed = true;
  }
  if ((t = dict_find(iter, MESSAGE_KEY_TapInputMode))) {
    settings_set_tap_input_mode((TapInputMode)prv_tuple_int(t));
    config_changed = true;
  }
  if ((t = dict_find(iter, MESSAGE_KEY_Complication))) {
    settings_set_complication((ComplicationSlot)prv_tuple_int(t));
    config_changed = true;
  }
  if ((t = dict_find(iter, MESSAGE_KEY_Complication2))) {
    settings_set_complication2((ComplicationSlot)prv_tuple_int(t));
    config_changed = true;
  }
  if ((t = dict_find(iter, MESSAGE_KEY_BadgeComp1))) {
    settings_set_badge1((ComplicationSlot)prv_tuple_int(t));
    config_changed = true;
  }
  if ((t = dict_find(iter, MESSAGE_KEY_BadgeComp2))) {
    settings_set_badge2((ComplicationSlot)prv_tuple_int(t));
    config_changed = true;
  }
  if ((t = dict_find(iter, MESSAGE_KEY_Badge1Notable))) {
    settings_set_badge1_notable(prv_tuple_bool(t));
    config_changed = true;
  }
  if ((t = dict_find(iter, MESSAGE_KEY_Badge2Notable))) {
    settings_set_badge2_notable(prv_tuple_bool(t));
    config_changed = true;
  }
  if ((t = dict_find(iter, MESSAGE_KEY_UpdatedDisplay))) {
    settings_set_updated_display((UpdatedDisplay)prv_tuple_int(t));
    config_changed = true;
  }
  if ((t = dict_find(iter, MESSAGE_KEY_SinglePeekView))) {
    settings_set_single_peek_view((SinglePeekView)prv_tuple_int(t));
    config_changed = true;
  }
  if ((t = dict_find(iter, MESSAGE_KEY_ClockEmphasis))) {
    settings_set_clock_emphasis((ClockEmphasis)prv_tuple_int(t));
    config_changed = true;
  }
  if ((t = dict_find(iter, MESSAGE_KEY_UseDewPoint))) {
    bool on = prv_tuple_bool(t);
    settings_set_use_dew_point(on);
    d->use_dew_point = on;
    config_changed = true;
  }
  if ((t = dict_find(iter, MESSAGE_KEY_ShowLocation))) {
    bool on = prv_tuple_bool(t);
    settings_set_show_location(on);
    d->show_location = on;
    config_changed = true;
  }

  // --- Weather payload ---
  if ((t = dict_find(iter, MESSAGE_KEY_Temp))) { d->temp = t->value->int32; got_anything = true; }
  if ((t = dict_find(iter, MESSAGE_KEY_FeelsLike))) { d->feels_like = t->value->int32; }
  if ((t = dict_find(iter, MESSAGE_KEY_High))) { d->high = t->value->int32; }
  if ((t = dict_find(iter, MESSAGE_KEY_Low))) { d->low = t->value->int32; }
  if ((t = dict_find(iter, MESSAGE_KEY_Condition))) { d->condition = (WeatherCondition)t->value->int32; }
  if ((t = dict_find(iter, MESSAGE_KEY_Wind))) { d->wind_speed = t->value->int32; }
  if ((t = dict_find(iter, MESSAGE_KEY_WindDir))) { prv_copy_str(d->wind_dir, sizeof(d->wind_dir), t); }
  if ((t = dict_find(iter, MESSAGE_KEY_Humidity))) { d->humidity = t->value->int32; }
  if ((t = dict_find(iter, MESSAGE_KEY_DewPoint))) { d->dew_point = t->value->int32; }
  if ((t = dict_find(iter, MESSAGE_KEY_UV))) { d->uv = t->value->int32; }
  if ((t = dict_find(iter, MESSAGE_KEY_UVMax))) { d->uv_max = t->value->int32; }
  if ((t = dict_find(iter, MESSAGE_KEY_AQI))) { d->aqi = t->value->int32; }
  if ((t = dict_find(iter, MESSAGE_KEY_Sunrise))) { prv_copy_str(d->sunrise, sizeof(d->sunrise), t); }
  if ((t = dict_find(iter, MESSAGE_KEY_Sunset))) { prv_copy_str(d->sunset, sizeof(d->sunset), t); }
  if ((t = dict_find(iter, MESSAGE_KEY_LocationName))) { prv_copy_str(d->location_name, sizeof(d->location_name), t); }
  if ((t = dict_find(iter, MESSAGE_KEY_RainAlertMinutes))) { d->rain_alert_min = t->value->int32; }
  if ((t = dict_find(iter, MESSAGE_KEY_Units))) { d->units = (Units)t->value->int32; }
  // Deliberately NOT nested under Units, and with no derive-from-units
  // fallback. A Clay save arrives through this same handler carrying Units but
  // NOT WindUnits — WindUnits is not a Clay key; the Clay control is
  // WindSpeedUnit ("auto"/"mph"/...), which index.js resolves to this integer
  // itself. A fallback under Units would therefore recompute the wind unit from
  // the temperature system on every settings save and stamp an explicit m/s
  // choice back to KMH.
  //
  // The invariant instead: wind_units is written only by the payload carrying
  // the wind numbers it describes. Absent key => keep what we had.
  //
  // Clamped here, once, at the choke point, so every consumer can index a
  // 3-entry table with the raw value and none needs its own bounds check.
  if ((t = dict_find(iter, MESSAGE_KEY_WindUnits))) {
    int32_t wu = t->value->int32;
    d->wind_units = (wu < 0 || wu > WIND_UNITS_MS) ? WIND_UNITS_MPH
                                                   : (uint8_t)wu;
  }
  // WBGT arrives as tenths of degC, or -32768 when the phone could not compute
  // it (a missing irradiance field — see wbgt.js). The key is sent on EVERY
  // payload precisely so a previously-good reading cannot persist as though it
  // were current: an absent key keeps the old value, and for a safety reading
  // that is the wrong default. Clearing the flag on the sentinel is what makes
  // "refuse to draw" hold across a partial API response.
  if ((t = dict_find(iter, MESSAGE_KEY_Wbgt))) {
    int32_t v = t->value->int32;
    if (v == -32768 || v < -500 || v > 800) {
      d->wbgt_valid = 0;
      d->wbgt_c10 = 0;
    } else {
      d->wbgt_c10 = (int16_t)v;
      d->wbgt_valid = 1;
    }
  }
  if ((t = dict_find(iter, MESSAGE_KEY_LastUpdated))) {
    // PKJS sends the fetch's unix-second timestamp; anything < 100000 is a
    // sentinel echo, not a real time — use the device clock instead.
    uint32_t v = (uint32_t)t->value->int32;
    d->last_updated = (v >= 100000U) ? v : (uint32_t)time(NULL);
    got_anything = true;
  }

  uint32_t hour_label_keys[6] = {
    MESSAGE_KEY_Hour1Label, MESSAGE_KEY_Hour2Label, MESSAGE_KEY_Hour3Label,
    MESSAGE_KEY_Hour4Label, MESSAGE_KEY_Hour5Label, MESSAGE_KEY_Hour6Label
  };
  uint32_t hour_temp_keys[6] = {
    MESSAGE_KEY_Hour1Temp, MESSAGE_KEY_Hour2Temp, MESSAGE_KEY_Hour3Temp,
    MESSAGE_KEY_Hour4Temp, MESSAGE_KEY_Hour5Temp, MESSAGE_KEY_Hour6Temp
  };
  uint32_t hour_cond_keys[6] = {
    MESSAGE_KEY_Hour1Cond, MESSAGE_KEY_Hour2Cond, MESSAGE_KEY_Hour3Cond,
    MESSAGE_KEY_Hour4Cond, MESSAGE_KEY_Hour5Cond, MESSAGE_KEY_Hour6Cond
  };
  uint32_t hour_pop_keys[6] = {
    MESSAGE_KEY_Hour1Pop, MESSAGE_KEY_Hour2Pop, MESSAGE_KEY_Hour3Pop,
    MESSAGE_KEY_Hour4Pop, MESSAGE_KEY_Hour5Pop, MESSAGE_KEY_Hour6Pop
  };
  for (int i = 0; i < 6; i++) {
    if ((t = dict_find(iter, hour_label_keys[i]))) {
      prv_copy_str(d->hours_label[i], sizeof(d->hours_label[i]), t);
    }
    if ((t = dict_find(iter, hour_temp_keys[i]))) d->hours_temp[i] = t->value->int32;
    if ((t = dict_find(iter, hour_cond_keys[i]))) d->hours_cond[i] = (WeatherCondition)t->value->int32;
    if ((t = dict_find(iter, hour_pop_keys[i]))) d->hours_pop[i] = (uint8_t)t->value->int32;
  }

  uint32_t day_label_keys[5] = {
    MESSAGE_KEY_Day0Label, MESSAGE_KEY_Day1Label, MESSAGE_KEY_Day2Label,
    MESSAGE_KEY_Day3Label, MESSAGE_KEY_Day4Label
  };
  uint32_t day_high_keys[5] = {
    MESSAGE_KEY_Day0High, MESSAGE_KEY_Day1High, MESSAGE_KEY_Day2High,
    MESSAGE_KEY_Day3High, MESSAGE_KEY_Day4High
  };
  uint32_t day_low_keys[5] = {
    MESSAGE_KEY_Day0Low, MESSAGE_KEY_Day1Low, MESSAGE_KEY_Day2Low,
    MESSAGE_KEY_Day3Low, MESSAGE_KEY_Day4Low
  };
  uint32_t day_cond_keys[5] = {
    MESSAGE_KEY_Day0Cond, MESSAGE_KEY_Day1Cond, MESSAGE_KEY_Day2Cond,
    MESSAGE_KEY_Day3Cond, MESSAGE_KEY_Day4Cond
  };
  for (int i = 0; i < 5; i++) {
    if ((t = dict_find(iter, day_label_keys[i]))) {
      prv_copy_str(d->days_label[i], sizeof(d->days_label[i]), t);
    }
    if ((t = dict_find(iter, day_high_keys[i]))) d->days_high[i] = t->value->int32;
    if ((t = dict_find(iter, day_low_keys[i])))  d->days_low[i]  = t->value->int32;
    if ((t = dict_find(iter, day_cond_keys[i]))) d->days_cond[i] = (WeatherCondition)t->value->int32;
  }

  if ((t = dict_find(iter, MESSAGE_KEY_MoonPhase))) d->moon_phase = (uint8_t)t->value->int32;
  if ((t = dict_find(iter, MESSAGE_KEY_MoonIllum))) d->moon_illum = (uint8_t)t->value->int32;
  if ((t = dict_find(iter, MESSAGE_KEY_MoonName1))) { prv_copy_str(d->moon_name1, sizeof(d->moon_name1), t); }
  if ((t = dict_find(iter, MESSAGE_KEY_MoonName2))) { prv_copy_str(d->moon_name2, sizeof(d->moon_name2), t); }

  if (got_anything) {
    d->valid = true;
    prv_save_cache();
    anim_kick();  // fresh data: wake the hero icon for another window
  }
  if ((got_anything || config_changed) && s_update_cb) {
    s_update_cb();
  }
}

static void prv_inbox_dropped(AppMessageResult reason, void *context) {
  APP_LOG(APP_LOG_LEVEL_WARNING, "AppMessage dropped: %d", (int)reason);
}

void comm_request_refresh(void) {
  DictionaryIterator *iter;
  if (app_message_outbox_begin(&iter) != APP_MSG_OK) return;
  // Sentinel to trigger a PKJS fetch, plus the watch's clock style so the
  // "Match watch" time format works (PKJS does all time formatting).
  dict_write_uint8(iter, MESSAGE_KEY_LastUpdated, 1);
  dict_write_uint8(iter, MESSAGE_KEY_ClockIs24h, clock_is_24h_style() ? 1 : 0);
  dict_write_end(iter);
  app_message_outbox_send();
  s_last_request = (uint32_t)time(NULL);
}

// One-shot retry when the refresh-sentinel send fails (typically PKJS not
// up yet at the 750ms initial request) — the app's exact pattern.
static bool s_refresh_retry_done = false;

static void prv_refresh_retry(void *ctx) {
  (void)ctx;
  APP_LOG(APP_LOG_LEVEL_INFO, "Refresh sentinel send failed, retrying once");
  comm_request_refresh();
}

static void prv_outbox_failed(DictionaryIterator *iter, AppMessageResult reason,
                              void *context) {
  (void)reason; (void)context;
  if (s_refresh_retry_done) return;
  if (!iter || !dict_find(iter, MESSAGE_KEY_LastUpdated)) return;
  s_refresh_retry_done = true;  // per-launch: one retry, never a loop
  app_timer_register(2000, prv_refresh_retry, NULL);
}

void comm_check_staleness(void) {
  WeatherData *d = weather_data_get();
  if (prv_secs_since(s_last_request) < REQUEST_COOLDOWN_SECS) return;
  if (!d->valid || d->last_updated == 0 ||
      prv_secs_since(d->last_updated) > STALE_REFETCH_SECS) {
    comm_request_refresh();
  }
}

// True when the on-screen data is old enough that the face should surface the
// "last updated" pill (same threshold as the refetch trigger), or when we have
// never received a real update. Lets the resting face keep a clean bottom while
// data is fresh and only flag staleness when it matters.
bool comm_data_is_stale(void) {
  WeatherData *d = weather_data_get();
  if (!d->valid || d->last_updated == 0) return true;
  return prv_secs_since(d->last_updated) > STALE_REFETCH_SECS;
}

static void prv_initial_refresh(void *ctx) {
  (void)ctx;
  WeatherData *d = weather_data_get();
  if (d->valid && d->last_updated != 0 &&
      prv_secs_since(d->last_updated) < LAUNCH_REFRESH_SECS) {
    return;  // cache fresh enough
  }
  comm_request_refresh();
}

void comm_load_cache(void) {
  // The pre-fix single-key cache. It can only ever be the truncated 256-byte
  // stub described above, so there is nothing to migrate — just reclaim the
  // quota. Deleting a key that does not exist is a no-op, so this is safe to
  // run on every launch and self-heals a watch at any version.
  persist_delete(PERSIST_KEY_CACHE_LEGACY);

  // Measure EVERY chunk before reading ANY of them. A partial read would leave
  // the head of WeatherData holding cached bytes and the tail holding whatever
  // was there before — including `valid` and unterminated strings, which the
  // face then formats and parses. Checking first means a rejected cache leaves
  // the struct exactly as the caller set it up.
  for (uint32_t i = 0; i < CACHE_CHUNKS; ++i) {
    if (persist_get_size(PERSIST_KEY_CACHE_BASE + i) != (int)prv_chunk_size(i)) {
      prv_cache_delete();
      return;
    }
  }

  WeatherData *d = weather_data_get();
  uint8_t *dst = (uint8_t *)d;
  for (uint32_t i = 0; i < CACHE_CHUNKS; ++i) {
    size_t n = prv_chunk_size(i);
    if (persist_read_data(PERSIST_KEY_CACHE_BASE + i, dst, n) != (int)n) {
      // Sizes checked out a moment ago, so this is a storage fault rather than
      // a layout change. The struct is already part-overwritten; the only safe
      // state left is the honest empty one.
      prv_cache_delete();
      weather_data_init_mock();
      return;
    }
    dst += n;
  }

  // Deliberately NO s_update_cb() here. It used to fire on the initial load,
  // which (a) duplicated the prv_apply_ambient/prv_banner_reconcile calls
  // main.c makes right after this returns, (b) ran prv_apply_ambient BEFORE
  // prv_night_flag_load(), which that function's own comment says must come
  // first, and (c) drove face_state_on_data() — the rain-alert edge detector —
  // from inside init, where face_state_init has not run yet. face_state_init
  // now seeds its own baseline from whatever this left in the struct.
}

void comm_set_update_callback(CommUpdateCb cb) { s_update_cb = cb; }

void comm_init(void) {
  app_message_register_inbox_received(prv_inbox_received);
  app_message_register_inbox_dropped(prv_inbox_dropped);
  app_message_register_outbox_failed(prv_outbox_failed);
  app_message_open(1024, 256);
  // Refresh-on-open after a short delay so AppMessage is fully open first.
  app_timer_register(750, prv_initial_refresh, NULL);
}

void comm_deinit(void) {
  app_message_deregister_callbacks();
}
