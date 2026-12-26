# Pebblescout reference

The details behind the [README](../README.md): settings, the display, building, testing and the wire
protocol.

```
Nightscout ──HTTPS──▶ PebbleKit JS (in the Pebble app) ──BT──▶ watchapp
           ╰─HTTPS──▶ plugin       (in the Pebble app) ──────▶ other watchfaces
```

- **`watchapp/src/c/`** — the watchapp (C, targets `emery`).
- **`watchapp/src/pkjs/`** — its data source: the Clay settings page, the Nightscout client and the
  model that turns API responses into the wire format.
- **`watchapp/src/plugin/`** — the plugin that offers readings to other watchfaces.

This is the Nightscout-only sibling of PebblAPS (the `main` and `update-25-08` branches). Their UUIDs
differ, so both can be installed side by side.

## Settings

| Setting | Default | |
|---|---|---|
| Site URL | — | Your Nightscout address. |
| Access token | — | Read-only token; empty for a public site. |
| **Glucose** | | |
| Units | Same as Nightscout | Uses the site's display units; mg/dL or mmol/L override it on the watch only. |
| Low limit, High limit | blank | The target range. Blank uses Nightscout's, or 5.0 to 9.0 mmol/L if it has none. |
| Low, In-range, High colour | red / green / yellow | Below / in / above the target range. |
| **Graph** | | |
| Show graph | on | Off makes the glucose value fill the screen, and disables the rest of this section. |
| Line instead of dots | on for round, off for Time 2 | Joins the glucose readings with a line. It stops at a gap: nothing is drawn where there was no reading. |
| Wrap graph around the edge | off | Round watches only, and only on their settings page. Time runs clockwise, and higher glucose is further out. |
| Forecast | on | The loop's predictions; off gives the history the full width. |
| Boluses | on | Bolus amounts on the graph and SMBs along its bottom. |
| Insulin on board bars | on | The IOB strip under the graph. |
| **Also on the main screen** | | |
| Clock | on | The current time across the top, in the watch's 12/24-hour style. |
| IOB, COB and basal | on | The second row. |
| Loop status and profile | on | The third row. |
| Reservoir and pump battery | on | The bottom line. A failing fetch still shows there when this is off. |
| **Other screens** | | |
| 1st to 4th screen | Information, Insulin, Carbs, Readings | The screens after the main one, in the order you reach them. **None** hides a screen. Picking one that is already in another position swaps the two. A round watch has no Information screen, so it has three positions and its own saved order. |
| One page per screen | off | The insulin, carb and readings lists show only the newest entries that fit, with no scrolling. |
| **App** | | |
| Language | Automatic | For the watch and this page. Automatic follows the phone, or the watch if the phone does not say. The page itself changes the next time it is opened. |
| Animations | on | Graph wipe-in, new-reading pulse, sliding screens and list pages, the spinning refresh badge. Off shows every change at once. |
| BACK closes app | off | Off, BACK goes back one screen, as UP does. |

### Languages

English, German, Spanish, French, Russian, Chinese (Simplified) and Japanese. The watch's text is in
`src/c/text.h` and the phone's (settings page, problem reports) in `src/pkjs/i18n.js`; the notes at the top
of each say how to add a language.

The watch's own fonts have only Latin letters without a language pack, so the app brings fonts
(`resources/fonts`, SIL Open Font License) for the other three: PT Sans Narrow for Russian, and Noto Sans for
Chinese and Japanese, cut down by `tools/gen_cjk_fonts.py` to the characters the app uses. Run that again
after changing any Chinese or Japanese text. A Nightscout profile name in Chinese or Japanese shows as
boxes, whatever the language.

What other watchfaces show from Pebblescout stays in English, since they use the watch's own fonts. IOB,
COB, SMB and Autosens are not translated, and the loop's reasoning is shown as the loop wrote it.

The glucose value, trend arrow, delta and reading age (`STALE`) cannot be hidden: they are the
reading and how fresh it is. Every row you hide hands its height to the graph, or with the graph off, to the glucose value.

Saving a new screen order returns the watch to the main screen, which always comes first and cannot be
hidden. With every other screen on **None**, swiping left and **DOWN** do nothing there. On a CGM-only site,
where the other screens are empty, leave just Readings.

The target range sets the colours and the graph's lines. Each end is the one typed in settings, else
Nightscout's (`bgTargetBottom` / `bgTargetTop`), else 5.0 and 9.0 mmol/L. Either unit may be typed: below
40 is read as mmol/L. A range with its low at or above its high is ignored.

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
5 min 20 s, kept between 30 s and 5 min; an overdue reading is asked for every 30 s at first, easing off to every 2 min), and every 60 s while something is failing. The watchapp
fetches nothing while it is closed; the plugin does only while another face is showing its readings.

The watch also asks for itself, once a minute while the phone does not answer and when an expected
reading has not come, because a phone can suspend the app's timers. If the watch's message channel
gets stuck, the app closes and reopens by itself after about 15 seconds.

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
 Reservoir 14.3U  Pump bat 87%    or, in amber, why the last fetch failed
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
swipe right or press **UP** or **BACK** to go back one screen. Swiping right or pressing **BACK** on
the main screen closes the app. With **BACK closes app** turned on in settings (it is off by default),
**BACK** closes the app from any screen. The order here is the default: settings can change it, or hide any
of these screens.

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
through a long list; **DOWN** on the last page moves to the next screen, and **UP** on the first to the previous one. Only the first page has
the title and total line; later pages are rows only. Touching the screen flashes arrows at the
edges for half a second, one for each way you can swipe from there. "Not available" means
Nightscout could not be reached for it.

