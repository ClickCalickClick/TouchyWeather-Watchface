## Project Overview

TouchyWeather Face — a Pebble **watch face** (`watchface: true`) in C,
companion to the TouchyWeather watchapp at `../TouchyWeather`. Shares that
app's design system: `theme.c`, `ui.c`, `icons.c`, `weather_data.c` started as
verbatim copies. They have since DIVERGED — the face stripped Big Mode out of
`ui.c`/`theme.c` (font tiers, high-contrast accents, the taller status banner)
and dropped `icon_draw_battery` — so `diff -q` is no longer the sync audit;
read the diff before porting anything either way. To enlarge type for
readability, edit `face_fonts.c` (the sanctioned face-only font ramp), NOT
`ui.c`.

## Supported Platforms

basalt, chalk, diorite, emery, flint, gabbro (no aplite — same as the app).

## Commands

```bash
pebble build
pebble install --emulator emery --vnc
pebble screenshot --emulator emery --vnc --no-open screenshot.png
pebble emu-tap --emulator emery --vnc          # simulate a nudge (accel tap)
pebble emu-set-time --emulator emery --vnc 12:00:00
pebble emu-set-timeline-quick-view --emulator emery --vnc on
pebble logs --emulator emery --vnc
```

Always add `--vnc` to emulator commands (headless-safe). After UI changes,
screenshot and inspect before declaring success.

Send test config/data (keys are numeric; look them up in `build/appinfo.json`
appKeys). Use ONE `--int` flag with multiple pairs — repeated `--int` flags
silently drop earlier ones. Sends occasionally fail silently right after
`emu-set-time`; retry once if the screen doesn't change:

```bash
pebble send-app-message --emulator emery --vnc --int 10000=1 10032=20
```

## Architecture

Single full-screen Layer; `main.c`'s update proc dispatches on
`face_state_mode()`:

