# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## What this is

Pebblescout (formerly PebblNS; branch `nightscout`) displays the current Nightscout glucose reading on a Pebble Time 2
(`emery`, 200x228). It is the Nightscout-only sibling of PebblAPS (branches `main` /
`update-25-08`), with the same screen and the same wire keys but **no Android companion and no
AndroidAPS dependency**.

```
Nightscout ──HTTPS──▶ PebbleKit JS (in the Pebble app) ──BT──▶ watchapp
```

- `watchapp/src/c/main.c` — the watchapp (not a watchface). Shared ancestry with PebblAPS's
  `main.c`; keep the two comparable where they don't have a reason to differ.
- `watchapp/src/c/round_main.h` — the main screen on a round watch (`gabbro`), included by `main.c`. See
  `docs/ROUND.md`. `round_rim.h` is its optional graph round the rim (`CFG_GRAPH_RIM`). Round has no details screen, and gets the lists by `PBL_IF_ROUND_ELSE` in `main.c`.
- `watchapp/src/pkjs/` — the data source. `model.js` (pure, Node-testable), `nightscout.js`
  (XHR client), `index.js` (Clay, polling, send queue), `config.js` (Clay page).
- `watchapp/src/c/text.h` and `watchapp/src/pkjs/i18n.js` — every shown word, in seven languages. Never
  draw a literal: use `tr()` and `ui_font()`, and give a new settings label or `sendStatus` text its
  translation (`i18n.test.js` fails without). Size buffers for two bytes a letter (three in Chinese and Japanese). After
  changing Chinese or Japanese text run `tools/gen_cjk_fonts.py`, which cuts their fonts to the characters used.
  The plugin's text stays English, as other faces have only the watch's Latin fonts. `CFG_LANGUAGE` (75) is sent resolved, never as "automatic".
- `watchapp/src/plugin/` — a Pebble plugin (mobile app 2.0.0+) in the same PBW, offering readings to
  other watchfaces. `readings.js` is pure; `plugin.js` is the handler.
- `watchapp/test/` — Node tests for the model, fetch cycle, readings and bundled plugin, with
  hand-written fixtures.
- `README.md` is the short user page; details are in `docs/REFERENCE.md`.

The name on the watch is `Pebblescout`; "Pebblescout (Nightscout standalone app)" is the full title,
for search. The UUID is unchanged from PebblNS, and `PBLNS_DEMO` keeps its name.

This is a display convenience, not a medical device. Behaviour that prevents an old reading from
looking current (the `STALE` greying, the graph's gap handling, the prediction divider, `--` for
an unknown delta) is a safety property, not styling — don't "simplify" it away.

## Commands

Watchapp (Pebble SDK does **not** run on Windows — use WSL):

```bash
cd watchapp
pebble build                      # release
PBLNS_DEMO=1 pebble build         # emulator build with the sample-data cycler
pebble install --emulator emery
pebble clean                      # needed after any messageKeys change (cached generated header)
```

Model tests run from Windows or WSL (Node 18+). Note the glob — newer Node treats a bare directory
argument as a file:

```bash
node --test watchapp/test/*.test.js
```

GitHub Actions (`.github/workflows/build.yml`) tests and builds every pull request. **Merging a new `version`
to main publishes it on GitHub and in the Pebble store**, so raise it only for a release; see "Releasing" in
`docs/REFERENCE.md`.

`PBLNS_DEMO` is compiled out entirely when unset. Never ship a demo build. In demo mode: UP cycles
in-range → low → high → stale (+status footer) → mmol (no delta, negative IOB) → CGM-only →
empty; DOWN clears to the waiting screen, a second press adds a status line; long-press SELECT
toggles the graph; long-press DOWN opens the details screen, where a short DOWN moves on to the
insulin and carb lists (UP or BACK returns; on a list, UP/DOWN page it first); long-press UP steps the
pull-to-refresh badge through half-pulled, armed and hidden (there is no touch to drag it), and a
short UP also answers a pending pull with the tick. The emulator's pypkjs runs the real JS too, so a demo build with no URL
configured will receive `STATUS_TEXT "Set Nightscout URL"` on top of the demo state — expected.

