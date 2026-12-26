# Pebblescout (Nightscout standalone app)

![Pebblescout: Nightscout glucose and loop data on Pebble, and on your watchface](watchapp/store/banner_720x320.png)

Your Nightscout glucose and loop data on a Pebble Time 2 or Pebble Round 2 (beta), and on the watchface you already use.

Pebblescout talks straight to your Nightscout site from the Pebble phone app. There is no companion
app to install and nothing to run on your loop phone, and it only ever reads.

**[Get it on the Pebble app store](https://apps.repebble.com/b5d83b70a4df457e86cfcf66)**
or [download the latest release](https://github.com/DarynHM/Pebblescout/releases/latest).

> **Display only. Not a medical device.** Don't use it for dosing decisions or as a low or high
> alarm. Your CGM app, your loop and Nightscout itself remain the source of truth.

## What it does

- **Glucose at a glance:** current value, trend arrow, change and age, in mg/dL or mmol/L.
- **A two-hour graph** with your loop's predictions, boluses, SMBs and insulin on board.
- **Loop and pump:** IOB, COB, basal, time since the last loop run, profile, reservoir and pump
  battery. A CGM-only site works too; those fields show `--`.
- **Details screen:** predicted glucose, target, autosens, temp basal, and how old your cannula,
  sensor, insulin and pump battery are.
- **Lists:** insulin entries and carbs from the last 24 hours, and readings from the last 2 hours.
- **Touch and buttons:** swipe or press UP/DOWN to move between screens, pull down or press SELECT to
  refresh.
- **Never passes off an old reading as current:** after 15 minutes it greys out and says `STALE`.
- **Your choice of layout, colours and animations** on the settings page, including which screens to show
  and in what order.
- **Your language:** English, German, Spanish, French, Russian, Chinese (Simplified) or Japanese.

## Screenshots

<p>
  <img src="watchapp/store/emery_standard_1_in_range.png" width="200" alt="In range: 6.2 mmol/L with a two-hour graph">
  <img src="watchapp/store/emery_standard_2_low.png" width="200" alt="Low: 3.2 mmol/L, falling fast">
  <img src="watchapp/store/emery_standard_3_high.png" width="200" alt="High: 13.5 mmol/L, rising fast">
</p>
<p>
  <img src="watchapp/store/screenshot_2_details.png" width="200" alt="Loop details and site ages">
  <img src="watchapp/store/screenshot_3_insulin.png" width="200" alt="Insulin entries from the last 24 hours">
  <img src="watchapp/store/screenshot_5_readings.png" width="200" alt="The last two hours of readings">
</p>

Pebble Time 2, with demo data. Glucose colours and the target range are your own to set.

## Complications: your glucose on other watchfaces

Pebblescout is also a Pebble **plugin**, so any watchface that supports complications can show your
readings with Pebblescout closed. Pebble's plugins are still in preview, so expect changes.

You need the Pebble mobile app 2.0.0 or later.

1. Install Pebblescout and enter your Nightscout site in its settings.
2. In the Pebble app, open **Settings → Plugins → Complications** and pick a reading.
3. Use a watchface that shows complications. If the Pebble app asks whether Pebblescout may connect
   to your site, or whether a face may read your glucose, allow it.

| Reading | What it shows |
|---|---|
| Glucose, delta, trend | The current value, its change, and the trend, as an arrow on faces that show pictures or in words ("Rising"). |
| Reading time | When the reading was taken. Worth showing beside the glucose. |
| History | Two hours of readings, for faces that draw a graph. |
| IOB, COB, eventual | Insulin and carbs on board, and the loop's predicted glucose. |
| Reservoir, pump battery | What is left. |
| Last loop | When the loop last ran. |

**Old values disappear.** Glucose, trend and history are withdrawn once the reading is more than 15
minutes old, and the loop and pump values once they are more than 14, so the face shows `--`. An arrow
is replaced by a dash, since a face may go on drawing a picture that is simply taken away.
**There is one case this cannot cover:** if your watch loses its Bluetooth connection, a face may
keep showing the last number it was given with nothing to say it is old.

## Setup

1. **Make a read-only token.** In Nightscout, open *Admin Tools*, add a subject with only the
   `readable` role, and copy its access token. Skip this if your site is public. Never use your
   `API_SECRET`.
2. **Install Pebblescout** from the [Pebble app store](https://apps.repebble.com/b5d83b70a4df457e86cfcf66).
   Or download the `.pbw` from the [latest release](https://github.com/DarynHM/Pebblescout/releases/latest)
   and open it with the Pebble app, or [build it yourself](docs/REFERENCE.md#building).
3. **Open its settings** in the Pebble app and enter your site's address and the token.
4. **Allow the connection** if the Pebble app asks. Until you do, the watch may say
   `Allow site in Pebble app`.

Your site address and token stay on your phone. They are never sent to the watch.

## More

- [docs/REFERENCE.md](docs/REFERENCE.md): every setting, what each part of the display means,
  building, testing and the wire protocol.
- [LICENSE](LICENSE)
- The full-screen digits are from [Barlow](https://github.com/jpt/barlow), under the
  [SIL Open Font License](watchapp/tools/fonts/OFL.txt).

Pebblescout is an independent project and is not affiliated with Nightscout, AndroidAPS or Pebble.
