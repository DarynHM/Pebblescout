# PebblAPS

Shows your current AndroidAPS glucose reading on a Pebble Time 2.

Two pieces:

- **`watchapp/`** — the Pebble watchapp (C, targets `emery`). A watchapp rather than a
  watchface, so you can bind it to a launcher shortcut and keep whatever watchface you like.
- **`android/`** — an Android companion app that receives AAPS's status broadcast and relays it
  to the watch over PebbleKit Android 2.

```
AndroidAPS ──broadcast──▶ PebblAPS companion ──PebbleKit 2 (AIDL)──▶ Pebble app ──BT──▶ watchapp
```

The companion app never touches Bluetooth. It binds to the Pebble (Core) mobile app, and that
app owns the radio — the same arrangement AAPS uses with Galaxy Wearable for Wear OS.

> **This is a display convenience, not a medical device.** Do not use it for dosing decisions or
> as a low/high alarm. AAPS and your CGM app remain the source of truth. Readings older than
> 15 minutes are greyed out and marked `STALE` specifically so an old number is never presented
> as a current one.

## Status

Phase 1: read-only display of the current reading. Verified in the Pebble emulator and by unit
tests; **not yet run against real AAPS on real hardware.**

## Setup

### 1. Enable the broadcast in AAPS

AAPS → **Config Builder → Sync → Tizen**.

That plugin broadcasts `info.nightscout.androidaps.status` to any app that registers a receiver
for it. No permission and no custom AAPS build is involved. Despite the name, nothing about it is
Samsung-specific — it is simply AAPS's generic outbound status broadcast.

### 2. Install the companion app

```
android/app/build/outputs/apk/debug/app-debug.apk
```

