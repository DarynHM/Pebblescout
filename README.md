# PebblNS

Shows your current Nightscout glucose reading on a Pebble Time 2, with the same screen as
PebblAPS: trend, delta, IOB/COB/basal, loop age, profile, a two-hour graph with the loop's
predictions, an insulin-on-board strip, and bolus markers.

This is the Nightscout-only sibling of PebblAPS (on the `update-25-08` / `main` branches). It has
**no companion app and no dependency on AndroidAPS** on the phone: the watchapp's own PebbleKit JS
polls the Nightscout REST API and hands the result to the watch.

```
Nightscout ──HTTPS──▶ PebbleKit JS (in the Pebble app) ──BT──▶ watchapp
```

- **`watchapp/src/c/`** — the watchapp (C, targets `emery`). A watchapp rather than a watchface,
  so you can bind it to a launcher shortcut and keep whatever watchface you like.
- **`watchapp/src/pkjs/`** — the data source: the Clay settings page, the Nightscout client and
  the model that turns API responses into the wire format.

Because it only needs the Pebble mobile app, it works on Android and iOS alike. It has a different
UUID from PebblAPS, so both can be installed side by side.

> **This is a display convenience, not a medical device.** Do not use it for dosing decisions or
> as a low/high alarm. Your CGM app, your loop and Nightscout itself remain the source of truth.
> Readings older than 15 minutes are greyed out and marked `STALE` specifically so an old number
> is never presented as a current one.

## Status

Verified in the Pebble emulator (demo states), by unit tests of the model, and end to end against
a mock Nightscout. **Not yet run against a real Nightscout site on real hardware.** Two things to
confirm on a live site are listed under "Known unknowns".

## Setup

1. **Create a read-only token.** In Nightscout, open *Admin Tools*, add a subject with only the
   `readable` role, and copy its access token (it looks like `pebble-0123456789abcdef`). Skip
   this if your site is publicly readable. Never use your `API_SECRET`.
2. **Install the watchapp** (see "Building" or "Sideloading the PBW").
3. **Open its settings** in the Pebble app and enter your site URL and the token. The URL is
   tidied for you: `my-site.example.com/`, `https://my-site.example.com/api/v1` and
   `https://my-site.example.com` all work.
4. **Open the app on the watch.** The first reading appears within a few seconds.