`pebble send-app-message --emulator emery --app-uuid 885eb480-369f-4825-9836-d9111257742d
--int 0=222 3=1700000000` injects an arbitrary dictionary; it is also the quickest way to flip
display settings (`--int 41=0 42=0`). The `--app-uuid` is required or the message is silently
dropped, and all keys of a type go after **one** `--int` — repeating the flag keeps only the last.

JS must be **ES5** (`var`, no arrow functions, template literals or `let`): PebbleKit JS runtimes
are not reliably ES2015+. `model.js` must not touch Pebble globals, XHR or localStorage, or the
tests can't load it.

## Wire protocol — the one cross-cutting invariant

Keys are declared only in `watchapp/package.json` → `pebble.messageKeys` (generates
`MESSAGE_KEY_*` in C; JS uses the names). Numbers are **frozen** and kept identical to PebblAPS
for every key the two share. 13 and 15 are retired, 17–21 reserved for PebblAPS's phase-2 command
block — never reuse them.

This branch **defines key 36** (`BOLUS_HISTORY`), which PebblAPS only reserves: same 24-bucket
grid as `BG_HISTORY`, `0` = none, otherwise `U × 10 = value`, summed per bucket, capped at 255.
37 `SMB_HISTORY` is the same for SMBs. If PebblAPS phase 2 implements 36 differently, that is a
deliberate divergence and should be recorded on both branches. New here: 38 `STATUS_TEXT`, and
39/40 `CFG_NS_URL`/`CFG_NS_TOKEN`, which are **phone-only** — `index.js` sends the watch only the
settings listed in `WATCH_TOGGLES` / `WATCH_NUMBERS`, so the token never reaches watch flash. Keep it that way. 41–46
are display toggles (`CFG_SHOW_TIME`, `_TREATMENT_ROW`, `_LOOP_ROW`, `_PUMP`, `_BOLUSES`,
`_PREDICTIONS`), handled by the `toggles[]` table in `handle_settings_message`, as is 59
`CFG_ANIMATIONS` (`Settings.animations`, default on), 63 `CFG_BACK_CLOSES` (`Settings.back_closes`, default
off), 64 `CFG_GRAPH_LINE` (default off), 65 `CFG_GRAPH_LINE_ROUND` (the same switch on a round watch, default on)
and 66 `CFG_GRAPH_RIM` (default off). 67–70 `CFG_SCREEN_1`–`_4` are the screens after the main one, by position (`ScreenId`,
0 = none; `Settings.screens`), and 71–73 `CFG_SCREEN_ROUND_1`–`_3` the same for a round watch, which has no
details screen. 74 `CFG_ONE_PAGE` (default off) keeps each list to its first page. The line only ever joins neighbouring buckets, never across a gap.
61/62 `CFG_RANGE_LOW`/`_HIGH` are
phone-only too: `model.resolveRange()` turns them, Nightscout's thresholds and the 5.0-9.0 default into
`LOW_MGDL`/`HIGH_MGDL`, always both or neither, for the watch and the plugin's gauge alike.

Everything numeric travels in **mg/dL**; the watch converts (`prv_use_mmol()`). Fractions are
scaled to integers (`IOB_X100`, `RESERVOIR_X10`) because Pebble's `snprintf` has no floats.

`BG_HISTORY` / `PRED_IOB` / `PRED_UAM`: one byte per 5-minute bucket, oldest first, `0` = no
data (a gap, never interpolated), otherwise `mg/dL = value × 2`. `IOB_HISTORY` shares the grid
but is offset (`U × 10 = value − 51`) because 0 U and negative IOB are real readings.
`IOB_BYTE_OFFSET` in `model.js` and `main.c` must agree, as must `HISTORY_BUCKETS` /
`FUTURE_BUCKETS` (JS) ≤ `HISTORY_MAX` / `FUTURE_MAX` (C).