Then exempt it from battery optimisation (there's a button on its main screen). AAPS asks for the
same exemption for itself; without it, broadcasts can be deferred in Doze.

### 3. Install the watchapp

Requires the Pebble (Core) mobile app **1.0.7.7 or newer**, or microPebble `1.0.0-alpha35+`.

```bash
pebble login                    # once
pebble install --cloudpebble    # from watchapp/
```

### 4. Check it

Open the companion app. It reports, in order, the four things that can independently be wrong:
whether a Pebble mobile app is installed and selected, whether a watch is connected, whether any
reading has arrived from AAPS, and the result of the last send to the watch.

## Settings

Open the settings gear next to PebblAPS in the Pebble app. The page is built with
[Clay](https://github.com/pebble-dev/clay), so the colour pickers are Pebble's own 64-colour
picker and can only offer colours the display can actually produce.

| Setting | Effect |
|---|---|
| **Show graph** | Off hides the graph and shows a much larger glucose value |
| **Glucose units** | Follow AndroidAPS (default), or force mg/dL / mmol/L on the watch only |
| **Below / In range / Above range colours** | Applied to the value and the graph dots |

Defaults are red / green / yellow, which is what the app used before the settings existed. The
*thresholds* are not configurable here — they come from your AAPS range settings and arrive in
every broadcast, so the two stay in sync.

Defaults live in two places that must agree: `defaultValue` in `src/pkjs/config.js` and
`prv_default_settings()` in `main.c`. If they drift, the config page shows values the watch isn't
using.

Settings persist via `persist_write_data` under one key. `prv_load_settings()` applies defaults
*before* reading, so a stored struct from an older build leaves any newly added field at its
default rather than reading garbage — that's what makes adding a setting later non-breaking.

> **A note on large fonts.** With the graph hidden the value uses
> `FONT_KEY_LECO_60_BOLD_NUMBERS_AM_PM`. The obvious alternative,
> `FONT_KEY_ROBOTO_BOLD_SUBSET_49`, is a digit-only subset and renders `6.2` as **`62`** — verified
> on the emulator. Don't switch to it, and check any replacement font against a decimal value first.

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

> **Install a Linux Node before installing the SDK.** The config page needs Clay, Clay needs
> `enableMultiJS`, and that makes the build run webpack. `pebble sdk install` npm-installs webpack
> for you — but if WSL has no Linux `node`, PATH interop silently resolves `npm` to the *Windows*
> one, which writes `node_modules/.bin` shims **without the Unix exec bit**. The build then fails
> with a baffling `FileNotFoundError: [Errno 2] No such file or directory: '--config'`, because waf
> found no executable and ran the argument list on its own.
>
> If you already hit it:
>
> ```bash
> chmod +x ~/.local/share/pebble-sdk/SDKs/4.17/node_modules/.bin/*
> ```

For emulator work there is a demo mode that injects sample readings, cycling
in-range → low → high → stale → mmol on **UP**, and the empty state on **DOWN**:

```bash
PBLAPS_DEMO=1 pebble build
```

It is compiled out entirely without that variable. Never ship a `PBLAPS_DEMO` build.

### Companion app

```bash
cd android
./gradlew assembleDebug
./gradlew testDebugUnitTest
```

Needs JDK 17+ and an Android SDK; put its path in `android/local.properties` as `sdk.dir=...`.

## Testing

### Driving the watch from adb

Debug builds include `DebugTriggerReceiver` (in `src/debug/`, so it cannot exist in a release
build). It launches the watchapp and pushes a synthetic reading, which is the only sane way to
check the display states on real hardware without waiting for a real hypo. Broadcast receivers run
while the phone is locked, so this works without unlocking.

```bash
P=com.pebblaps.companion/.DebugTriggerReceiver
A=com.pebblaps.companion.DEBUG_SEND

# in range, flat, with a synthetic graph
adb shell am broadcast -a $A -n $P --ei bg 112 --ei trend 5 --ei delta -2   --ez launch true --ez fakeHistory true
# low, falling fast
adb shell am broadcast -a $A -n $P --ei bg 58  --ei trend 2 --ei delta -14  --ez launch true --ez fakeHistory true
# high, rising
adb shell am broadcast -a $A -n $P --ei bg 243 --ei trend 8 --ei delta 17   --ez launch true --ez fakeHistory true
# stale (42 min old) with an overdue loop
adb shell am broadcast -a $A -n $P --ei bg 137 --ei trend 6 --ei ageMin 42 --ei loopAgeMin 35 --ez launch true
# mmol/L, unknown trend, no COB, no temp basal
adb shell am broadcast -a $A -n $P --ei bg 112 --ei trend 0 --ez mmol true --ei cob -1 --ez tbr false --ez launch true
```

`--ez launch true` calls `startAppOnTheWatch` first. Without it the send returns
`FailedDifferentAppOpen` unless the watchapp already happens to be in the foreground — AppMessage
only ever reaches the foreground app.

`--ez fakeHistory true` seeds a plausible three-hour curve, including a deliberate three-bucket
dropout, so the graph and its gap handling can be checked without wearing the thing for an
afternoon. Other overrides: `iob100`, `cob`, `basal100`, `tbr`, `loopAgeMin`, `loopState`,
`pumpBattery`, `phoneBattery`, `reservoir10`, `pumpText`, `profile`, `tempProfile`.

To watch the graph build up from nothing, clear it first:

```bash
adb shell run-as com.pebblaps.companion rm \
  /data/data/com.pebblaps.companion/shared_prefs/pebblaps_history.xml
```

### Exercising the real AAPS path

This fires the same broadcast AAPS does, so it covers the receiver, parser and store, and needs
neither AAPS nor a watch:

```bash
adb shell am broadcast -a info.nightscout.androidaps.status \
  -n com.pebblaps.companion/.AapsStatusReceiver \
  --ed glucoseMgdl 112.0 --el glucoseTimeStamp $(date +%s)000 \
  --es units "mg/dl" --es slopeArrow "Flat" --ed deltaMgdl -2.0 \
  --ed high 180.0 --ed low 72.0
```

Worth covering: `slopeArrow` across the `TrendArrow` values, `units mmol` with `high 10.0 low 4.0`
(the thresholds arrive in display units and must come out as 180/72 mg/dL), an old
`glucoseTimeStamp`, and a bundle with the glucose keys omitted entirely, which must be ignored
rather than crash.

Inspect what was stored:

```bash
adb shell run-as com.pebblaps.companion cat \
  /data/data/com.pebblaps.companion/shared_prefs/pebblaps_snapshot.xml
adb logcat -s "PebblAPS/Receiver:*" "PebblAPS/Bridge:*" "PebblAPS/Listener:*"
```

### Sideloading the PBW

`pebble install --cloudpebble` is the documented route and needs `pebble login`. To push a local
build straight to the Core app instead:

```bash
adb push watchapp/build/watchapp.pbw /sdcard/Download/pebblaps.pbw
adb shell am broadcast -a android.intent.action.MEDIA_SCANNER_SCAN_FILE \
  -d file:///sdcard/Download/pebblaps.pbw
adb shell content query --uri content://media/external/downloads \
  --projection _id:_display_name --where "_display_name LIKE '%pbw%'"
adb shell am start -a android.intent.action.VIEW \
  -d content://media/external/downloads/<ID> \
  -t application/octet-stream -f 0x10000001
```

The Core app's filter is `VIEW` + scheme `content`/`file` + path glob `.*.pbw` + `mimeType="*/*"`.
Both parts matter: an intent with **no** `-t` cannot match a filter that requires a type, and
`file://` URIs fail under scoped storage because the Core app can't read them. Hence the MediaStore
`content://` URI plus `FLAG_GRANT_READ_URI_PERMISSION` (`0x1`).

## Wire protocol

Key numbers are frozen and shared between `watchapp/package.json` (`messageKeys`) and
`android/.../PebbleProtocol.kt`. Android builds separately from the watchapp, so nothing checks
this at build time — a mismatch shows up as a watch that displays nothing, with no error.

| # | Key | Direction | Notes |
|---|-----|-----------|-------|
| 0 | `BG_MGDL` | → watch | always mg/dL on the wire |
| 1 | `TREND` | → watch | 0 none, 1 TripleDown … 5 Flat … 9 TripleUp |
| 2 | `DELTA_MGDL` | → watch | |
| 3 | `BG_EPOCH` | → watch | unix **seconds** |
| 4 | `UNITS_MMOL` | → watch | display preference only |
| 5 | `HIGH_MGDL` | → watch | in-range top, for colouring |
| 6 | `LOW_MGDL` | → watch | in-range bottom |
| 7 | `IOB_X100` | → watch | insulin on board ×100 |
| 8 | `COB_G` | → watch | grams, −1 when AAPS reports unavailable |
| 9 | `BASAL_X100` | → watch | *running* rate ×100, i.e. the temp basal if active |
| 10 | `LOOP_EPOCH` | → watch | unix seconds of last loop run |
| 11 | `LOOP_STATE` | → watch | 0 unknown, 1 suggested, 2 enacted |
| 12 | `PUMP_BATTERY` | → watch | %, −1 unknown |
| 13 | `PHONE_BATTERY` | → watch | %, −1 unknown |
| 14 | `RESERVOIR_X10` | → watch | units ×10, −1 unknown |
| 15 | `PUMP_TEXT` | → watch | AAPS short pump status |
| 16 | `REQUEST` | → phone | watch asks for current data |
| 17–21 | reserved | → phone | carbs, temp target, pump disconnect, confirm token |
| 22 | `BG_HISTORY` | → watch | byte array, see below |
| 23 | `HISTORY_STEP_MIN` | → watch | minutes per bucket |
| 24 | `PROFILE_TEXT` | → watch | active profile name |
| 25 | `TEMP_PROFILE` | → watch | profile switch active |
| 26 | `TBR_ACTIVE` | → watch | temp basal running |

Display keys resume at 22 because 16–21 were already frozen for the command block before the graph
was added.

`BG_HISTORY` is one byte per fixed 5-minute bucket, oldest first, 36 buckets = 3 hours. `0` means
no reading in that bucket and is drawn as a gap; otherwise mg/dL = value × 2. Fixed buckets rather
than raw points keep the x-axis honest — CGM readings are only nominally 5 minutes apart, and
plotting them evenly spaced would quietly compress a dropout into looking like normal sampling.

The full dictionary is roughly 280 bytes, so the watchapp opens a 512-byte inbox.

### Where the graph data comes from

**Phase 1 accumulates history on the phone**, so the graph starts empty on a fresh install and
fills in over about three hours. This isn't a shortcut — the AAPS status broadcast carries only the
current reading, and AAPS exposes no ContentProvider or other query interface for history (verified
against the running app: only Firebase, androidx-startup and FileProvider are declared).

Readings are deduped by timestamp, which matters because AAPS broadcasts on three separate events
(`EventLoopUpdateGui`, `EventAutosensCalculationFinished`, `EventOverviewBolusProgress`), so the
same reading arrives several times per CGM sample.

Phase 2 deletes `HistoryStore` outright: an in-AAPS plugin reads the glucose table directly, the way
the Garmin plugin does via `LoopHub.getGlucoseValues(from, ascending)`.

Everything travels in mg/dL and the watch converts, mirroring AAPS, whose internal glucose values
are always mg/dL.

Two things that are easy to get wrong:

- **`AapsStatusReceiver` must stay manifest-declared.** AAPS finds its targets with
  `PackageManager.queryBroadcastReceivers()`, which only returns manifest-declared receivers. A
  runtime-registered receiver is never discovered and receives nothing, silently.
- **The companion's package must appear in `watchapp/package.json`** under
  `pebble.companionApp.android.apps`. Otherwise every send returns `FailedNoPermissions`.

## Roadmap

Phase 2 moves the sender into a `PebblePlugin` inside AAPS, modelled on AAPS's existing
`plugins/sync/garmin/` — structurally the same problem, a non-Wear watch reached through a
phone-side SDK. That is what enables the watch to send anything back; there is no third-party
command channel into AAPS otherwise.

Intended command surface is AAPS's own `LoopHub` plus temp targets: carbs, pump
connect/disconnect, heart rate, refresh, and Eating Soon / Activity / Hypo / cancel.
**No bolus** — AAPS's Garmin plugin deliberately excludes insulin delivery, and inheriting that
line is both safer and far more likely to be accepted upstream.

The watchapp, UUID and wire protocol carry over unchanged. When AAPS gains the plugin, its
package IDs go **ahead** of the companion in the `companionApp` list (`info.nightscout.androidaps`,
`info.nightscout.aapspumpcontrol`, `info.nightscout.aapsclient`, `info.nightscout.aapsclient2`) —
the Pebble app binds to the first installed app in that list.