With **One page per screen** on, a list that does not fit says how much of it you see, such as `7 of 10`, in place
of the period. `7 of 24+` means the list was already full, so there may be more entries still. The average and
range on the readings list then cover only the readings shown; IOB and COB are current totals either way.

## Readings list

This screen lists the glucose readings from the last 2 hours (up to 24, so about 24 minutes
on a 1-minute CGM), newest first: time, how long ago, the change from the reading before it, and
the value in your range colours. The average and the lowest-highest range of those readings sit at
the top. The change is left out after a gap of more than 15 minutes, rather than spread over it.

## Complications

Two plugin sources, both in category `glucose`, each with one instance (`nightscout`) and guarded by
the `ReadGlucose` permission (kind `read`: apps that can send data off the phone must ask).

| Source | Properties |
|---|---|
| `glucose/reading` | `glucose`, `delta`, `trend`, `reading_time`, `history` (a series: 24 points, 300 s apart, `null` for a gap), `name` |
| `glucose/loop` | `iob`, `cob`, `eventual`, `reservoir`, `pump_battery`, `last_loop`, `name` |

- A value is left out, so a face shows `--`, once it is too old: 15 minutes for the reading, 14 for
  everything else, each judged by its own time. `reading_time` and `last_loop` stay.
- `trend` also comes as `icon` (black, for a face to recolour) and `image` (white on a blue disc), at the
  size the face asks for. With no current trend both are a dash, on a grey disc.
- `name` is the label of the one reading asked for (`Glucose`, `Trend`, `IOB`...). When several are
  asked for at once it is left out, as one name would label them all the same.
- Glucose values are left out if the display unit is not known, rather than guessed.
- A gauge under `glucose` or `eventual` runs over the target range: empty at its low end, full at its high.
- The plugin is asked about once a minute while a face is showing it, and fetches only when the next
  reading is due. If Nightscout cannot be reached, the last answer stands until it is too old.
- The Pebble app asks before Pebblescout connects to your site. The domain is yours, so it cannot be
  declared ahead of time. A site on your home network needs the local network permission instead.
- It offers no actions: nothing can be changed through it.

## Building

### Watchapp

The Pebble SDK does not run natively on Windows; use WSL.

```bash
# Install a Linux Node FIRST - see the warning below.
uv tool install pebble-tool       # 5.1.0 or later
pebble sdk install latest         # 4.44 or later, for plugins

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

The model, the fetch cycle and the plugin run under Node, with a fake clock, network and Pebble. The
plugin tests run the real bundle, and need Python to build it:

```bash
node --test watchapp/test/*.test.js
```

### Releasing

GitHub Actions ([build.yml](../.github/workflows/build.yml)) runs the tests and builds the `.pbw` for
every pull request. The built app is under **Artifacts** on the run's page.

To release a version, merge a pull request that:

1. raises `version` in `watchapp/package.json`, and in both places in `watchapp/package-lock.json`;
2. adds the release notes as `docs/releases/<version>.md`: a short plain list, because the store shows
   the same text. The build fails without that file.

The merge makes the GitHub release with the `.pbw` attached, then publishes the same file to the Pebble
store. Both are public at once. A merge that leaves the version alone releases nothing.

The store accepts this workflow without a stored password or token, because it is registered in the
Pebble developer dashboard under **Settings > Publish from GitHub Actions**: repository
`DarynHM/Pebblescout`, workflow `build.yml`, branch `main`. If the store step fails, fix the cause and
use **Re-run failed jobs** on the run's page. Renaming `build.yml` breaks the registration.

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
adb push watchapp/build/watchapp.pbw /sdcard/Download/pebblescout.pbw
adb shell am broadcast -a android.intent.action.MEDIA_SCANNER_SCAN_FILE \
  -d file:///sdcard/Download/pebblescout.pbw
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
| 63 | `CFG_BACK_CLOSES` | Clay toggle, off by default; 1 makes BACK close the app from any screen. |
| 61, 62 | `CFG_RANGE_LOW`, `CFG_RANGE_HIGH` | Phone-only, as typed; the watch is sent `LOW_MGDL` and `HIGH_MGDL`. |
| 64 | `CFG_GRAPH_LINE` | Clay toggle, off by default; 1 joins the readings with a line. Ignored on a round watch. |
| 75 | `CFG_LANGUAGE` | 1 English, 2 Russian, 3 German, 4 French, 5 Spanish, 6 Chinese (Simplified), 7 Japanese. Sent as the language it works out to, never as "automatic". |
| 65 | `CFG_GRAPH_LINE_ROUND` | The same for a round watch, on by default. |
| 66 | `CFG_GRAPH_RIM` | Clay toggle; 1 draws the graph round the rim. Ignored on a rectangular watch. |
| 67–70 | `CFG_SCREEN_1` … `_4` | Clay selects: the screen in each position after the main one. 0 = none, 1 = Information (details), 2 = insulin, 3 = carbs, 4 = readings. Ignored on a round watch. |
| 71–73 | `CFG_SCREEN_ROUND_1` … `_3` | The same for a round watch, which has no 1. |
| 74 | `CFG_ONE_PAGE` | Clay toggle, off by default; 1 keeps each list to its first page. |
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