The grid is `newestStart = floor(now / 300) * 300`, 24 buckets back, latest point wins per bucket
(sums for boluses) — ported from PebblAPS's `HistoryStore.bucket()`. A reading a minute old can
land in the previous bucket with the newest one empty; that is the honest grid, not a bug.

## Full-snapshot semantics (differs from PebblAPS)

PebblAPS carries absent sections forward because AAPS broadcasts partial bundles. Here every data
message is built from fresh responses, so the watch's `prv_reset_readings()` clears every reading
to "unknown" before applying a message, and the JS **omits** what it couldn't read rather than
sending a sentinel. Exceptions: `UNITS_MMOL`, `HIGH_MGDL`, `LOW_MGDL` are server settings and are
kept when absent (the JS omits them only when `status.json` failed). Unknown renders as `--`
(`has_delta`, `has_iob`, `cob_g < 0`, `basal_x100 < 0`).

`STATUS_TEXT` arrives alone (no `BG_MGDL`): the watch keeps its snapshot, shows the text in the
footer (or on the waiting screen) and cancels its request backoff, since the JS retries on its own
60 s schedule. Any data message clears it.

## Things that break silently

- **The full-screen glucose value** (graph off) is drawn from outlines, not a font: emery allows 512 bytes a
  glyph, about 80 px. `tools/gen_big_digits.py` turns Barlow Condensed Bold into `src/c/big_digits.h`
  (committed); `draw_big_text` fills it even-odd, row by row, at the size `big_text_size` finds, at most
  25% taller than natural. Trend, change and age stay on one line under it. After any change, check
  `6.2`, `12.3`, `22.2`, `112` and `400` in the emulator with rows on and off, and stale.
- **Keep the settings page almost wordless**: at most three sentences on the whole of it, which a test
  counts. Put explanation in `docs/REFERENCE.md`, not in Clay descriptions.
- **Clay sends a select's value as a string.** `CFG_UNITS` arrives as `"2"`; `index.js` converts it
  and `tuple_to_int32` also parses `TUPLE_CSTRING`. Before that, the units override silently never
  applied (this bug is still present on the PebblAPS branches).
- **`clay-settings` in localStorage is the only store for the URL and token.** `autoHandleEvents`
  is off; `index.js` handles `showConfiguration`/`webviewclosed` itself. Turning it back on would
  send the token to the watch.
- **The page differs by watch** (`capabilities: ['ROUND']` / `['NOT_ROUND']` in `config.js`). Clay throws on that
  when no watch is known, and stores only the keys that were on the page, so `index.js` supplies a watch and
  puts the other watch's saved values back.
- **A setting saved while the watchapp is closed cannot be delivered then.** `sendSettings()` therefore
  runs at every `ready` as well as on save, and `resendSettings()` with each watch request until the
  watch acknowledges. A new display setting must be added to `WATCH_TOGGLES` or `WATCH_NUMBERS`.
- **Clay display defaults are duplicated**: `defaultValue` in `config.js` and
  `prv_default_settings()` in `main.c`.
- **Never log a request URL in the JS** — it carries the token as `?token=`.
- **Settings change mid-fetch**: `startFetch()` in `index.js` cancels a fetch running against the old
  URL/token and replaces it; `s_agesRun` discards ages still on their way from it.
- **Nothing in the JS may wait forever.** A send whose callbacks never come (`SEND_TIMEOUT_MS`), a
  request that throws as it starts, a fetch that never finishes (`FETCH_TIMEOUT_MS`) and a throw
  while building the message each once stopped all updates until the app was restarted. The limits
  are enforced by timer *and* by the clock at the next event, since a background WebView may hold
  timers back. `index.test.js` covers each.

## JS shape