- `face_state.c` — CLOCK / PEEK(page) / OVERLAY state machine; nudge deck with
  resume (a nudge from the clock continues after the last-shown page via
  `s_deck_pos`, wrapping — it doesn't restart at page 1 after the idle return),
  7s idle return, 10s auto-rotate timer, rain auto-peek (edge-triggered;
  enters on the data-arrival redraw, exits on the minute tick after a ≥30s
  hold — no timer of its own, and any nudge cancels the tick-return; skipped
  entirely in AUTO_ROTATE and in OFF, which promises a clock and nothing else).
  `face_state_init` seeds the edge detector's baseline from the data already
  loaded — a face restarts on every app return, so an unseeded baseline makes
  any standing alert read as a fresh edge. Note
  the peek-page toggles only apply to Nudge Deck / Auto-rotate modes; Single
  peek opens the ONE view `settings_get_single_peek_view()` names (the dense
  `pages/overlay.c` by default, or any single peek page) and Off ignores them —
  the Clay page greys the toggles out for those modes and greys the
  Single-peek picker out for the others (`face_preview.js`). A fixed single
  peek draws no deck dots (main.c) — there is nowhere to page to.
- `gesture.c` — accel-tap nudge; full touch handler compiled out behind
  `ENABLE_TOUCH 0` (touch_service is watchapp-only on current firmware;
  `TOUCH_SPIKE 1` turns on event logging for hardware tests)
- `face_layout.c` — the resting face's flow solver (pure geometry: measure the
  active rows, stack them with elastic gaps, centre vertically, chord-clamp each
  row's width on round). Row heights are the glyphs' INK heights (the fonts'
  top-side leading is dead space and is drawn back in by clock_zone.c's per-row
  rises), so a symmetric solve yields equal top/bottom margins — that is what
  keeps the face centred rather than top-heavy. `face_layout_solve` centres in
  the whole rect it is given — the face has no out-of-flow chrome left (the
  battery glyph, which used to claim a `top_reserve` band, is gone; the charge
  level is a complication now), so the solve takes no reserve argument.
  Owns `face_layout_min_core_h(void)`, which main.c's Quick View cascade uses.
  (It took a `big_mode` argument until v1.3 retired Big Mode; the file stays
  settings-free.) There is no longer a per-class anchor table to keep in
  lockstep. Rows: TIME · DATE · COMPS · WEATHER · BADGES · UPDATED.
  `face_layout_band_w(bounds, y, h)` is the reusable chord solver — any
  full-screen drawer on a round class should clamp each row through it rather
  than a flat margin (`update_notes.c` does).
- `clock_zone.c` — resting face: builds the row list, measures each tier, and
  draws every row. Two readings on the complication line draw as ONE centred
  group split by a hairline rule ("FEELS 75° | 12 MPH"), measured so the rule
  lands between the glyphs and each reading keeps its own accent colour; a pair
  too wide for the row falls back to the old half-and-half split, whose
  per-side ellipsis is what keeps it inside a narrow chord. The XL-promotion probe measures the **settled** stack (row
  presence as if the data were fresh — `prv_badge_resolves(assume_fresh)` /
  `prv_status_row_settled`), NOT the rows on screen: the first ~2s after a cold
  launch are stale, and sizing the tier to that transient stack flashed the XL
  face on every launch. Drawn rows keep the real stale-gated presences (the
  unconditional `prv_fill_rows` refill after the tier pick — everything
  downstream must see them). After the solve, a **promoted chord guard**
  re-checks that the solved TIME row spans `m.time_w`; if a taller-than-settled
  stack lifted the XL clock into a chord it can't span (round only), it demotes
  to base and redoes shed+solve — a clipped clock is worse than a smaller one.
  Also owns the status pill (its own drawer, NOT ui.c's
  bottom-anchored banner, which the PEEK/OVERLAY modes still use) and a local
  copy of ui.c's `prv_format_ago` — keep the two in sync. When the stack still
  overflows (a Quick View band), it sheds optional rows bottom-up — but
  **status-last during a rain alert** so the warning survives. TIME/
  DATE/COMPS reserve ink heights and draw with a matching rise
  (`face_font_clock_ink_h`/`_rise`, `FZ_DATE_INK_H`/`FZ_DATE_RISE`,
  `FZ_COMP_INK_H`/`prv_comp_rise`). Every row is a flow row — there is no
  out-of-flow chrome and no top reserve.
- `face_fonts.c` — face-only font ramp over the shared `ui_font_*` roles:
  enlarges type a tier on the large screen classes (emery/gabbro), falls
  through to `ui_font_*` on the tight small classes, and keeps Big Mode ≥ the
  enlarged normal path. Enlarge readability here, never in the shared `ui.c`.
  `face_font_label_big(bool)` is the explicit-tier label accessor the overflow
  ladder uses to draw a demoted chrome row at the normal tier while Big Mode is
  still on (the settings-driven `face_font_label()` can't express that).
  Owns the promoted XL clock tier: `face_font_clock_xl()` lazy-loads a bundled
  custom OFL numeral (Chakra Petch Bold, `resources/fonts/`, subset via
  `characterRegex "[0-9:]"` — digits + colon only, no ° / minus, so it must
  never be reused for temps without widening the subset) into one static
  handle the first time the flow promotes the clock. One size per screen class
  (`FONT_CLOCK_XL_48/52/56/64` in package.json, scoped by `targetPlatforms`);
  `face_fonts_deinit()` unloads it and is called from main.c's `prv_deinit`.
  This is the repo's only custom font — that whole lifetime lives here.
  `face_weather_tier()` is the "Large clock" setting's whole mechanism: under
  `CLOCK_EMPHASIS_LARGE` a promoted clock keeps its weather row at the BASE
  tier, so `m.weather_h` falls and the solver's own fit test starts passing on
  stacks it previously failed. The setting never forces a tier — the clock is
  still promoted only where it provably fits, so it cannot clip, and worst case
  it is a no-op. Two traps: the row's height is set by the ICON (58-60px at
  promoted, against a 46px temp), so demoting only the fonts changes nothing;
  and `prv_measure`'s `temp_h`/`hilo_line_h` come from `#define`s rather than
  fonts, so they must apply `face_weather_tier` by hand.
- `pages/` — peek pages, each `(GContext *ctx, GRect bounds)` like the
  app's cards; `overlay.c` is the single-peek grid
- `comm.c` — trimmed app pipeline: inbox parse, chunked persist cache (402+),
  refresh sentinel, minute-tick staleness refetch (no wakeups needed —
  a face's PKJS runs while the face is active). PKJS re-pushes the stored
  Clay settings on EVERY launch (and retries failed saves): a config save is
  one AppMessage with no queue, so a drop used to desync phone and watch
  forever — which presents as "the toggle doesn't work". Consequence: config
  arrives on every launch, not only on saves, so everything downstream of a
  config write must stay idempotent (night mode re-asserts, apply_mode
  reconciles, slot dedup is draw-time).
  Refresh cadence: **30 min** on both paths — `LAUNCH_REFRESH_SECS` (checked
  750ms after launch, i.e. on every return from an app) and
  `STALE_REFETCH_SECS` (minute tick), with a 60s `REQUEST_COOLDOWN_SECS` floor.
  `index.js`'s `FETCH_FRESH_MS` mirrors the launch figure and **must move with
  it** — that guard is on the PKJS `ready` path, which runs every launch
  independently of what the watch asks for, so a smaller value there silently
  overrides the C constant. Every elapsed-time test goes through
  `prv_secs_since`, which clamps a future timestamp to 0: `last_updated` is the
  PHONE's clock and `now` is the WATCH's, and plain unsigned subtraction turns a
  one-second lead into 4.29 billion — which reads as "ancient" and refetches on
  every launch. Both `prv_format_ago` copies already guard this.
- `weather_data.c` — the one `WeatherData`. It starts empty, never with sample
  values, and nothing may draw a field while `weather_data_has_reading()` is
  false (a zeroed struct reads as 0°, sunny, AQI "GOOD"). `main.c` guards every
  peek page and the overlay in one place; `clock_zone.c` guards the resting
  face (weather row, slots, compact line). To see that state, launch a wiped
  emulator with location refused.
- `settings.c` — face settings. Big Mode is GONE (v1.3): the flow layout
  already grows the type as slots are switched off, which is what it was for.
  Retired persist keys are deleted at init (24 battery glyph, 26 Big Mode).
  Also latches `settings_is_fresh_install()` as the FIRST statement of
  `settings_init` — `prv_migrate_badges` writes keys 29/31/32/33
  unconditionally on first run, so after that point every watch looks like an
  upgrade and the probe is worthless. Anything needing "has this watch run
  before?" must read the latch, never re-probe.
- `update_notes.c` — the show-once "New on the horizon" card, ported from the
  watchapp's `update_notes.c`. Same look (sun, headline, dotted `····v1.3.0····`
  divider, accent-marked bullets), different machinery: the app pushes a Window,
  scrolls it and dismisses on BACK, none of which a watchface has. Here it is a
  `FACE_UPDATE_NOTES` mode drawn into the root layer, dismissed by a nudge on
  ANY axis (gesture.c bypasses the nudge-input filter while the card is up — a
  flick the hardware misreads as Z must still work), with the peek idle timer
  as the net. Nothing scrolls, so the body runs a fallback
  ladder — normal font, then the small font, then drop the tail into "+N more"
  — and clamps every row through `face_layout_band_w`. Copy comes from
  `CHANGELOG.md` via the build (see below); the fresh-install welcome is a
  `#define` in the file. Deliberately draws a STATIC sun: the app's private
  10 Hz timer breaks the battery rules, and `anim_kick()`'s 8s window would
  freeze it mid-read. Trigger and persist write both live in
  `update_notes_maybe_show()` — putting them in the draw path (to survive a
  Quick View stealing the showing) crashed chalk.

Four complication slots share one menu (`ComplicationSlot`): line 1 / line 2
draw as text under the date, badge 1 / badge 2 as coloured pills. Steps is
line-only — it cannot fit a pill on the small classes. Each badge has an opt-in
"only when notable" filter; upgrading users inherit it ON, which reproduces the
pre-v1.2 automatic rain/UV badges exactly (see `prv_migrate_badges`).

No reading may sit in two slots at once: the Clay pickers disable an option
another slot already holds (`face_preview.js`), and the watch de-duplicates at
DRAW time (`prv_badge_slots` / `prv_build_comp_line`) so a config saved before
that rule renders once instead of twice. Draw-time, not storage — freeing the
other slot brings the setting straight back.

`COMPLICATION_BATTERY` is the odd one out: watch state, not weather. It
replaced the v1.2 always-on battery glyph (`BatteryDisplay`, its top-band
reserve and `icon_draw_battery` are all deleted), so it draws only where the
user puts it, and it is exempt from the badge staleness gate — a stale forecast
says nothing about the charge. Its "notable" rule (≤20%, or charging) is
exactly the old `BATTERY_WHEN_LOW` behaviour, so a user who wants the old face
sets a badge to Battery + only-when-notable. There is deliberately NO
migration: nothing appears unless they ask for it.

Persist keys: 1 theme (theme.c) · 10–29 settings (24 and 26 retired + deleted
at init, 29 = badge 1) · 30 RETIRED single-key weather cache (deleted at init) ·
31–36 settings continued (badge 2,
both notable flags, UpdatedDisplay, SinglePeekView, ClockEmphasis) · 200 legacy theme
(migrate-then-deleted in theme.c) · **400 last-seen update-notes version**
(update_notes.c) · **401 night-theme-override applied** (main.c) · **402–403
weather cache chunks** (comm.c; the count derives from `sizeof(WeatherData)` and
is `_Static_assert`ed to stay inside 402–409).

`persist_write_data` caps every value at `PERSIST_DATA_MAX_LENGTH` (**256
bytes**) and `sizeof(WeatherData)` is 448, which is why the cache is chunked.
The single-key version at 30 did not fail loudly — it wrote 256 bytes, RETURNED
256, and the return was discarded; the next launch measured 256 against 448 and
correctly rejected it. Net effect through v1.5: the face had NO cache, started
from `weather_data_init_mock()` on every launch, refetched on every launch
because `last_updated` was always 0, and ran the rain-alert edge detector
against mock data — which is what threw the hourly page up on every return from
an app, gestures off or not. **Always check `persist_write_data`'s return.** The
sibling app at `../TouchyWeather` still has the same 480-byte single-key write.

Key 401 exists because `theme_set` persists the theme but the "this dark theme
is *ours*" flag used to be a RAM-only static — and a watchface restarts every
time the user opens an app and comes back. The second night-time launch read
back the forced dark theme, saw a clear flag, re-entered the "night starts"
branch and recorded DARK as the user's *day* theme, destroying their real
preference; sunrise then "restored" dark forever. Any state that pairs with a
persisted value has to be persisted too. `prv_apply_ambient` additionally
refuses to record DARK as a day theme, which is belt-and-braces for the same
failure and covers upgrading mid-night when 401 is still absent.

The flag alone is not enough to decide whether to force dark, though, because
it is not the theme's only writer: a Clay save sends the WHOLE dict, so
`comm.c` runs `theme_set(user_theme)` on every save and a save at night turned
the face light. The latch was already spent and the restore branch needs
`!want_night`, so neither fired and night mode stayed cancelled until sunrise.
`prv_apply_ambient` therefore also re-asserts when `theme_get() != THEME_DARK`,
which makes it idempotent — it self-corrects from any state instead of assuming
the latch was the last writer. The flag's job is narrower than it looks: it only
records that a restore is owed at sunrise.

Key 30 sat inside the settings range — never reuse it, and never *bump* it.
An older comment told you to bump it on every WeatherData layout change, the
app's habit; that is now actively dangerous, because 31 is badge 2 and 32–35
are settings, so a bump aliases a user's setting to a weather blob. The real
guard is `comm_load_cache` rejecting any blob whose size doesn't match the
struct. **400–409 is reserved** for out-of-band state like this — put new
non-setting keys there, not at the top of the packed low range.

## Battery rules (enforce when adding timers)

At rest the face wakes once per minute (tick). Every AppTimer must be
conditional and self-cancelling: anim 10Hz only inside the 8s post-`anim_kick()`
window; idle-return only in PEEK/OVERLAY/UPDATE_NOTES; rotate 10s only in
AUTO_ROTATE mode. The RAIN/UPDATED pill alternation owns NO timer — it flips on
the minute tick, having originally been a repeating 4s AppTimer at ~900
wakeups/hour for the length of an alert.

**Weigh a timer by its repeat rate, not its existence.** v1.3.1 also moved the
rain auto-peek's return onto the tick; that half was reverted. The idle-return
timer is ONE-SHOT and self-nulling, so it cost one wakeup per rain-alert edge
(~0.3% of a day's wakeups), while the tick-return left an unrequested page on
screen for 30-90s instead of 10s — measured at 81s on emery, then 10s again
after the revert. The repeating banner flip was the real offender; the one-shot
peek return was always within the rules above and is back on `prv_arm_idle`.

The update-notes card adds NO timer — it reuses the idle-return one (10s),
which is why its sun is static. In AUTO_ROTATE only, the rotate and idle timers
overlap for ≤10s once per release; `prv_rotate_fired` skips its beat while the
card is up rather than tearing the cadence down, so the deck resumes on
dismissal.

## Adding a FaceMode

`FaceMode` has no count sentinel and both consumers in `main.c` are if/else
chains, so a new value silently falls into the PEEK/OVERLAY branch. Four sites
in `face_state.c` also overwrite `s_mode` out from under a new mode and each
needs a guard (`prv_notes_up()` is the existing example): `prv_nudge_deck`
(its else-branch assumes a peek is up and never assigns `s_mode`),
`prv_rotate_fired` (unconditional, every 10s), `face_state_apply_mode` (runs on
EVERY weather payload via `face_state_on_data`, and comm fires one ~750ms after
launch), and the direct-navigation entry points. `face_state_on_nudge` drops
nudges for AUTO_ROTATE/OFF, so anything wanting nudge-to-dismiss in all four
gesture modes must intercept *before* that switch.

## messageKeys discipline

Every key in the PKJS payload MUST exist in `package.json` messageKeys or
the entire `Pebble.sendAppMessage` fails. Check `pebble logs` for send
errors after touching either side.

**The list is APPEND-ONLY.** Keys are numbered by POSITION (10000 + index), so
inserting or removing one renumbers every key after it — and `pebble build`
does not reliably regenerate `build/js/message_keys.json` when package.json
changes. When the phone's map and the watch's header drift, every setting is
applied to the NEXT setting's key: the config still saves, nothing logs an
error, and the failures look like unrelated UI bugs. This actually shipped —
removing `BatteryDisplay` mid-list made the Big Mode toggle write into `Temp`
(the face showed 1°), sent Line 2 to a dead legacy key, and turned Badge 2's
value into Badge 1's "only when notable" flag.

So: retire a setting by renaming its slot to `Retired<Name>` (see
`RetiredBatteryDisplay`, `RetiredBigMode`) and add new keys at the END. After
ANY messageKeys edit, `rm -rf build && pebble build`, then:

```bash
node tools/check-message-keys.js   # phone map vs watch header vs package.json
node tools/audit-settings.js       # every Clay item -> the C setter that runs it
```

## Releasing (CHANGELOG.md drives the version)

`wscript`'s `generate_version_header` parses the top `## x.y.z` block of
`CHANGELOG.md` into the gitignored `src/c/version_gen.h` on every build:
`APP_VERSION_CODE` (major*10000 + minor*100 + patch), `APP_VERSION_LABEL`,
`APP_HAS_UPDATE_NOTES` and `APP_UPDATE_NOTES`. That code is what the show-once
card compares against persist key 400, so **the CHANGELOG is the version source
of truth** — not `package.json`, which is only cross-checked (a mismatch warns).
Nothing else reaches C: `PBL_APP_INFO` is a compile error on the modern SDK,
and `__pbl_app_info.process_version` omits the semver patch entirely.

So a release is: add a `## x.y.z` block at the top of `CHANGELOG.md`, bump
`package.json`, rebuild. The build **fails** if the top entry isn't strictly
greater than the one below it, and warns past 4 bullets or 34 characters
(the card cannot scroll — see the CHANGELOG's own header for the budget).
A block with no bullets is a silent release: no card, version still recorded.