The URL and token stay on the phone (in the Pebble app's storage for this app). They are stripped
from the settings before anything is sent to the watch, so they never reach watch flash.

## Settings

| Setting | Default | |
|---|---|---|
| Site URL | — | Your Nightscout address. |
| Access token | — | Read-only token; empty for a public site. |
| Show time | on | The current time across the top, in the watch's 12/24-hour style. |
| Show IOB, COB and basal | on | The second row. |
| Show loop and profile | on | The third row. |
| Show reservoir and pump battery | on | The bottom line. A failing fetch still shows there when this is off. |
| Show graph | on | Off hides the graph and shows a much larger glucose value. |
| Show insulin | on | The IOB strip under the graph. |
| Show boluses | on | Bolus amounts on the graph and SMBs along its bottom. |
| Show predictions | on | The loop's forecast; off gives the history the full width. |
| Animations | on | Graph wipe-in, new-reading pulse, sliding screens and list pages, the spinning refresh badge. Off shows every change at once. |
| Glucose units | Follow Nightscout | Uses the site's display units; mg/dL or mmol/L override it on the watch only. |
| Glucose colours | red / green / yellow | Below / in / above your Nightscout target range. |

The glucose value, trend arrow, delta and reading age (`STALE`) cannot be hidden: they are the
reading and how fresh it is. Every row you hide hands its height to the graph.

The target range itself (`bgTargetBottom` / `bgTargetTop`) comes from your Nightscout settings.

## What it reads

All requests are read-only API v1 calls over the last 2 hours 5 minutes:

| Endpoint | Used for |
|---|---|
| `/api/v1/status.json` | Display units and the target range. Cached; refreshed every 30 minutes. |
| `/api/v1/entries/sgv.json` | Current reading, trend, delta, glucose history. |
| `/api/v1/devicestatus.json` | IOB (now and history), COB, loop age and whether it enacted, predictions, pump battery, reservoir, basal and active profile. |
| `/api/v1/treatments.json` | Boluses and SMBs; a running Profile Switch for the profile line. |

The loop fields expect what AndroidAPS (or oref0) uploads under `openaps`, and the basal and
profile come from AAPS's `pump.extended`. On a CGM-only site those are simply absent and the
screen shows glucose and the graph with `No loop data` and `--` in the loop fields.

While the app is open it polls just after each CGM reading is due (the reading's time plus
5 min 20 s, kept between 30 s and 5 min), and every 60 s while something is failing. Nothing runs
while the app is closed.

## Reading the display

```
            18:29                 the current time
 112 ↗ +12                        glucose, trend, change over ~5 minutes
                             now  age of the reading, or STALE past 15 minutes
 1.91U   24g      0.85U/h         IOB, COB, running basal (cyan when a TBR is active)
 Loop 4m       Default (90%)      time since the last loop run, active profile
   4.5   ▼                         a bolus, on the curve, with its amount
 ┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄       history, then predictions past the "now" divider
          ▴ ▴  ▴                   SMBs along the bottom of the plot
 ▁▂▃▄▅▅▄▃▂▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁        insulin on board, same two hours, its own scale
 Reservoir 14.3U  Pump bat 87%    or, in red, why the last fetch failed
```

- `--` in place of the delta means the previous reading was more than 15 minutes earlier, so
  there is no honest rate of change. `--U`, `--g`, `--U/h` mean that value is not in Nightscout.
- `Loop 4m` is how long ago the loop last ran. Green under 15 minutes, red beyond. A trailing
  dot — `Loop 4m .` — means that run only produced a suggestion and enacted nothing.
- Bolus markers are drawn only from treatments Nightscout actually recorded; nothing is inferred
  from IOB. A label is skipped if it would overprint its neighbour; the triangle stays.
- An amber footer line — `Nightscout 401: check token`, `Nightscout unreachable` — means the last
  fetch failed. What is above it is the last good data, ageing into `STALE` on schedule.
- A reading older than 15 minutes greys out entirely and the age is replaced by `STALE`.

## Opening the app

The last reading is on screen the moment the app opens, from watch flash. It is marked as cached
with a trailing dot on the age — `4m .` — until fresh data arrives. The graph is shifted so its
newest dot sits at the time it actually happened, and restored predictions are discarded outright.

Pull down on any screen (on a list, from its first row), or press **SELECT**, to fetch fresh data
from Nightscout now - IOB, COB and everything else. A badge follows the pull and turns blue, with
a short buzz, once letting go will refresh; it spins while the fetch runs, then shows a green tick
once the answer to that pull arrives, or a red "!" if Nightscout could not be reached. IOB and COB can only be as fresh as AndroidAPS's
last upload to Nightscout, which it makes each loop run (about every 5 minutes).

## Details screen

Swipe left (or press **DOWN**) for a second screen, and again for the insulin, carb and readings lists;
swipe right or press **BACK** to go back one screen. Swiping right on the main screen closes the app.

- **Loop:** eventual BG, target, autosens ratio, time left on the running temp basal, and the
  loop's ISF / CR / deviation / BGI line - all from the newest devicestatus, greyed together once
  that loop run is overdue. The ISF line is copied as AAPS wrote it, so it is in AAPS's units.
- **Site:** time since the last cannula, sensor, insulin and pump battery change, from the
  Nightscout careportal events (`Site Change`, `Sensor Start`/`Sensor Change`, `Insulin Change`,
  `Pump Battery Change`). Cannula and insulin turn yellow at 48 h and red at 72 h; `--` means no
  such event in the last 60 days.

## Insulin and carb lists

Two more screens, one list each: the last 24 hours of insulin entries (up to 24, SMBs included and
marked `SMB`) and of carbs (up to 12), newest first, with time of day, how long ago, and the
amount. Current IOB sits at the top of the insulin list, and COB at the top of the carb list. Swipe up/down or press **UP**/**DOWN** to page
through a long list; **DOWN** on the last page moves to the next screen. Only the first page has
the title and total line; later pages are rows only. Touching the screen flashes arrows at the
edges for half a second, one for each way you can swipe from there. "Not available" means
Nightscout could not be reached for it.

## Readings list

The last screen lists the glucose readings from the last 2 hours (up to 24, so about 24 minutes
on a 1-minute CGM), newest first: time, how long ago, the change from the reading before it, and
the value in your range colours. The average and the lowest-highest range of those readings sit at
the top. The change is left out after a gap of more than 15 minutes, rather than spread over it.

## Building

### Watchapp

The Pebble SDK does not run natively on Windows; use WSL.

```bash
# Install a Linux Node FIRST - see the warning below.
uv tool install pebble-tool
pebble sdk install latest

cd watchapp
pebble build                      # release
pebble install --emulator emery
```

> **Install a Linux Node before installing the SDK.** Clay needs `enableMultiJS`, which makes the
> build run webpack. If WSL has no Linux `node`, PATH interop silently resolves `npm` to the
> *Windows* one, which writes `node_modules/.bin` shims without the Unix exec bit, and the build
> fails with `FileNotFoundError: [Errno 2] No such file or directory: '--config'`. Fix with
> `chmod +x ~/.local/share/pebble-sdk/SDKs/*/node_modules/.bin/*`.

After changing `messageKeys` in `package.json`, run `pebble clean` first: the generated
`MESSAGE_KEY_*` header is cached and a stale one fails with "undeclared" errors.

For emulator work there is a demo mode. **UP** cycles in-range → low → high → stale (with a
failing-fetch footer) → mmol (no delta, negative IOB) → CGM-only → fresh install. **DOWN** clears
to the waiting screen; a second press adds a status line. Long-press **SELECT** toggles the graph;
long-press **DOWN** opens the details screen. Long-press **UP** previews the pull-to-refresh
badge, since the emulator has no touch.

```bash
PBLNS_DEMO=1 pebble build
```

It is compiled out entirely without that variable. Never ship a `PBLNS_DEMO` build.

### Tests

The model (`src/pkjs/model.js`) is plain ES5 with no Pebble globals, so it runs under Node:

```bash
node --test watchapp/test/*.test.js
```

## Testing in the emulator

```bash
pebble emu-button --emulator emery click up          # next demo state
pebble emu-app-config --emulator emery               # open the settings page
pebble logs --emulator emery                         # JS and watch logs
```

To inject an arbitrary dictionary (the only way to reach states the demo does not cover, and the
quickest way to flip display settings without the config page):

```bash
pebble send-app-message --emulator emery --app-uuid 885eb480-369f-4825-9836-d9111257742d \
  --int 0=222 3=$(date +%s) --string 38="Nightscout 404: check URL"
pebble send-app-message --emulator emery --app-uuid 885eb480-369f-4825-9836-d9111257742d \
  --int 41=0 42=0 43=0 44=0          # hide the time and all three optional rows
```

The `--app-uuid` is required or the message is silently dropped. Put all keys of one type after a
**single** `--int`: repeating the flag keeps only the last one.

### Sideloading the PBW

`pebble install --cloudpebble` is the documented route and needs `pebble login`. To push a local
build straight to the Core app on Android instead:

```bash
adb push watchapp/build/watchapp.pbw /sdcard/Download/pebblns.pbw
adb shell am broadcast -a android.intent.action.MEDIA_SCANNER_SCAN_FILE \
  -d file:///sdcard/Download/pebblns.pbw
adb shell content query --uri content://media/external/downloads \
  --projection _id:_display_name --where "_display_name LIKE '%pbw%'"
adb shell am start -a android.intent.action.VIEW \
  -d content://media/external/downloads/<ID> \
  -t application/octet-stream -f 0x10000001
```

## Wire protocol

The same dictionary keys as PebblAPS, so the two watchapps stay comparable. Key numbers are frozen
and declared once, in `watchapp/package.json` (`MESSAGE_KEY_*` in C, names in JS).

| Key | Name | Notes |
|---|---|---|
| 0 | `BG_MGDL` | Required in every data message. |
| 1 | `TREND` | 0 none, 1 TripleDown … 5 Flat … 9 TripleUp. |
| 2 | `DELTA_MGDL` | Absent when there is no honest delta. |
| 3 | `BG_EPOCH` | Unix seconds of the reading. |
| 4–6 | `UNITS_MMOL`, `HIGH_MGDL`, `LOW_MGDL` | Server settings; kept by the watch when absent. |
| 7–12, 14 | IOB ×100, COB, basal ×100, loop epoch/state, pump battery, reservoir ×10 | |
| 13, 15 | — | Retired in PebblAPS; never reuse. |
| 16 | `REQUEST` | Watch → phone. 1 = routine ask (may be answered from the last send), 2 = pull to refresh (always fetches). |
| 17–21 | — | Reserved for the PebblAPS phase-2 command block. |
| 22, 23 | `BG_HISTORY`, `HISTORY_STEP_MIN` | 24 buckets × 5 min, oldest first, `mg/dL = value × 2`, 0 = gap. |
| 24–26 | `PROFILE_TEXT`, `TEMP_PROFILE`, `TBR_ACTIVE` | |
| 27, 28 | `PRED_IOB`, `PRED_UAM` | 12 buckets forward from now, same encoding as history. |
| 29–33, 35 | `CFG_*` | Clay display settings. |
| 34 | `IOB_HISTORY` | Same grid; 0 = no data, otherwise `U × 10 = value − 51`. |
| 36 | `BOLUS_HISTORY` | Same grid; 0 = none, otherwise `U × 10 = value`, summed per bucket, capped at 25.5 U. |
| 37 | `SMB_HISTORY` | As 36, for SMBs. |
| 38 | `STATUS_TEXT` | Why the last fetch failed; alone in its message, or empty. |
| 39, 40 | `CFG_NS_URL`, `CFG_NS_TOKEN` | Phone-only; never sent to the watch. |
| 41–46 | `CFG_SHOW_TIME`, `_TREATMENT_ROW`, `_LOOP_ROW`, `_PUMP`, `_BOLUSES`, `_PREDICTIONS` | Clay display toggles. |
| 59 | `CFG_ANIMATIONS` | Clay toggle; 0 turns animations off. |
| 60 | `REFRESH_ID` | Watch → phone with `REQUEST` 2, echoed back: which pull a message answers. |
| 47, 48 | `EVENTUAL_MGDL`, `TARGET_MGDL` | Details screen; mg/dL. |
| 49 | `SENS_X100` | Autosens ratio × 100. |
| 50 | `TBR_END_EPOCH` | Unix seconds the running temp basal ends. |
| 51 | `LOOP_REASON` | `"ISF 50 CR 8 Dev -9 BGI -1.2"`, ≤ 31 chars, in the loop's units. |
| 52–55 | `CAGE_EPOCH`, `SAGE_EPOCH`, `IAGE_EPOCH`, `BAGE_EPOCH` | Unix seconds of the last cannula / sensor / insulin / pump battery change. |
| 56, 57 | `BOLUS_LIST`, `CARB_LIST` | Last 24 h, ≤ 24 / ≤ 12 entries newest first; 6 bytes each: uint32 epoch, uint16 value (U × 100 with 0x8000 = SMB / g), little-endian. A single 0 byte = none. |
| 58 | `READING_LIST` | Last 2 h of glucose readings, ≤ 24 newest first, same packing, value in mg/dL. |

Each data message is a **complete snapshot**: a field the JS could not read is left out and the
watch shows it as unknown, rather than carrying the previous value forward.

## Known unknowns

- Whether `status.json` thresholds come back in mg/dL on a mmol/L site. Handled either way: any
  threshold below 40 is read as mmol/L, which is Nightscout's own rule.
- Whether your AAPS version uploads `pump.extended.ActiveProfile`, `TempBasalAbsoluteRate` and
  `BaseBasalRate` under those names. The JS logs the keys it saw once per session
  (`pump.extended keys: …` in `pebble logs`); if they differ, basal shows `--U/h`.