`ready` and the poll timer call `fetchNow()` (does nothing while a fetch is running); a pull and a
URL/token change call `startFetch()` (replaces it). It fetches
status (cached 30 min), entries, devicestatus and treatments in parallel. A reading still waiting
for a slower request after `EARLY_SEND_MS` (8 s) is sent without it, and the complete message
follows. Once the reading is sent, and every 30 min, `refreshAges()` looks up the
newest treatment of each careportal event type behind the consumable ages (`model.AGE_EVENTS`,
one `lastEvent` query per type with an explicit 60-day `created_at` bound). An age is replaced
only when every type behind it answered, so a failed lookup keeps counting from the last known
change. Every poll also fetches the last 24 h of insulin entries (`find[insulin][$gt]=0`, SMBs included)
and carbs (`find[carbs][$gt]=0`) for the list screens. Nightscout coerces
`insulin`/`carbs` to numbers, so `$gt` compares numerically, and it adds a **4-day default
`created_at` window to any treatments query without one**, which is why every treatments query here
sets its own. Then `model.buildMessage` assembles one dictionary. If entries fail or are empty, only `STATUS_TEXT` is sent; any other
failed section is just omitted. A REQUEST during a fetch is ignored; within 20 s of a send it is
answered from the last message - except `REQUEST 2` (`FORCE_REQUEST`, a pull to refresh), which
always starts a new fetch and also marks the consumable ages due. A pull carries `REFRESH_ID` (60),
echoed in every message from fetches since; a repeat of the same id does not start another fetch. Next poll: reading time + 5:20, clamped to 30 s–5 min, easing from 30 s to 2 min
once that reading is overdue; 60 s on error. The send queue keeps one AppMessage in flight, tries it up to 3 times on a nack or timeout (once, if
newer data is queued behind it), and replaces a
queued-but-unsent data message with a newer one.

Loop parsing (`parseDeviceStatus`): newest record with `openaps`; `openaps.iob` may be an object
(AAPS) or array (oref0); enacted counts when `received`/`recieved` is set and its timestamp is
within 60 s of the suggestion; predictions come from enacted, else the suggestion (enacted often
omits `predBGs`). Basal/profile come from `pump.extended` (AAPS-specific names, logged once per
session). Treatments: `isSMB === true` or `type === "SMB"` → SMB. Details fields (`eventualBG`,
`targetBG`, `sensitivityRatio`) come from the latest result, else the suggestion; `LOOP_REASON` is
`compactReason()` of its `reason` - ISF/CR/Dev/BGI copied as text, so **in the loop's own units**,
not the watch's override. `TBR_END_EPOCH` is `pump.clock` + `TempBasalRemaining`, sent as an
absolute end so the watch counts down honestly between messages.

## Plugin shape

`package.json`'s `plugin` block declares `glucose/reading` and `glucose/loop`; the Pebble app drops any
property or shape not declared there (`plugin.test.js` checks they match). Plugins need manifest
version 2, so **SDK 4.44+ and pebble-tool 5.1.0+**. Branches still on manifest 1 must be built with
`pebble sdk activate 4.17`: 4.44 makes every build version 2, and an app updating to it loses the
permissions it had.

- **Withdraw, never serve, an old value.** Other faces have no STALE. `readings.js` omits a property
  past `READING_MAX_AGE_SEC` / `LOOP_MAX_AGE_SEC`, which tests pin to `STALE_AFTER_SECONDS` and
  `LOOP_WARN_MINUTES` in `main.c`. IOB and pump figures go by `iobEpoch` / `pumpEpoch`, not the loop
  run. It is a safety property; `validUntilMs` is set but not relied on. No text may go stale by
  itself ("3m ago").
- **A picture is replaced, never withdrawn.** Pebble's own complication face keeps drawing the last bitmap
  when one goes missing or a read fails, so whenever pictures are asked for and there is no current
  trend, `arrow.js`'s dash is sent - including in place of an error (`unavailable()`).
- **A hung request is never seen here**: with no timers the host ends it with an error. `markTrying()`
  leaves a mark until a fetch finishes; the next request finds it and answers from the cache, under the
  same age rules.
- **One script, no `require`.** `tools/bundle_plugin.py`, called by `wscript` before the SDK checks the
  manifest, wraps the modules into `src/plugin/bundle.js` (gitignored). Add new modules to its list.
