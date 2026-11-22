# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## What this is

PebblAPS displays the current AndroidAPS glucose reading on a Pebble Time 2 (`emery`, 200x228).

```
AndroidAPS ──broadcast──▶ PebblAPS companion ──PebbleKit 2 (AIDL)──▶ Pebble app ──BT──▶ watchapp
```

Two independently-built halves that only agree by convention:

- `watchapp/` — Pebble C watchapp (not a watchface), plus a PebbleKit JS side that exists **only** to serve the Clay settings page.
- `android/` — companion app. Receives AAPS's `info.nightscout.androidaps.status` broadcast and relays it to the watch. It never touches Bluetooth; the Pebble mobile app owns the radio.

Phase 1 is read-only display. Phase 2 (see README "Roadmap") moves the sender into an in-AAPS `PebblePlugin` modelled on `plugins/sync/garmin/`; `PebbleProtocol.kt` and `WatchBridge.kt` are deliberately free of app-specific dependencies so they can migrate unchanged, and `HistoryStore` disappears entirely. Keep new phone-side logic out of those two files unless it belongs in AAPS.

This is a display convenience, not a medical device. Behaviour that prevents an old reading from looking current (the `STALE` greying, the graph's gap handling, the prediction divider) is a safety property, not styling — don't "simplify" it away.

## Commands

Watchapp (Pebble SDK does **not** run on Windows — use WSL):

```bash
cd watchapp
pebble build                      # release
PBLAPS_DEMO=1 pebble build        # emulator build with the sample-data cycler
pebble install --emulator emery
pebble install --cloudpebble      # to a real watch; needs `pebble login`
```

`PBLAPS_DEMO` is compiled out entirely when unset (`wscript` appends the define). Never ship a demo build. In demo mode: UP cycles in-range → low → high → stale → mmol → empty, DOWN clears, long-press SELECT toggles the graph layout (the emulator has no companion to deliver Clay settings).

Companion app — builds from **either Windows or WSL**. `android/local.properties` deliberately does
not set `sdk.dir`: AGP gives it precedence over `ANDROID_HOME`, so any absolute path there breaks
whichever of the two environments it does not point at. Each side supplies its own `ANDROID_HOME`
instead (Windows: user env var; WSL: exported from `~/.profile`, along with `JAVA_HOME`). Both work
with no manual setup:

```powershell
cd android
.\gradlew testDebugUnitTest
.\gradlew assembleDebug
.\gradlew testDebugUnitTest --tests "com.pebblaps.companion.PredictionParserTest"
```

Unit tests are JVM + Robolectric (for `Bundle`), no device needed.

The watchapp is the part that still requires WSL — the Pebble SDK has no Windows build.

Driving the emulator is worth it for any layout change — `pebble emu-button --emulator emery click
up` cycles the demo states (note the `click` verb), and `pebble send-app-message --emulator emery
--app-uuid fc44c4a5-3cb9-4269-a230-5a2aeaf9bb2f --int 0=222 ... --uint 4=1` injects an arbitrary
dictionary, which is the only way to reach states the demo cycler does not cover (a wide mmol/L
value, `No loop data`, a suggested-only loop). The `--app-uuid` is required or the message is
silently dropped.

## Wire protocol — the one cross-cutting invariant

Message key numbers are **frozen** and duplicated in two places that nothing checks at build time:

- `watchapp/package.json` → `pebble.messageKeys` (generates `MESSAGE_KEY_*` in C)
- `android/.../PebbleProtocol.kt` → `KEY_*`

A mismatch produces a watch that silently displays nothing. Change both, or neither. Keys 16–21 are reserved for the phase-2 command block, which is why display keys resume at 22.

Everything numeric travels in **mg/dL**; the watch converts for display (`prv_use_mmol()`), mirroring AAPS's own internal representation. Fractional values are scaled to integers (`IOB_X100`, `RESERVOIR_X10`) because Pebble's `snprintf` has no float support.

`BG_HISTORY` / `PRED_IOB` / `PRED_UAM` are byte arrays on a fixed 5-minute grid, one byte per bucket, oldest first: `0` = no data (drawn as a gap, never interpolated), otherwise `mg/dL = value * 2`. Bucket counts live in `PebbleProtocol.HISTORY_BUCKETS` / `FUTURE_BUCKETS` and must stay ≤ `HISTORY_MAX` / `FUTURE_MAX` in `main.c`.

`IOB_HISTORY` (34) shares that grid and window but **not** that encoding. Glucose can reserve `0` for "no data" because 0 mg/dL is impossible; 0 U of IOB is an ordinary reading, and IOB goes *negative* after a zero temp. So it is offset: `0` still means no data, otherwise `U × 10 = value - 51`, covering −5.0 U to +20.4 U. `PebbleProtocol.IOB_BYTE_OFFSET` and `IOB_BYTE_OFFSET` in `main.c` must agree.

Keys 13 (phone battery) and 15 (AAPS pump status text) are **retired but reserved**: the watch stopped displaying them, so nothing is sent, but the numbers must never be reused. Key 36 (`BOLUS_HISTORY`) is **reserved ahead of use** for phase 2.

The inbox is opened at 512 bytes for a dictionary of roughly 310.

## Things that break silently

- **`AapsStatusReceiver` must stay manifest-declared and exported.** AAPS discovers targets via `PackageManager.queryBroadcastReceivers()`, which only returns manifest-declared receivers. A runtime-registered one is never found and never errors.
- **`applicationId` must match `pebble.companionApp.android.apps` in `watchapp/package.json`**, or every send returns `FailedNoPermissions`.
- **A partial AAPS bundle must not blank the display.** `TizenPlugin` builds its bundle from independent sections and AAPS broadcasts on bolus and autosens events too, so a bundle can carry glucose and nothing else. `GlucoseSnapshot.fromAapsBundle` takes a `previous` snapshot and carries absent sections forward; presence is decided with `containsKey` (and `baseBasal` as the marker for the basal section), never by treating `0`/`-1` as a sentinel. Glucose itself is never carried forward.
- **Clay defaults are duplicated**: `defaultValue` in `src/pkjs/config.js` and `prv_default_settings()` in `main.c`. If they drift, the config page shows values the watch isn't using.
- **Font choice for the large readout.** `FONT_KEY_LECO_60_BOLD_NUMBERS_AM_PM` is used because `FONT_KEY_ROBOTO_BOLD_SUBSET_49` is digit-only and renders `6.2` as `62`. Check any replacement against a decimal value in the emulator.
- **`FailedDifferentAppOpen` is normal**, not a bug: AppMessage only reaches the foreground app on the watch. The broadcast path deliberately does not call `startAppOnTheWatch`.

## Android app shape

- `AapsStatusReceiver` → parse (`GlucoseSnapshot.fromAapsBundle`) → persist (`SnapshotStore`, `HistoryStore`) → send (`WatchBridge.pushWithHistory`) under `goAsync()` with an 8s cap (PebbleKit's own bind timeout is ~10s).
- `PebbleListenerService` replays the cached snapshot on **both** watch→phone `KEY_REQUEST` and `onAppOpened`, debounced to one send per 1.2s - which has to stay under the watch's shortest retry gap, or a genuine retry is swallowed as a duplicate. `onAppOpened` comes straight from the Pebble app, so the reply does not depend on the watch's request surviving the trip. It overrides `coroutineScope` to `Dispatchers.IO` — the base class defaults to `MainScope()`, and this path does cold `SharedPreferences` reads then waits on an AIDL round trip — and caps the send at 8s, because the AIDL request underneath has **no timeout of its own** and would otherwise hang forever, logging nothing after `watch requested an update`. The Pebble app's bind into this service is also what keeps the process alive — hence no foreground service.
- `DefaultPebbleSender`'s service bind is **lazy**: the constructor only builds a `SuspendingBindingConnection`, and `bindService` happens inside the first request. So the bind cannot be pre-warmed without actually sending; `onCreate` warms the SharedPreferences instead.
- `WatchBridge` is a process-wide singleton because `DefaultPebbleSender` binds a service and rebinding every five minutes would pay the bind cost each time.
- Every AAPS bundle extra is optional; `TizenPlugin` builds it from five sections that each return early. `fromAapsBundle` returns null only when glucose is unusable. Note `containsKey` guards — `getDouble` returns `0.0` for a missing key. The `high`/`low` extras arrive in the user's **display** unit, unlike every other glucose field, and are converted in `readThresholdMgdl`.
- `HistoryStore` dedupes by timestamp because AAPS broadcasts three times per CGM sample (`EventLoopUpdateGui`, `EventAutosensCalculationFinished`, `EventOverviewBolusProgress`). It keeps two series on one grid: glucose, keyed by the *reading's* timestamp, and IOB, keyed by the *broadcast's* wall clock. That difference is the point — those three broadcasts share one `glucoseTimeStamp` while carrying different IOB, so keying IOB on the reading would collapse them and discard the newest.
- **Individual boluses are not available in phase 1.** The AAPS bundle carries a single current `iob` and no treatment list, no IOB array, no `bolusIob`/`basalIob` split. Drawing bolus markers would mean inferring them from IOB jumps, which is inventing treatments on a glucose display — so the band shows IOB only until an in-AAPS plugin can read the treatments table. AAPS's own convention, for whoever builds that: manual boluses as blue triangles *on* the BG curve with the amount labelled, SMBs as blue triangles along the bottom, and the main graph's yellow line is insulin *activity*, not IOB.
- Debug-only `DebugTriggerReceiver` (in `src/debug/`, so it cannot exist in release) pushes synthetic readings over adb — see README "Testing" for the invocations, including `--ez fakeHistory true`.

## Watchapp shape

Single `Window` with one `Layer` and one `root_update_proc` — all rendering is immediate-mode drawing, no child layers. State is one `Snapshot` struct plus one `Settings` struct.

`inbox_received_callback` handles Clay settings *before* the `BG_MGDL` presence check, because settings arrive as their own AppMessage from PebbleKit JS and would otherwise be rejected as dataless. Settings persist as a single `persist_write_data` blob; `prv_load_settings()` applies defaults *before* reading, so adding a field later is non-breaking — which only holds while new fields are **appended** to `Settings`.

The snapshot persists under a second key (`SNAPSHOT_KEY 2`), so re-opening the app shows the last reading at once rather than the waiting screen. Three things about it are load-bearing:

- **A short or older blob is rejected outright**, unlike `Settings`. `Snapshot` holds arrays *and their lengths*, and a misread length draws garbage, so `prv_load_snapshot` requires both the exact byte count and a matching `SNAPSHOT_FORMAT`. **Bump `SNAPSHOT_FORMAT` on any change to `Snapshot`'s layout.**
- **`StoredSnapshot` is 216 bytes against a 256-byte `PERSIST_DATA_MAX_LENGTH`**, pinned by a compile-time assert (`snapshot_fits_in_persist`). Only 40 bytes are left: phase 2's `bolus_history[32]` plus its length would land at 252. Past that the blob has to be split across keys or packed.
- **A restored graph must be re-anchored to now** — `prv_age_buckets`. The bucket arrays carry no timestamps; `draw_graph` places them by index alone and puts the "now" divider at `history_len`, so an array restored unchanged plots its newest reading as if it had just arrived, beside a value the STALE rules have correctly greyed. Buckets run oldest first, so time passing shifts them *towards index 0* and empties the newest slots, which draw as a gap. `saved_at` (not `bg_epoch`) is the anchor, because the phone builds buckets against its send time. Predictions are dropped entirely rather than shifted.

Writes are gated on `bg_epoch` changing, since AAPS broadcasts three times per CGM sample, with `deinit()` catching whatever moved in between. `SNAPSHOT_PERSIST_ENABLED` is false in demo builds so sample data never reaches flash.

One request at open is not enough: the first `request_update()` goes out from `init()` before the event loop runs and usually before the phone has finished binding, and every way it can fail is silent. `prv_start_refresh()` retries on a backoff (`REFRESH_BACKOFF_MS`) until a message with `BG_MGDL` arrives, and `outbox_failed_callback` plus the `connection_service` reconnect handler both re-arm it.

The insulin band under the graph is IOB only, and only when `iob_history_len > 0` — the plot keeps its full height otherwise. It has its own scale (never less than 1.00 U tall) and its own zero line, and is drawn as columns rather than a polyline for the same reason the readings above are dots: a line would invent insulin across a gap.

Trend arrows are drawn geometrically (`TREND_ANGLE_EIGHTHS` / `TREND_SHAFTS`) rather than typeset — no system font has dependable arrow coverage, and double/triple arrows share one path.

## Reference material (gitignored, not part of this project)

- `reference-files/AndroidAPSdocs/` — AAPS docs, including a `PebbleKitAndroid2` copy.
- `reference-files/pebbleDocs/` — Pebble SDK documentation source.
- `pebble-watchface-agent-skill/` — upstream sample watchface projects.