- **No XMLHttpRequest and no timers.** On Android the Pebble app replaces `setTimeout` and friends with
  getters that throw, so even `typeof setTimeout` does: wrap any use in try. The emulator has timers, so
  it cannot catch this; `plugin.test.js` locks them down the same way. `nightscout.Client` takes a transport;
  `plugin.js` passes one over `fetch`.
- **Started afresh per request**, so state lives in `localStorage`, which it shares with PKJS: it reads
  `clay-settings` and keeps `plugin-cache-*`, marked with a hash of site and token. Each request
  re-judges a cached answer's age.
- **Never log, return or cache a URL, the token or an error object.**
- The Nightscout domain is the user's own and cannot be declared, so the Pebble app asks at first use.
  `reportFailure()` in `index.js` tells the watch when that is why a fetch failed.

## Watchapp shape

Five `Window`s, each one `Layer` with an update proc — immediate-mode drawing, no child layers:
main (`root_update_proc`) → details (`details_update_proc`: loop decision and consumable ages) →
boluses → carbs → readings (all three `draw_list`, the window's `ListKind` in its user data). All are created at
init. That is the default order: `prv_next_screen()` follows `s_settings.screens`, where any but the main screen can be
moved or hidden, and skips empty and repeated positions, since a window already on the stack must not be pushed
again. A changed order pops back to the main screen. `prv_show_next()` pushes the next one on swipe left or DOWN (long DOWN on the main screen in
demo). Swipe right or BACK pops one screen, and from the main screen exits: the same flow as
Pebble's own settings, so it stays the default. With `back_closes` set, BACK exits from
any. UP pops one screen either way, but never exits. On a list screen, swipe up/down or UP/DOWN pages it (`prv_list_scroll`); DOWN on the
last page moves on, and UP on the first goes back. Paging is
by page index (`s_list_page`), not first row: only page 1 has the header (title, period, and the
IOB / COB / readings-average line), so later pages hold more rows (`s_list_rows1` vs
`s_list_rowsn`, both from the last draw) and the last page may be short. The insulin
list shows current IOB, the carb list current COB, and the readings list the average and range of
the readings it holds. With `one_page` set every list has one page, and one that does not fit says so
in place of its period (`7 of 24`): a safety property, so a short list never passes for the whole day.

Edge arrows (`draw_hints`, drawn by every screen's update proc) show which ways a swipe leads:
right where there is a next screen, left where there is one to go back to (not on the main screen,
where swiping right exits), up/down on a list with pages above/below. They flash for
`HINT_MS` (0.5 s) after a touch-down or lift-off (`prv_show_hints`), never otherwise: a timer
decides visibility and `TW_HINT` only shapes the flash (a larger white pop, then light and dark
grey), so with animations off they still show, plain, for the same half second. In demo
builds SELECT shows them too, since the emulator has no touch. Everything that changes state
calls `prv_mark_dirty()`, which redraws whichever is loaded.
State: `Snapshot`, `Treatments` (bolus/SMB buckets), `Details`, `Settings`, and a non-persisted
`s_status_text`. The AppMessage inbox is 1024 bytes; a full data message is at most about 930, which `model.test.js` checks against 1024 for a
message with every list full - rerun it after adding to the message.

`BOLUS_LIST` / `CARB_LIST`: up to `BOLUS_LIST_MAX` (24) / `CARB_LIST_MAX` (12) entries, newest
first, 6 bytes each (uint32 epoch, uint16 value, little-endian; insulin U ×100 with `SMB_FLAG`
0x8000 set on SMBs, carbs g). A single `0` byte means "none in 24 h"; an absent key means the fetch
failed ("Not available"). The caps, `LIST_ENTRY_BYTES` and the SMB flag must match between
`model.js` and `main.c`. The lists live in their own `Lists` struct, persisted under `LISTS_KEY 5`
(they no longer fit beside `Details`).

`READING_LIST` (58): up to `READING_LIST_MAX` (24) glucose readings from the entries already
fetched (2 h), newest first, mg/dL, same packing; a second uploader's copy within 60 s counts once.
Its count and known flag are in `Lists`, but its bytes (`s_reading_bytes`) persist separately under
`READINGS_KEY 6`, and are only trusted when the `LISTS_KEY` blob also loaded. Each row's delta is
the measured change from the reading before it, shown only across a gap of 15 min or less; it is
not scaled to 5 minutes.

Details screen rules: every loop value is greyed together once the loop run heading the section is
overdue (`LOOP_WARN_MINUTES`), as the main screen greys a stale reading. Consumable ages are absolute
epochs, so they stay right however old the message; cannula and insulin colour at Nightscout's
default 48 h / 72 h, while sensor and pump-battery lifetimes vary by hardware and are not coloured.

Settings persist as one blob (`SETTINGS_KEY 1`); `prv_load_settings()` applies defaults before
reading, so new fields must be **appended** to `Settings`.

Layout is top-down from `top` (the clock strip, `TIME_BAR_H`, when shown): row 1 is fixed, then a
`y` cursor advances past each optional row that is on, and the graph fills from `y` to the footer
(or to the bottom when the footer is off), so a hidden row's height goes to the graph. Two rules:
the glucose value, trend, delta and age are **never** behind a toggle (they carry the reading and
its staleness), and the footer is drawn whenever `s_status_text` is set, even with the pump line
off. Hidden predictions are zeroed at the top of `draw_graph` so they also drop out of the scale
and the x-axis. The clock and ages redraw on a `MINUTE_UNIT` tick (the clock follows
`clock_is_24h_style()`); `prv_schedule_age_redraw` adds one timer for the moment the reading's age, `STALE` or
an overdue loop run changes. There is no other periodic redraw: each one is the whole screen.

Persistence, all load-bearing:

- `StoredSnapshot` under `SNAPSHOT_KEY 2`, `StoredTreatments` under `TREATMENTS_KEY 3`,
  `StoredDetails` under `DETAILS_KEY 4`, `StoredLists` under `LISTS_KEY 5`, `StoredReadings` under `READINGS_KEY 6` — split because one blob can't exceed
  `PERSIST_DATA_MAX_LENGTH` (256); each has a compile-time assert. Details hold no buckets, so
  nothing in them is re-anchored on load.
- **A short or older blob is rejected outright.** Exact byte count plus `SNAPSHOT_FORMAT` /
  `TREATMENTS_FORMAT`. **Bump the format on any layout change** to `Snapshot` or `Treatments`.
  Lengths are clamped again on load.
- **Restored buckets are re-anchored to now** (`prv_age_buckets`): buckets carry no timestamps,
  so without the shift the newest reading would plot as if it just arrived beside a value already
  greyed `STALE`. `saved_at` is the anchor. Predictions are dropped, not shifted.
- `history_step_min` is a divisor that comes off the wire and off flash: always pass it through
  `prv_step_min()` (accepts 1–60, else 5).

Writes are gated on `bg_epoch` changing; `deinit()` catches the rest, if anything arrived since the last
write (`s_unsaved`). `saved_at` is when the data arrived, never the time of the write. `SNAPSHOT_PERSIST_ENABLED`
is false in demo builds.

`prv_start_refresh()` retries `REQUEST` on a backoff until data or a status arrives, then once a minute
for as long as the app is open: a phone app that was asleep may miss the whole backoff. A request that
times out (10 s) is sent again at once, and an ask refused because one is still in flight uses up no
step - otherwise one lost request eats the backoff, and a pull gets a single try. Once answered,
`prv_expect_next()` arms the next ask for when the following reading is overdue, since a phone may
suspend the JS's timers; a JS that is polling always answers first, so this normally sends nothing.

**The firmware can leave the outbox BUSY for good** (PebbleOS issue 3446: the acknowledgement times out
and the send then fails), after which no request, pull included, leaves the watch until the app runs
again. When every send has been refused for `OUTBOX_STUCK_MS`, `prv_restart_app()` closes the app and a
wakeup reopens it 2 s later, at most every 5 min (`RESTART_KEY 7`); the wakeup's cookie carries on a
pull. To reproduce it, set the outbox phase to 5 (`OUT_AWAITING_OUTBOX_CALLBACK`) over the emulator's gdb port.

Pull to refresh (`PullState` in `main.c`): a downward drag on the main or details screen, or on a
list already at its first row, shows a badge that follows the finger (`draw_pull`, drawn last by
every screen's update proc); past `PULL_TRIGGER` (60 px) it arms with a short vibe, and letting go
calls `prv_manual_refresh()`. SELECT calls it too. That sets `s_force_refresh`, so the request and
its backoff retries send `REQUEST 2` with `s_refresh_id`, and spins the badge. `s_pull_timer` is the
timeout (25 s, longer than the JS's 20 s). Data carrying that id ends it with a green tick, a
`STATUS_TEXT` carrying it or the timeout with a red "!" (`prv_answered`); any other message is shown
but neither ends the pull nor stops the retries. A pull is judged on distance, not speed, and is never also a swipe.

Bolus markers (`draw_graph`): manual boluses are a blue downward triangle on the BG dot of that
bucket (or the nearest reading within 2 buckets, else mid-plot) with the amount; SMBs are small
triangles along the plot's bottom. That is AAPS's own graph convention. Never infer boluses from
IOB jumps.

The insulin band is IOB only, drawn only when there is IOB data, as columns (a line would invent
insulin across a gap), with its own scale never less than 1.00 U.

Animations are short custom `Animation` tweens (`tween_start`, `TweenId` in `main.c`) that only record progress and redraw; the draw code reads it. Graph wipe-in when data first appears, a pulse (ring on the newest dot, arrow nudge) on a new live reading that is not already STALE, bouncing dots on the waiting screen (one 30 s tween, since a repeating play count stops early on this firmware), list rows sliding in, and list paging (`TW_SCROLL`): `draw_list` draws two whole pages
(`draw_list_page`, at a vertical offset) so the old page slides out and the next follows it in, the
way screens slide sideways. `tween_update` redraws only when `tween_frame` says the picture changed, so a tween's drawing and its case there must agree. **Never tween a glucose value** - intermediate numbers would be readings that never happened. The system frees a finished animation; the demo build logs `heap used` on UP to prove it stays flat.

The Animations setting off makes `tween_start` refuse every tween except `TW_DONE` (the
pull badge's result hold, which `draw_pull` then draws still), stops any decorative
tween already running, and pushes/pops windows unanimated - which is why the secondary screens
subscribe BACK themselves: the system's own BACK always slides. The emulator persists the setting,
so a test that turns it off leaves later demo runs unanimated until `--int 59=1` is sent.

Touch (`touch_handler`, `TouchService` from SDK 4.17; emery only): swipe right goes back / exits, swipe left on the main screen opens details, a pull down refreshes (above). The stroke is qualified from `PositionUpdate` events as it moves, not only at `Liftoff`, so the gesture does not depend on what coordinates lift-off carries. The emulator has no touch input, so test it on a watch.

Trend arrows are drawn geometrically (`TREND_ANGLE_EIGHTHS` / `TREND_SHAFTS`); no system font has
dependable arrow coverage.

## Reference material (gitignored, not part of this project)

- `reference-files/AndroidAPSdocs/`, `reference-files/pebbleDocs/`
- `pebble-watchface-agent-skill/` — upstream sample projects.

## Bundled skill

`.claude/skills/pebble-watchface/` is an unmodified copy of `skills/pebble-watchface` from
[coredevices/pebble-watchface-agent-skill](https://github.com/coredevices/pebble-watchface-agent-skill)
at `ea2e01e`. To update it, copy that directory over it again; don't edit it here. It is general Pebble
guidance, aimed at new projects: where it differs from this file (SDK version, ES5 in PebbleKit JS,
layout, publishing), this file wins.
