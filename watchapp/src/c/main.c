// Pebblescout - Nightscout status display for Pebble Time 2 (emery, 200x228).
//
// All data arrives over AppMessage from this app's own PebbleKit JS, which
// polls the Nightscout REST API on the phone. Everything on the wire is mg/dL;
// the conversion to mmol/L happens here so the wire format never depends on a
// display preference.
//
// Each data message is a complete snapshot: a field the JS could not read is
// left out of the message and shown here as unknown, never carried forward.

#include <pebble.h>

#include "big_digits.h"
#include "text.h"

// Anything older than this is not presented as a current reading.
#define STALE_AFTER_SECONDS (15 * 60)

#define MGDL_PER_MMOL 18

// Must match PebbleProtocol.HISTORY_BUCKETS / FUTURE_BUCKETS on the phone.
#define HISTORY_MAX 32
#define FUTURE_MAX 16

// A loop run older than this is flagged; mirrors the AAPS watchface convention,
// since the loop data in Nightscout is normally uploaded by AAPS.
#define LOOP_WARN_MINUTES 14

// Height of the insulin strip under the plot, when there is IOB to draw.
#define INSULIN_BAND_H 22

// Must match PebbleProtocol.IOB_BYTE_OFFSET. One byte per bucket as with
// glucose, but glucose can reserve 0 for "no data" because 0 mg/dL is
// impossible, whereas 0 U of IOB is an ordinary reading and IOB goes negative
// after a zero temp. Hence the shift: tenths of a unit = value - offset.
#define IOB_BYTE_OFFSET 51

// Must match BOLUS_LIST_MAX / CARB_LIST_MAX / LIST_ENTRY_BYTES / SMB_FLAG in
// model.js.
#define BOLUS_LIST_MAX 24
#define CARB_LIST_MAX 12
// Must match READING_LIST_MAX in model.js.
#define READING_LIST_MAX 24
#define LIST_ENTRY_BYTES 6
#define LIST_SMB_FLAG 0x8000

static Window *s_window;
static Layer *s_root_layer;
// The second screen (loop details, consumable ages). Created with the main
// window and pushed on demand; NULL layer while it is not loaded.
static Window *s_details_window;
static Layer *s_details_layer;

// Third and fourth screens: one list each, same drawing code.
typedef enum { LIST_BOLUS = 0, LIST_CARBS, LIST_READINGS, LIST_KINDS } ListKind;
static Window *s_list_window[LIST_KINDS];
static Layer *s_list_layer[LIST_KINDS];

// Both screens draw from the same state, so anything that changes it redraws
// whichever is loaded.
static void prv_mark_dirty(void) {
  layer_mark_dirty(s_root_layer);
  if (s_details_layer) layer_mark_dirty(s_details_layer);
  for (int i = 0; i < LIST_KINDS; i++) {
    if (s_list_layer[i]) layer_mark_dirty(s_list_layer[i]);
  }
}

// ---------------------------------------------------------------------------
// Animation
// ---------------------------------------------------------------------------
//
// A handful of short tweens, each a custom Animation whose only job is to
// record its progress and redraw; the draw code reads the progress. All are
// brief and stop on their own, so nothing animates while the app sits open.
//
// What is never animated: a glucose value. A number counting from the old
// reading to the new one would show values that were never measured.

typedef enum {
  TW_REVEAL = 0,  // the graph wipes in left to right when data first appears
  TW_PULSE,       // a new live reading: ring on the newest dot, arrow nudge
  TW_WAIT,        // bouncing dots on the waiting screen
  TW_LIST,        // list rows slide in when a list screen opens
  TW_SCROLL,      // a list pages up or down: the whole page slides out and in
  TW_HINT,        // the edge arrows flash: pop in white, fade through grey
  TW_SPIN,        // pull to refresh: the spinner while the fetch runs
  TW_DONE,        // pull to refresh: the result badge, then it retracts
  TW_COUNT
} TweenId;

// Pull to refresh. A downward drag shows a badge that follows the finger;
// letting go past PULL_TRIGGER asks the phone for a fresh fetch (SELECT does
// the same). The badge spins until the answer to this pull arrives - data or a
// status carrying its id, not just any message - then shows a tick or a "!"
// and retracts. Its own timer gives up on an answer that never comes.
typedef enum { PULL_IDLE = 0, PULL_DRAG, PULL_LOADING, PULL_DONE } PullState;
static PullState s_pull;
static int s_pull_dy;     // finger travel while dragging, px
static bool s_pull_ok;    // PULL_DONE: data arrived, rather than a status or no answer
// Set while a manual refresh is outstanding, so retries keep asking for a
// fresh fetch instead of the phone's cached copy.
static bool s_force_refresh;
static uint32_t s_refresh_id;  // the pull being waited on
static AppTimer *s_pull_timer;
#define PULL_TRIGGER 60
// Longer than the JS takes to give up on a fetch (FETCH_TIMEOUT_MS), so its
// answer arrives even when it is only to say Nightscout did not reply.
#define PULL_TIMEOUT_MS 25000
#define PULL_DONE_MS 900

typedef struct {
  Animation *anim;
  AnimationProgress progress;
  int frame;  // tween_frame at the last redraw
} Tween;

static Tween s_tw[TW_COUNT];

// How long the waiting dots bounce before settling: long enough to cover a
// normal first fetch, short enough not to run on at a phone that never answers.
#define WAIT_DOTS_MS 30000

static bool prv_animations_on(void);

// Every redraw is of the whole screen, so the two tweens that run for up to
// half a minute redraw at about 15 frames a second, not the system's 30.
#define LONG_TWEEN_FRAME_MS 66

static int tween_scaled(TweenId id, int scale);

// A number that changes only when the draw code would draw something different.
// Must agree with what draw_hints and draw_pull make of the progress.
static int tween_frame(TweenId id) {
  switch (id) {
    case TW_HINT: {
      const int t = tween_scaled(id, 100);
      return (t >= 20) + (t >= 50) + (t >= 75);
    }
    case TW_DONE: {  // the result holds still for the first half, or throughout
      const int t = tween_scaled(id, 100);
      return prv_animations_on() && t > 50 ? t : 0;
    }
    case TW_SPIN: return tween_scaled(id, PULL_TIMEOUT_MS / LONG_TWEEN_FRAME_MS);
    case TW_WAIT: return tween_scaled(id, WAIT_DOTS_MS / LONG_TWEEN_FRAME_MS);
    default: return (int)s_tw[id].progress;
  }
}

static void tween_update(Animation *animation, const AnimationProgress progress) {
  Tween *t = animation_get_context(animation);
  const TweenId id = (TweenId)(t - s_tw);
  t->progress = progress;
  const int frame = tween_frame(id);
  if (frame == t->frame) return;
  t->frame = frame;
  // These two show on the main screen alone; no other screen redraws for them.
  if (id == TW_REVEAL || id == TW_PULSE) {
    layer_mark_dirty(s_root_layer);
  } else {
    prv_mark_dirty();
  }
}

static const AnimationImplementation s_tween_impl = { .update = tween_update };

// The system destroys a custom animation once it is unscheduled or finishes,
// so this only forgets the pointer.
static void tween_start(TweenId id, uint32_t duration_ms, AnimationCurve curve,
                        uint32_t play_count);

static void tween_stopped(Animation *animation, bool finished, void *context) {
  Tween *t = context;
  if (t->anim == animation) t->anim = NULL;
  // Only a tween that ran out moves the pull on; one stopped early was
  // replaced or cancelled by whoever already set the next state.
  if (finished && t == &s_tw[TW_DONE] && s_pull == PULL_DONE) {
    s_pull = PULL_IDLE;
  }
  prv_mark_dirty();
}

static void tween_stop(TweenId id) {
  if (s_tw[id].anim) animation_unschedule(s_tw[id].anim);
  s_tw[id].anim = NULL;
}

static void tween_start(TweenId id, uint32_t duration_ms, AnimationCurve curve,
                        uint32_t play_count) {
  tween_stop(id);
  // With animations off only TW_DONE still runs: it is how long the pull
  // badge's result shows, and draw_pull keeps it still.
  if (!prv_animations_on() && id != TW_DONE) return;
  Animation *a = animation_create();
  if (!a) return;
  animation_set_duration(a, duration_ms);
  animation_set_curve(a, curve);
  animation_set_implementation(a, &s_tween_impl);
  animation_set_handlers(a, (AnimationHandlers) { .stopped = tween_stopped }, &s_tw[id]);
  if (play_count != 1) animation_set_play_count(a, play_count);
  s_tw[id].anim = a;
  s_tw[id].progress = 0;
  s_tw[id].frame = -1;
  animation_schedule(a);
}

static bool tween_running(TweenId id) {
  return s_tw[id].anim != NULL;
}

// Progress scaled to 0..scale.
static int tween_scaled(TweenId id, int scale) {
  return (int)(((int32_t)s_tw[id].progress * scale) / ANIMATION_NORMALIZED_MAX);
}

// 0 -> peak -> 0 over the tween, as a half sine.
static int tween_bump(TweenId id, int peak) {
  const int32_t angle = ((int32_t)s_tw[id].progress * (TRIG_MAX_ANGLE / 2)) /
                        ANIMATION_NORMALIZED_MAX;
  return (int)((sin_lookup(angle) * peak) / TRIG_MAX_RATIO);
}
static AppTimer *s_age_timer;
static AppTimer *s_refresh_timer;

typedef struct {
  bool has_data;
  int bg_mgdl;
  int trend;       // 0 none, 1 TripleDown .. 5 Flat .. 9 TripleUp
  bool has_delta;  // false when the previous reading was too far back to compare
  int delta_mgdl;
  int32_t bg_epoch;  // unix seconds of the reading
  bool mmol;
  int high_mgdl;
  int low_mgdl;

  int iob_x100;
  bool has_iob;
  int cob_g;        // -1 when unknown
  int basal_x100;   // -1 when unknown
  bool tbr_active;

  int32_t loop_epoch;
  int loop_state;   // 0 unknown, 1 suggested, 2 enacted

  int pump_battery;   // -1 unknown
  int reservoir_x10;  // -1 unknown

  char profile_text[24];
  bool temp_profile;

  uint8_t history[HISTORY_MAX];
  int history_len;
  int history_step_min;

  // IOB over the same window and grid as history, for the insulin band.
  uint8_t iob_history[HISTORY_MAX];
  int iob_history_len;

  // The loop's predBGs, same encoding as history but running forward from now.
  uint8_t pred_iob[FUTURE_MAX];
  int pred_iob_len;
  uint8_t pred_uam[FUTURE_MAX];
  int pred_uam_len;
} Snapshot;

static Snapshot s_snap;

// Insulin delivered per bucket, on the same grid as Snapshot.history: 0 = none,
// otherwise U x10. Kept out of Snapshot because Snapshot's persisted form has
// no room left under PERSIST_DATA_MAX_LENGTH; it is stored under its own key.
typedef struct {
  uint8_t bolus[HISTORY_MAX];
  int bolus_len;
  uint8_t smb[HISTORY_MAX];
  int smb_len;
} Treatments;

static Treatments s_tx;

// What the details screen shows. Like Snapshot, rebuilt from scratch by every
// data message: 0 means "not in this message" for each field. Glucose values
// are mg/dL as everywhere else on the wire.
typedef struct {
  int eventual_mgdl;
  int target_mgdl;
  int sens_x100;      // autosens ratio x100
  int32_t tbr_end;    // unix seconds the running temp basal ends
  char reason[32];    // "ISF 50 CR 8 Dev -9 BGI -1.2", in the loop's own units
  // Unix seconds of the last logged change, from Nightscout careportal events.
  int32_t cage;       // cannula (Site Change)
  int32_t sage;       // sensor (Sensor Start / Sensor Change)
  int32_t iage;       // insulin (Insulin Change)
  int32_t bage;       // pump battery (Pump Battery Change)
} Details;

static Details s_det;

// The list screens: the last day's insulin entries (U x100, LIST_SMB_FLAG set
// on SMBs) and carbs (g), newest first, packed as the JS sends them - per
// entry a uint32 epoch then a uint16 value, little-endian. known[] is false
// when the list was not in the message. Rebuilt by every data message.
typedef struct {
  uint8_t bolus[BOLUS_LIST_MAX * LIST_ENTRY_BYTES];
  uint8_t carbs[CARB_LIST_MAX * LIST_ENTRY_BYTES];
  uint8_t n[LIST_KINDS];
  bool known[LIST_KINDS];
} Lists;

static Lists s_lists;

// The readings list's entries (mg/dL), in the same packing. Its count and
// known flag live in s_lists with the others, but the bytes do not fit in
// that blob, so they persist under their own key.
static uint8_t s_reading_bytes[READING_LIST_MAX * LIST_ENTRY_BYTES];

static uint8_t *prv_list_bytes(ListKind kind) {
  switch (kind) {
    case LIST_BOLUS: return s_lists.bolus;
    case LIST_CARBS: return s_lists.carbs;
    default: return s_reading_bytes;
  }
}

static int prv_list_max(ListKind kind) {
  switch (kind) {
    case LIST_BOLUS: return BOLUS_LIST_MAX;
    case LIST_CARBS: return CARB_LIST_MAX;
    default: return READING_LIST_MAX;
  }
}

// Short problem report from the JS ("Nightscout 401: check token"). Not
// persisted: it describes the link right now, and clears with the next good
// data message.
static char s_status_text[64];  // twice what fits, for two-byte letters
// Amber: red this small is hard to read on black.
#define STATUS_COLOUR GColorChromeYellow

// ---------------------------------------------------------------------------
// Settings (Clay)
// ---------------------------------------------------------------------------

#define SETTINGS_KEY 1

typedef enum {
  UNITS_FOLLOW_SERVER = 0,
  UNITS_MGDL = 1,
  UNITS_MMOL = 2,
} UnitsSetting;

// What a position after the main screen holds. On the wire and in flash: the values
// must match screenSelect() in config.js.
typedef enum { SCREEN_NONE = 0, SCREEN_DETAILS, SCREEN_BOLUS, SCREEN_CARBS, SCREEN_READINGS, SCREEN_IDS } ScreenId;
#define SCREEN_SLOTS 4  // a round watch uses the first three

typedef struct {
  bool show_graph;
  uint8_t units;        // UnitsSetting
  GColor colour_low;
  GColor colour_in_range;
  GColor colour_high;
  // Appended, not inserted: prv_load_settings relies on a shorter stored blob
  // leaving any newer field at its default.
  bool show_insulin;
  // Element visibility. The glucose value, trend, delta and age are not on
  // this list: they carry the reading and its staleness, so they always show.
  bool show_time;
  bool show_treatment_row;  // IOB, COB, basal
  bool show_loop_row;       // loop age, profile
  bool show_pump;           // reservoir and pump battery footer
  bool show_boluses;
  bool show_predictions;
  bool animations;          // tweens and sliding window transitions
  bool back_closes;         // BACK closes the app from any screen, not just the main one
  bool graph_line;          // readings joined by a line, rather than dots
  bool graph_rim;           // the graph round the rim; round watches only
  uint8_t screens[SCREEN_SLOTS];  // ScreenId, in the order swiped through
  bool one_page;            // lists show only their first page
  uint8_t language;         // Language
} Settings;

static Settings s_settings;

// Must match the defaultValue entries in src/pkjs/config.js, otherwise the
// config page shows different values from the ones actually in use before the
// user has saved anything.
static void prv_default_settings(void) {
  s_settings.show_graph = true;
  s_settings.units = UNITS_FOLLOW_SERVER;
  s_settings.colour_low = GColorRed;
  s_settings.colour_in_range = GColorGreen;
  s_settings.colour_high = GColorYellow;
  s_settings.show_insulin = true;
  s_settings.show_time = true;
  s_settings.show_treatment_row = true;
  s_settings.show_loop_row = true;
  s_settings.show_pump = true;
  s_settings.show_boluses = true;
  s_settings.show_predictions = true;
  s_settings.animations = true;
  s_settings.back_closes = false;
  s_settings.graph_line = PBL_IF_ROUND_ELSE(true, false);
  s_settings.graph_rim = false;
  // Without the details screen on round, which has none.
  const uint8_t screens[SCREEN_SLOTS] = {
#ifndef PBL_ROUND
    SCREEN_DETAILS,
#endif
    SCREEN_BOLUS, SCREEN_CARBS, SCREEN_READINGS
  };
  memcpy(s_settings.screens, screens, sizeof(screens));
  s_settings.one_page = false;
  s_settings.language = LANG_UNSET;
}

static bool prv_animations_on(void) {
  return s_settings.animations;
}

// NULL for an empty position, and for the details screen on a round watch.
static Window *prv_screen_window(uint8_t screen) {
  switch (screen) {
    case SCREEN_DETAILS: return s_details_window;
    case SCREEN_BOLUS: return s_list_window[LIST_BOLUS];
    case SCREEN_CARBS: return s_list_window[LIST_CARBS];
    case SCREEN_READINGS: return s_list_window[LIST_READINGS];
    default: return NULL;
  }
}

// The screen after this one in the chosen order, or NULL if it is the last. A
// repeated screen counts only where it comes first: a window already on the stack
// must not be pushed again.
static Window *prv_next_screen(Window *from) {
  bool passed = from == s_window;
  for (int i = 0; i < SCREEN_SLOTS; i++) {
    Window *window = prv_screen_window(s_settings.screens[i]);
    if (!window) continue;
    bool repeated = false;
    for (int j = 0; j < i; j++) {
      if (s_settings.screens[j] == s_settings.screens[i]) repeated = true;
    }
    if (repeated) continue;
    if (passed) return window;
    if (window == from) passed = true;
  }
  return NULL;
}

static void prv_load_settings(void) {
  prv_default_settings();
  // Partial reads leave the defaults in place for anything the stored struct
  // did not cover, which is what makes adding a setting later non-breaking.
  persist_read_data(SETTINGS_KEY, &s_settings, sizeof(s_settings));
  s_language = s_settings.language;
}

static void prv_save_settings(void) {
  persist_write_data(SETTINGS_KEY, &s_settings, sizeof(s_settings));
}

// ---------------------------------------------------------------------------
// Snapshot persistence
//
// The last reading is kept in watch flash so re-opening the app shows it at
// once instead of the waiting screen, which otherwise stands until a round trip
// to the phone completes - seconds at best, minutes if the first request is
// lost.
//
// Unlike Settings, a short or older blob is rejected outright rather than read
// partially. Settings gets away with a partial read because its fields are
// scalars only ever appended to; Snapshot holds arrays and their lengths, and a
// misread length draws garbage.
// ---------------------------------------------------------------------------

// A demo build must never leave sample data in flash for a later real build to
// restore, and its cycler wants to start from the documented empty state.
#ifdef PBLNS_DEMO
#define SNAPSHOT_PERSIST_ENABLED false
#else
#define SNAPSHOT_PERSIST_ENABLED true
#endif

#define SNAPSHOT_KEY 2
// Bump on any change to Snapshot's layout: this is what invalidates a blob
// written by an older build. 3 added has_delta and has_iob.
#define SNAPSHOT_FORMAT 3

typedef struct {
  uint16_t format;
  int32_t saved_at;  // when the data arrived; anchors the history buckets
  Snapshot snap;
} StoredSnapshot;

// One persist value is capped at PERSIST_DATA_MAX_LENGTH. Snapshot has grown
// before and will again, so fail the build rather than the write.
typedef char snapshot_fits_in_persist[
    (sizeof(StoredSnapshot) <= PERSIST_DATA_MAX_LENGTH) ? 1 : -1];

// The bolus and SMB buckets, under their own key because StoredSnapshot has no
// room for them. Same rules as the snapshot: exact size and format or nothing,
// and re-anchored to now on load. Bump TREATMENTS_FORMAT on any layout change.
#define TREATMENTS_KEY 3
#define TREATMENTS_FORMAT 1

typedef struct {
  uint16_t format;
  int32_t saved_at;
  Treatments tx;
} StoredTreatments;

typedef char treatments_fit_in_persist[
    (sizeof(StoredTreatments) <= PERSIST_DATA_MAX_LENGTH) ? 1 : -1];

// The details screen, under its own key for the same reason. Nothing in it is
// bucketed, so there is nothing to re-anchor: the ages are absolute epochs and
// the loop fields sit under the loop age the screen already shows. Bump
// DETAILS_FORMAT on any change to Details.
#define DETAILS_KEY 4
// 2 added the bolus and carb lists; 3 moved them out to LISTS_KEY.
#define DETAILS_FORMAT 3

typedef struct {
  uint16_t format;
  Details det;
} StoredDetails;

typedef char details_fit_in_persist[
    (sizeof(StoredDetails) <= PERSIST_DATA_MAX_LENGTH) ? 1 : -1];

// The lists, under their own key: with SMBs in the bolus list they no longer
// fit beside Details. Entries carry absolute epochs, so nothing to re-anchor.
#define LISTS_KEY 5
// 2: a third count and known flag, for the readings list.
#define LISTS_FORMAT 2

typedef struct {
  uint16_t format;
  Lists lists;
} StoredLists;

typedef char lists_fit_in_persist[
    (sizeof(StoredLists) <= PERSIST_DATA_MAX_LENGTH) ? 1 : -1];

// The readings list's bytes. Only trusted together with a LISTS_KEY blob that
// loaded, since that holds its count.
#define READINGS_KEY 6
#define READINGS_FORMAT 1

typedef struct {
  uint16_t format;
  uint8_t bytes[READING_LIST_MAX * LIST_ENTRY_BYTES];
} StoredReadings;

typedef char readings_fit_in_persist[
    (sizeof(StoredReadings) <= PERSIST_DATA_MAX_LENGTH) ? 1 : -1];

// Kept off the stack: these are a few hundred bytes and the app stack is not
// somewhere to spend that.
static StoredSnapshot s_stored;
static StoredTreatments s_stored_tx;
static StoredDetails s_stored_det;
static StoredLists s_stored_lists;
static StoredReadings s_stored_readings;

// bg_epoch of the blob currently on flash. The JS polls more often than the
// CGM produces readings, so gating on this skips writes of an unchanged reading.
static int32_t s_saved_epoch;

// Whether what is on screen came off flash rather than from the phone. Only
// affects the age marker, and clears the moment a live message lands.
static bool s_from_cache;

// When the data on screen arrived, and whether flash has it yet. Saving is
// skipped when it does: besides the wasted writes, stamping old buckets with a
// new time would make them look newer on the next open.
static int32_t s_data_at;
static bool s_unsaved;

static void prv_save_snapshot(void) {
  if (!SNAPSHOT_PERSIST_ENABLED) return;
  if (!s_snap.has_data || !s_unsaved) return;
  s_stored.format = SNAPSHOT_FORMAT;
  s_stored.saved_at = s_data_at;
  s_stored.snap = s_snap;
  persist_write_data(SNAPSHOT_KEY, &s_stored, sizeof(s_stored));

  s_stored_tx.format = TREATMENTS_FORMAT;
  s_stored_tx.saved_at = s_data_at;
  s_stored_tx.tx = s_tx;
  persist_write_data(TREATMENTS_KEY, &s_stored_tx, sizeof(s_stored_tx));

  s_stored_det.format = DETAILS_FORMAT;
  s_stored_det.det = s_det;
  persist_write_data(DETAILS_KEY, &s_stored_det, sizeof(s_stored_det));

  s_stored_lists.format = LISTS_FORMAT;
  s_stored_lists.lists = s_lists;
  persist_write_data(LISTS_KEY, &s_stored_lists, sizeof(s_stored_lists));

  s_stored_readings.format = READINGS_FORMAT;
  memcpy(s_stored_readings.bytes, s_reading_bytes, sizeof(s_reading_bytes));
  persist_write_data(READINGS_KEY, &s_stored_readings, sizeof(s_stored_readings));

  s_saved_epoch = s_snap.bg_epoch;
  s_unsaved = false;
}

// Re-anchors a restored bucket array to now.
//
// The buckets carry no timestamps - draw_graph places them by index alone and
// puts the "now" divider at history_len - so an array restored unchanged would
// plot its newest reading as though it had just arrived, beside a value the
// STALE rules have correctly greyed out. Buckets run oldest first, so time
// passing moves every sample towards index 0 and empties the newest slots at
// the end. Those become 0, which draw_graph already renders as a gap, leaving
// an honest hole between the last real reading and now.
static void prv_age_buckets(uint8_t *buckets, int len, int elapsed) {
  if (elapsed <= 0 || len <= 0) return;
  if (elapsed >= len) {
    memset(buckets, 0, len);
    return;
  }
  memmove(buckets, buckets + elapsed, len - elapsed);
  memset(buckets + len - elapsed, 0, elapsed);
}

// The bucket width in minutes, accepted only in a sane range: it is a divisor
// and it comes off the wire and off flash.
static int prv_step_min(int value) {
  return (value >= 1 && value <= 60) ? value : 5;
}

// Whole buckets elapsed since a blob was written. A clock that moved backwards
// must not scroll the graph the wrong way.
static int prv_elapsed_buckets(int32_t saved_at) {
  int elapsed = (int)(time(NULL) - (time_t)saved_at) / (prv_step_min(s_snap.history_step_min) * 60);
  return elapsed < 0 ? 0 : elapsed;
}

static int prv_clamp_len(int len, int max) {
  return (len < 0) ? 0 : (len > max ? max : len);
}

static void prv_load_snapshot(void) {
  if (!SNAPSHOT_PERSIST_ENABLED) return;
  int read = persist_read_data(SNAPSHOT_KEY, &s_stored, sizeof(s_stored));
  if (read != (int)sizeof(s_stored)) return;
  if (s_stored.format != SNAPSHOT_FORMAT) return;
  if (!s_stored.snap.has_data) return;

  s_snap = s_stored.snap;
  s_saved_epoch = s_snap.bg_epoch;
  s_from_cache = true;

  s_snap.history_step_min = prv_step_min(s_snap.history_step_min);
  s_snap.history_len = prv_clamp_len(s_snap.history_len, HISTORY_MAX);
  s_snap.iob_history_len = prv_clamp_len(s_snap.iob_history_len, HISTORY_MAX);

  const int elapsed = prv_elapsed_buckets(s_stored.saved_at);
  prv_age_buckets(s_snap.history, s_snap.history_len, elapsed);
  prv_age_buckets(s_snap.iob_history, s_snap.iob_history_len, elapsed);

  // A restored forecast is stale by definition, and the rule the inbox applies
  // on every message - a forecast must never linger looking current - applies
  // here too. Dropping beats shifting a curve the next message replaces
  // wholesale anyway.
  s_snap.pred_iob_len = 0;
  s_snap.pred_uam_len = 0;

  // Treatments only make sense beside the snapshot they were saved with.
  read = persist_read_data(TREATMENTS_KEY, &s_stored_tx, sizeof(s_stored_tx));
  if (read == (int)sizeof(s_stored_tx) && s_stored_tx.format == TREATMENTS_FORMAT) {
    s_tx = s_stored_tx.tx;
    s_tx.bolus_len = prv_clamp_len(s_tx.bolus_len, HISTORY_MAX);
    s_tx.smb_len = prv_clamp_len(s_tx.smb_len, HISTORY_MAX);
    const int tx_elapsed = prv_elapsed_buckets(s_stored_tx.saved_at);
    prv_age_buckets(s_tx.bolus, s_tx.bolus_len, tx_elapsed);
    prv_age_buckets(s_tx.smb, s_tx.smb_len, tx_elapsed);
  }

  read = persist_read_data(DETAILS_KEY, &s_stored_det, sizeof(s_stored_det));
  if (read == (int)sizeof(s_stored_det) && s_stored_det.format == DETAILS_FORMAT) {
    s_det = s_stored_det.det;
    s_det.reason[sizeof(s_det.reason) - 1] = '\0';
  }

  read = persist_read_data(LISTS_KEY, &s_stored_lists, sizeof(s_stored_lists));
  if (read == (int)sizeof(s_stored_lists) && s_stored_lists.format == LISTS_FORMAT) {
    s_lists = s_stored_lists.lists;
    for (int i = 0; i < LIST_KINDS; i++) {
      if (s_lists.n[i] > prv_list_max((ListKind)i)) s_lists.n[i] = prv_list_max((ListKind)i);
    }
    read = persist_read_data(READINGS_KEY, &s_stored_readings, sizeof(s_stored_readings));
    if (read == (int)sizeof(s_stored_readings) && s_stored_readings.format == READINGS_FORMAT) {
      memcpy(s_reading_bytes, s_stored_readings.bytes, sizeof(s_reading_bytes));
    } else {
      // A count with no bytes behind it would draw garbage.
      s_lists.n[LIST_READINGS] = 0;
      s_lists.known[LIST_READINGS] = false;
    }
  }

  APP_LOG(APP_LOG_LEVEL_INFO, "restored bg=%d age=%ds buckets_dropped=%d",
          s_snap.bg_mgdl, (int)(time(NULL) - (time_t)s_snap.bg_epoch), elapsed);
}

// Whether to render in mmol/L, honouring an explicit override over the
// Nightscout site's display units.
static bool prv_use_mmol(void) {
  switch (s_settings.units) {
    case UNITS_MGDL: return false;
    case UNITS_MMOL: return true;
    default:         return s_snap.mmol;
  }
}

// Arrow direction per trend, in units of TRIG_MAX_ANGLE/8 clockwise from up.
// -1 means "no direction known", which is drawn as a question mark instead.
static const int8_t TREND_ANGLE_EIGHTHS[10] = {
  -1,  // 0 NONE
  4,   // 1 TripleDown      180 deg
  4,   // 2 DoubleDown
  4,   // 3 SingleDown
  3,   // 4 FortyFiveDown   135 deg
  2,   // 5 Flat             90 deg
  1,   // 6 FortyFiveUp      45 deg
  0,   // 7 SingleUp          0 deg
  0,   // 8 DoubleUp
  0,   // 9 TripleUp
};

// How many parallel shafts to draw, which is how double/triple arrows read.
static const uint8_t TREND_SHAFTS[10] = { 0, 3, 2, 1, 1, 1, 1, 1, 2, 3 };

// ---------------------------------------------------------------------------
// Formatting
//
// Pebble's snprintf has no float support, so every fractional value is built
// from integer tenths or hundredths.
// ---------------------------------------------------------------------------

static int mgdl_to_tenths_mmol(int mgdl) {
  int negative = mgdl < 0;
  int magnitude = negative ? -mgdl : mgdl;
  int tenths = (magnitude * 100 / MGDL_PER_MMOL + 5) / 10;
  return negative ? -tenths : tenths;
}

static void format_value(char *buf, size_t len, int mgdl, bool mmol) {
  if (mmol) {
    int tenths = mgdl_to_tenths_mmol(mgdl);
    snprintf(buf, len, "%d.%d", tenths / 10, tenths % 10);
  } else {
    snprintf(buf, len, "%d", mgdl);
  }
}

static void format_delta(char *buf, size_t len, int delta_mgdl, bool mmol) {
  const char *sign = delta_mgdl < 0 ? "-" : "+";
  int magnitude = delta_mgdl < 0 ? -delta_mgdl : delta_mgdl;

  if (mmol) {
    int tenths = mgdl_to_tenths_mmol(magnitude);
    snprintf(buf, len, "%s%d.%d", sign, tenths / 10, tenths % 10);
  } else {
    snprintf(buf, len, "%s%d", sign, magnitude);
  }
}

// Renders a hundredths-scaled integer as a decimal with two places. The sign
// is handled separately: IOB goes negative after a zero temp, and -32 would
// otherwise print as "0.-32".
static void format_x100(char *buf, size_t len, int value_x100, const char *suffix) {
  const char *sign = value_x100 < 0 ? "-" : "";
  int magnitude = value_x100 < 0 ? -value_x100 : value_x100;
  snprintf(buf, len, "%s%d.%02d%s", sign, magnitude / 100, magnitude % 100, suffix);
}

#ifndef PBL_ROUND  // only the details screen shows these
// Consumable ages: "45m", "20h", "2d 4h". A change logged a few minutes in
// the future (clock skew; the JS drops anything further out) reads as "0m".
static void format_age(char *buf, size_t len, int seconds) {
  if (seconds < 0) seconds = 0;
  if (seconds < 3600) {
    snprintf(buf, len, tr(T_MINUTES), seconds / 60);
  } else if (seconds < 24 * 3600) {
    snprintf(buf, len, tr(T_HOURS), seconds / 3600);
  } else {
    snprintf(buf, len, tr(T_DAYS_HOURS), seconds / 86400, (seconds % 86400) / 3600);
  }
}
#endif

static void format_minutes(char *buf, size_t len, int seconds) {
  if (seconds < 0) {
    snprintf(buf, len, "%s", tr(T_NOW));
  } else if (seconds < 60) {
    snprintf(buf, len, "%s", tr(T_NOW));
  } else if (seconds < 3600) {
    snprintf(buf, len, tr(T_MINUTES), seconds / 60);
  } else {
    snprintf(buf, len, tr(T_HOURS), seconds / 3600);
  }
}

// ---------------------------------------------------------------------------
// Small drawing helpers
// ---------------------------------------------------------------------------

static GPoint polar(GPoint centre, int radius, int32_t angle) {
  return GPoint(centre.x + (sin_lookup(angle) * radius) / TRIG_MAX_RATIO,
                centre.y - (cos_lookup(angle) * radius) / TRIG_MAX_RATIO);
}

static void draw_text(GContext *ctx, const char *text, GFont font, GRect box,
                      GColor colour, GTextAlignment align) {
  graphics_context_set_text_color(ctx, colour);
  graphics_draw_text(ctx, text, font, box, GTextOverflowModeTrailingEllipsis, align, NULL);
}

// Rendered width of a string, for laying a row out from what the text
// actually measures rather than from fixed offsets.
static int measure_w(const char *text, GFont font, int max_w) {
  return graphics_text_layout_get_content_size(
      text, font, GRect(0, 0, max_w, 40),
      GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft).w;
}

// The glucose value as outlines, for the layout without a graph, where it is drawn
// at whatever size fills the space. Characters other than digits and the decimal
// point are skipped; format_value produces no others for a glucose.

static const BigDigitGlyph *big_glyph(char c) {
  if (c >= '0' && c <= '9') return &BIG_DIGIT_GLYPHS[c - '0'];
  return c == '.' ? &BIG_DIGIT_GLYPHS[10] : NULL;
}

// Width of the ink in font units, side bearings trimmed. left is where it starts.
static int big_text_width(const char *text, int *left) {
  int pen = 0, start = 0, end = 0;
  bool any = false;
  for (; *text; text++) {
    const BigDigitGlyph *g = big_glyph(*text);
    if (!g) continue;
    if (!any) start = g->left;
    any = true;
    end = pen + g->right;
    pen += g->advance;
  }
  *left = start;
  return end - start;
}

// The size, in pixels, at which text fills box without being squashed: as wide as
// fits, and up to BIG_STRETCH_PCT taller than its natural shape.
#define BIG_STRETCH_PCT 125

static GSize big_text_size(const char *text, GSize box) {
  int left;
  const int units_w = big_text_width(text, &left);
  const int units_h = BIG_DIGIT_TOP - BIG_DIGIT_BOTTOM;
  if (units_w <= 0 || box.w <= 0 || box.h <= 0) return GSizeZero;
  int w = box.w;
  int h = w * units_h / units_w;         // natural height at full width
  if (h > box.h) {
    h = box.h;
    w = h * units_w / units_h;
  } else {
    h = h * BIG_STRETCH_PCT / 100;
    if (h > box.h) h = box.h;
  }
  return GSize(w, h);
}

// The most times one row can cross a glyph's outline.
#define BIG_MAX_CROSSINGS 12

static void draw_big_text(GContext *ctx, const char *text, GRect box, GColor colour) {
  int left;
  const int units_w = big_text_width(text, &left);
  const int units_h = BIG_DIGIT_TOP - BIG_DIGIT_BOTTOM;
  if (units_w <= 0 || box.size.w <= 0 || box.size.h <= 0) return;
  graphics_context_set_fill_color(ctx, colour);

  for (int row = 0; row < box.size.h; row++) {
    // The middle of the row, in eighths of a font unit, so as never to land
    // exactly on an outline's corner.
    const int32_t y8 = BIG_DIGIT_TOP * 8 - ((2 * row + 1) * units_h * 4) / box.size.h;
    const int32_t yc = (y8 & 7) ? y8 : y8 + 1;
    int pen = -left;
    for (const char *c = text; *c; c++) {
      const BigDigitGlyph *g = big_glyph(*c);
      if (!g) continue;

      int32_t cross[BIG_MAX_CROSSINGS];
      int n = 0;
      for (int k = 0; k < g->contours; k++) {
        const BigDigitContour *contour = &BIG_DIGIT_CONTOURS[g->first_contour + k];
        const BigDigitPoint *pts = &BIG_DIGIT_POINTS[contour->first];
        BigDigitPoint a = pts[contour->count - 1];
        for (int i = 0; i < contour->count; i++) {
          const BigDigitPoint b = pts[i];
          if ((a.y * 8 < yc) != (b.y * 8 < yc) && n < BIG_MAX_CROSSINGS) {
            int32_t x8 = a.x * 8 + (yc - a.y * 8) * (b.x - a.x) / (b.y - a.y);
            // Kept in order as they are found.
            int at = n++;
            while (at > 0 && cross[at - 1] > x8) {
              cross[at] = cross[at - 1];
              at--;
            }
            cross[at] = x8;
          }
          a = b;
        }
      }
      for (int i = 0; i + 1 < n; i += 2) {
        const int x0 = box.origin.x + ((pen * 8 + cross[i]) * box.size.w + units_w * 4) / (units_w * 8);
        const int x1 = box.origin.x + ((pen * 8 + cross[i + 1]) * box.size.w + units_w * 4) / (units_w * 8);
        if (x1 > x0) graphics_fill_rect(ctx, GRect(x0, box.origin.y + row, x1 - x0, 1), 0, GCornerNone);
      }
      pen += g->advance;
    }
  }
}

static GColor colour_for_bg(int bg_mgdl) {
  if (bg_mgdl < s_snap.low_mgdl) return s_settings.colour_low;
  if (bg_mgdl > s_snap.high_mgdl) return s_settings.colour_high;
  return s_settings.colour_in_range;
}

// Trend arrows are drawn rather than set in type: no Pebble system font has
// dependable coverage of the arrow glyphs, and drawing lets double and triple
// arrows share one code path.
static void draw_trend_arrow(GContext *ctx, GPoint centre, int trend, GColor colour) {
  if (trend < 0 || trend > 9) {
    trend = 0;
  }

  if (TREND_ANGLE_EIGHTHS[trend] < 0) {
    draw_text(ctx, "?", fonts_get_system_font(FONT_KEY_GOTHIC_28_BOLD),
              GRect(centre.x - 12, centre.y - 20, 24, 32), colour, GTextAlignmentCenter);
    return;
  }

  int32_t angle = TREND_ANGLE_EIGHTHS[trend] * (TRIG_MAX_ANGLE / 8);
  int shafts = TREND_SHAFTS[trend];
  const int half_length = 10;
  const int head_length = 7;
  const int spacing = 7;

  graphics_context_set_stroke_color(ctx, colour);
  graphics_context_set_stroke_width(ctx, 3);  // stroke width must be odd

  for (int i = 0; i < shafts; i++) {
    // Spread the shafts perpendicular to the direction of travel.
    int offset = (2 * i - (shafts - 1)) * spacing / 2;
    GPoint shaft_centre = polar(centre, offset, angle + TRIG_MAX_ANGLE / 4);

    GPoint tip = polar(shaft_centre, half_length, angle);
    GPoint tail = polar(shaft_centre, -half_length, angle);
    graphics_draw_line(ctx, tail, tip);

    graphics_draw_line(ctx, tip, polar(tip, head_length, angle + (5 * TRIG_MAX_ANGLE) / 8));
    graphics_draw_line(ctx, tip, polar(tip, head_length, angle + (3 * TRIG_MAX_ANGLE) / 8));
  }
  graphics_context_set_stroke_width(ctx, 1);
}

// Filled isosceles triangle with its tip at `tip`, pointing down or up, built
// from horizontal spans so it needs no GPath allocation per frame.
static void fill_triangle(GContext *ctx, GPoint tip, int half_w, int h, bool down,
                          GColor colour) {
  graphics_context_set_stroke_color(ctx, colour);
  for (int r = 0; r <= h; r++) {
    const int half = (half_w * r) / h;
    const int y = down ? tip.y - r : tip.y + r;
    graphics_draw_line(ctx, GPoint(tip.x - half, y), GPoint(tip.x + half, y));
  }
}

// ---------------------------------------------------------------------------
// Graph
// ---------------------------------------------------------------------------

#define BOLUS_COLOUR GColorVividCerulean

// One piece of the line option, from one reading to the next. Each reading colours the
// half nearest it, so a jump through the range shows where it came from and went to.
static void draw_reading_line(GContext *ctx, GPoint a, int a_mgdl, GPoint b, int b_mgdl) {
  const GPoint mid = GPoint((a.x + b.x) / 2, (a.y + b.y) / 2);
  graphics_context_set_stroke_width(ctx, 3);
  graphics_context_set_stroke_color(ctx, colour_for_bg(a_mgdl));
  graphics_draw_line(ctx, a, mid);
  graphics_context_set_stroke_color(ctx, colour_for_bg(b_mgdl));
  graphics_draw_line(ctx, mid, b);
  graphics_context_set_stroke_width(ctx, 1);
}

// Whether the reading in bucket i gets a dot. With the line on, only the newest, and one
// with a gap on both sides, which no line would show.
static bool prv_reading_has_dot(int i) {
  if (!s_settings.graph_line || i == s_snap.history_len - 1) return true;
  return (i == 0 || s_snap.history[i - 1] == 0) && s_snap.history[i + 1] == 0;
}

// Plots history as discrete dots with the in-range band marked by a yellow high
// line and a red low line, boluses marked on it, then the loop's own predicted
// curves to the right of a "now" divider. Dots or a line, by setting. The line only
// ever joins neighbouring readings: gaps in CGM data are common and a line across one
// would invent readings.
static void draw_graph(GContext *ctx, GRect box) {
  // Hidden predictions are treated as absent, so the history takes the full
  // width and the scale ignores the forecast.
  const int pred_iob_len = s_settings.show_predictions ? s_snap.pred_iob_len : 0;
  const int pred_uam_len = s_settings.show_predictions ? s_snap.pred_uam_len : 0;

  graphics_context_set_stroke_color(ctx, GColorDarkGray);
  graphics_draw_line(ctx, GPoint(box.origin.x, box.origin.y),
                     GPoint(box.origin.x + box.size.w, box.origin.y));

  // Scale so the in-range band is always visible, then widen to fit whatever
  // the data and the forecast actually do.
  int min_mgdl = s_snap.low_mgdl - 30;
  int max_mgdl = s_snap.high_mgdl + 40;
  for (int i = 0; i < s_snap.history_len; i++) {
    if (s_snap.history[i] == 0) continue;
    int value = s_snap.history[i] * 2;
    if (value < min_mgdl) min_mgdl = value;
    if (value > max_mgdl) max_mgdl = value;
  }
  for (int i = 0; i < pred_iob_len; i++) {
    if (s_snap.pred_iob[i] == 0) continue;
    int value = s_snap.pred_iob[i] * 2;
    if (value < min_mgdl) min_mgdl = value;
    if (value > max_mgdl) max_mgdl = value;
  }
  for (int i = 0; i < pred_uam_len; i++) {
    if (s_snap.pred_uam[i] == 0) continue;
    int value = s_snap.pred_uam[i] * 2;
    if (value < min_mgdl) min_mgdl = value;
    if (value > max_mgdl) max_mgdl = value;
  }
  if (min_mgdl < 0) min_mgdl = 0;
  int span = max_mgdl - min_mgdl;
  if (span < 20) span = 20;  // never divide by zero on flat data

  // IOB gets its own strip with its own scale. Sharing the glucose axis would
  // be meaningless - the two measure different things - which is why AAPS keeps
  // IOB in a sub-graph rather than on the BG chart. The plot keeps its full
  // height whenever there is no insulin data to show.
  bool iob_has_data = false;
  for (int i = 0; i < s_snap.iob_history_len; i++) {
    if (s_snap.iob_history[i] != 0) {
      iob_has_data = true;
      break;
    }
  }
  const bool show_insulin = s_settings.show_insulin && iob_has_data;
  const int band_h = show_insulin ? INSULIN_BAND_H : 0;

  const int plot_top = box.origin.y + 3;
  const int plot_height = box.size.h - 6 - band_h;

  // y for a given mg/dL within the plot area.
  #define GRAPH_Y(v) (plot_top + plot_height - (((v) - min_mgdl) * plot_height) / span)

  int high_y = GRAPH_Y(s_snap.high_mgdl);
  int low_y = GRAPH_Y(s_snap.low_mgdl);

  if (high_y > plot_top && high_y < plot_top + plot_height) {
    graphics_context_set_stroke_color(ctx, GColorYellow);
    graphics_draw_line(ctx, GPoint(box.origin.x, high_y),
                       GPoint(box.origin.x + box.size.w - 1, high_y));
  }
  if (low_y > plot_top && low_y < plot_top + plot_height) {
    graphics_context_set_stroke_color(ctx, GColorRed);
    graphics_draw_line(ctx, GPoint(box.origin.x, low_y),
                       GPoint(box.origin.x + box.size.w - 1, low_y));
  }

  if (s_snap.history_len <= 0 && pred_iob_len <= 0 && pred_uam_len <= 0) {
    draw_text(ctx, tr(T_COLLECTING),
              ui_font(UI_14),
              GRect(box.origin.x, box.origin.y + box.size.h / 2 - 10, box.size.w, 18),
              GColorDarkGray, GTextAlignmentCenter);
    return;
  }

  // The x axis covers history then forecast, so both share one time scale and a
  // predicted dip lines up with the readings that led to it.
  int future_len = pred_iob_len > pred_uam_len
                   ? pred_iob_len : pred_uam_len;
  int total_slots = s_snap.history_len + future_len;
  if (total_slots < 2) total_slots = 2;

  const int usable_w = box.size.w - 6;
  #define GRAPH_X(i) (box.origin.x + 3 + ((i) * usable_w) / (total_slots - 1))

  for (int i = 0; i < s_snap.history_len; i++) {
    if (s_snap.history[i] == 0) continue;  // gap, draw nothing
    int value = s_snap.history[i] * 2;
    if (s_settings.graph_line && i > 0 && s_snap.history[i - 1] != 0) {
      const int before = s_snap.history[i - 1] * 2;
      draw_reading_line(ctx, GPoint(GRAPH_X(i - 1), GRAPH_Y(before)), before,
                        GPoint(GRAPH_X(i), GRAPH_Y(value)), value);
    }
    if (prv_reading_has_dot(i)) {
      graphics_context_set_fill_color(ctx, colour_for_bg(value));
      graphics_fill_circle(ctx, GPoint(GRAPH_X(i), GRAPH_Y(value)), 2);
    }
  }

  // A new reading just landed: a ring spreads out from the newest dot and
  // dims as it goes. Only when that dot is in the newest bucket or the one
  // before, so the ring always marks the reading that just arrived.
  if (tween_running(TW_PULSE)) {
    for (int i = s_snap.history_len - 1; i >= 0 && i >= s_snap.history_len - 2; i--) {
      if (s_snap.history[i] == 0) continue;
      const int value = s_snap.history[i] * 2;
      const int p = tween_scaled(TW_PULSE, 100);
      graphics_context_set_stroke_color(ctx, p < 50 ? colour_for_bg(value) : GColorDarkGray);
      graphics_context_set_stroke_width(ctx, 1);
      graphics_draw_circle(ctx, GPoint(GRAPH_X(i), GRAPH_Y(value)), 3 + tween_scaled(TW_PULSE, 10));
      break;
    }
  }

  // Boluses, following the AAPS graph's convention: a manual bolus is a blue
  // triangle sitting on the BG curve with its amount, an SMB a small triangle
  // along the bottom of the plot. Only treatments Nightscout actually recorded
  // are drawn - nothing is inferred from IOB.
  GFont label_font = fonts_get_system_font(FONT_KEY_GOTHIC_14);
  int last_label_right = -1000;
  int bolus_len = s_tx.bolus_len < s_snap.history_len ? s_tx.bolus_len : s_snap.history_len;
  if (!s_settings.show_boluses) bolus_len = 0;
  for (int i = 0; i < bolus_len; i++) {
    if (s_tx.bolus[i] == 0) continue;
    const int x = GRAPH_X(i);

    // Sit on the reading in this bucket, or the nearest one beside it; with no
    // reading close by, mid-plot rather than pretending to know the curve.
    int anchor_y = plot_top + plot_height / 2;
    for (int d = 0; d <= 2; d++) {
      int pick = -1;
      if (i - d >= 0 && s_snap.history[i - d] != 0) pick = i - d;
      else if (i + d < s_snap.history_len && s_snap.history[i + d] != 0) pick = i + d;
      if (pick >= 0) {
        anchor_y = GRAPH_Y(s_snap.history[pick] * 2) - 4;
        break;
      }
    }
    // At the very top of the plot the triangle has to cover the reading, and its amount
    // goes under the curve: beside the triangle it would be printed over it.
    const int reading_y = anchor_y + 4;
    const bool at_top = anchor_y - 7 < box.origin.y + 1;
    if (at_top) anchor_y = box.origin.y + 8;
    fill_triangle(ctx, GPoint(x, anchor_y), 4, 7, true, BOLUS_COLOUR);

    static char amount_buf[8];
    snprintf(amount_buf, sizeof(amount_buf), "%d.%d", s_tx.bolus[i] / 10, s_tx.bolus[i] % 10);
    const int label_w = measure_w(amount_buf, label_font, 40);
    const int label_x = x - label_w / 2;
    // Labels that would collide are skipped rather than overprinted; the
    // triangle still marks the bolus.
    int lx = label_x;
    int ly = anchor_y - 7 - 16;
    if (at_top) {
      ly = (reading_y > anchor_y ? reading_y : anchor_y) + 2;
    } else if (ly < box.origin.y + 1) {
      // No room above without crossing the graph's top border: beside the
      // triangle instead, level with it.
      lx = x + 6;
      ly = anchor_y - 14;
    }
    if (lx > last_label_right + 2) {
      draw_text(ctx, amount_buf, label_font, GRect(lx, ly, label_w + 2, 16),
                BOLUS_COLOUR, GTextAlignmentLeft);
      last_label_right = lx + label_w;
    }
  }

  int smb_len = s_tx.smb_len < s_snap.history_len ? s_tx.smb_len : s_snap.history_len;
  if (!s_settings.show_boluses) smb_len = 0;
  for (int i = 0; i < smb_len; i++) {
    if (s_tx.smb[i] == 0) continue;
    fill_triangle(ctx, GPoint(GRAPH_X(i), plot_top + plot_height - 4), 2, 4, false, BOLUS_COLOUR);
  }

  if (future_len > 0) {
    // Divider so a forecast is never mistaken for a reading that happened.
    int divider_x = GRAPH_X(s_snap.history_len) - 2;
    graphics_context_set_stroke_color(ctx, GColorDarkGray);
    graphics_draw_line(ctx, GPoint(divider_x, plot_top),
                       GPoint(divider_x, plot_top + plot_height));

    // Predictions are drawn smaller and unfilled-looking so they read as
    // forecast rather than data, and the two curves are colour-separated.
    for (int i = 0; i < pred_iob_len; i++) {
      if (s_snap.pred_iob[i] == 0) continue;
      int value = s_snap.pred_iob[i] * 2;
      graphics_context_set_fill_color(ctx, GColorPictonBlue);
      graphics_fill_circle(ctx, GPoint(GRAPH_X(s_snap.history_len + i), GRAPH_Y(value)), 1);
    }
    for (int i = 0; i < pred_uam_len; i++) {
      if (s_snap.pred_uam[i] == 0) continue;
      int value = s_snap.pred_uam[i] * 2;
      graphics_context_set_fill_color(ctx, GColorMagenta);
      graphics_fill_circle(ctx, GPoint(GRAPH_X(s_snap.history_len + i), GRAPH_Y(value)), 1);
    }
  }

  if (show_insulin) {
    const int band_top = plot_top + plot_height + 4;
    const int band_bottom = box.origin.y + box.size.h - 2;
    const int band_px = band_bottom - band_top;

    graphics_context_set_stroke_color(ctx, GColorDarkGray);
    graphics_draw_line(ctx, GPoint(box.origin.x + 3, band_top - 2),
                       GPoint(box.origin.x + box.size.w - 4, band_top - 2));

    // Never scale to less than 1.00U, so a trace of IOB does not fill the strip
    // and read as a lot of it. The floor drops below zero only when IOB actually
    // went negative, which happens after a zero temp.
    int max_x10 = 10;
    int min_x10 = 0;
    for (int i = 0; i < s_snap.iob_history_len; i++) {
      if (s_snap.iob_history[i] == 0) continue;
      int v = (int)s_snap.iob_history[i] - IOB_BYTE_OFFSET;
      if (v > max_x10) max_x10 = v;
      if (v < min_x10) min_x10 = v;
    }
    int iob_span = max_x10 - min_x10;
    if (iob_span < 1) iob_span = 1;

    #define BAND_Y(v) (band_bottom - (((v) - min_x10) * band_px) / iob_span)
    const int zero_y = BAND_Y(0);

    if (min_x10 < 0) {
      graphics_draw_line(ctx, GPoint(box.origin.x + 3, zero_y),
                         GPoint(box.origin.x + box.size.w - 4, zero_y));
    }

    // Columns rather than a line, for the same reason the readings above are
    // dots: a bucket with no data gets nothing, where a polyline would invent
    // insulin across the gap.
    graphics_context_set_fill_color(ctx, GColorTiffanyBlue);
    for (int i = 0; i < s_snap.iob_history_len; i++) {
      if (s_snap.iob_history[i] == 0) continue;
      int y = BAND_Y((int)s_snap.iob_history[i] - IOB_BYTE_OFFSET);
      int top = y < zero_y ? y : zero_y;
      int h = y < zero_y ? zero_y - y : y - zero_y;
      // Zero IOB still marks the line rather than disappearing, so "none left"
      // is distinguishable from "no reading".
      if (h < 1) h = 1;
      graphics_fill_rect(ctx, GRect(GRAPH_X(i) - 1, top, 3, h), 0, GCornerNone);
    }
    #undef BAND_Y
  }

  #undef GRAPH_X
  #undef GRAPH_Y
}

// ---------------------------------------------------------------------------
// Main render
// ---------------------------------------------------------------------------

// Height of the clock strip across the top, when shown. On a round display it sits
// lower, where there is width for it, and what follows stays below that line even
// with the clock off: higher up the circle is too narrow for a row.
#define TIME_BAR_H PBL_IF_ROUND_ELSE(26, 18)
#define TIME_BAR_Y PBL_IF_ROUND_ELSE(8, 0)
#define CONTENT_TOP PBL_IF_ROUND_ELSE(TIME_BAR_H, s_settings.show_time ? TIME_BAR_H : 0)

// Half the width of a row on the round list screens. It fits
// between y = 32 and y = 228.
#define ROUND_HALF_W 84

// The current time, centred in the strip, in the watch's own 12/24-hour
// style. Grey rather than white so it never competes with the reading.
static void draw_time_bar_at(GContext *ctx, int w, int dy) {
  static char time_buf[8];
  time_t now = time(NULL);
  strftime(time_buf, sizeof(time_buf), clock_is_24h_style() ? "%H:%M" : "%l:%M",
           localtime(&now));
  const char *text = time_buf[0] == ' ' ? time_buf + 1 : time_buf;  // %l pads with a space
  draw_text(ctx, text, fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD),
            GRect(0, dy - 4, w, 22), GColorLightGray, GTextAlignmentCenter);
}

static void draw_time_bar(GContext *ctx, int w) {
  draw_time_bar_at(ctx, w, TIME_BAR_Y);
}

static void draw_waiting(GContext *ctx, GRect bounds) {
  if (s_settings.show_time) draw_time_bar(ctx, bounds.size.w);
  draw_text(ctx, "Pebblescout", fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD),
            GRect(0, bounds.size.h / 2 - 40, bounds.size.w, 32),
            GColorLightGray, GTextAlignmentCenter);
  // The JS says why nothing is arriving - no URL set, a rejected token - which
  // is far more use on this screen than an open-ended wait.
  const bool problem = s_status_text[0] != '\0';
  draw_text(ctx, problem ? s_status_text : tr(T_WAITING),
            ui_font(UI_18),
            GRect(8, bounds.size.h / 2, bounds.size.w - 16, 48),
            problem ? STATUS_COLOUR : GColorLightGray, GTextAlignmentCenter);
  if (problem) return;

  // Three dots bouncing in turn while the first data is on its way; they
  // settle in a row once the tween runs out, rather than bouncing forever
  // at a phone that never answers.
  const int cx = bounds.size.w / 2;
  const int cy = bounds.size.h / 2 + 36;
  graphics_context_set_fill_color(ctx, GColorLightGray);
  for (int i = 0; i < 3; i++) {
    int dy = 0;
    if (tween_running(TW_WAIT)) {
      // One long tween stands in for WAIT_DOTS_MS / 1000 one-second cycles
      // (a repeating play count stops early on this firmware). Each dot is a
      // sixth of a cycle behind the one before, and bounces on the first half
      // of its cycle.
      const int32_t cycle = (int32_t)s_tw[TW_WAIT].progress * (WAIT_DOTS_MS / 1000);
      const int32_t phase = (cycle + (int32_t)(5 - i) * (ANIMATION_NORMALIZED_MAX / 6)) %
                            ANIMATION_NORMALIZED_MAX;
      if (phase < ANIMATION_NORMALIZED_MAX / 2) {
        dy = (int)((sin_lookup((phase * TRIG_MAX_ANGLE) / ANIMATION_NORMALIZED_MAX) * 6) /
                   TRIG_MAX_RATIO);
      }
    }
    graphics_fill_circle(ctx, GPoint(cx - 14 + i * 14, cy - dy), 3);
  }
}

// The pull-to-refresh badge, drawn last over whichever screen is showing.
#define PULL_REST_Y 30
#define PULL_R 13

static void draw_pull(GContext *ctx, GRect bounds) {
  if (s_pull == PULL_IDLE) return;
  if (s_pull == PULL_DONE && !tween_running(TW_DONE)) return;

  const int cx = bounds.size.w / 2;
  const int travel = PULL_REST_Y + PULL_R + 3;  // from fully hidden to resting
  int cy = PULL_REST_Y;
  int p = 100;  // drag progress towards the trigger, percent
  if (s_pull == PULL_DRAG) {
    p = s_pull_dy >= PULL_TRIGGER ? 100 : (s_pull_dy * 100) / PULL_TRIGGER;
    cy = PULL_REST_Y - travel + (travel * p) / 100;
  } else if (s_pull == PULL_DONE && prv_animations_on()) {
    // Hold the result for the first half, then slide back up out of sight.
    const int t = tween_scaled(TW_DONE, 100);
    if (t > 50) cy -= (travel * (t - 50)) / 50;
  }

  graphics_context_set_fill_color(ctx, GColorBlack);
  graphics_fill_circle(ctx, GPoint(cx, cy), PULL_R + 2);
  const GRect ring = GRect(cx - PULL_R, cy - PULL_R, 2 * PULL_R + 1, 2 * PULL_R + 1);
  graphics_context_set_fill_color(ctx, GColorDarkGray);
  graphics_fill_radial(ctx, ring, GOvalScaleModeFitCircle, 3, 0, TRIG_MAX_ANGLE);

  const bool armed = s_pull == PULL_DRAG && p >= 100;
  if (s_pull == PULL_DRAG) {
    if (p > 0) {
      graphics_context_set_fill_color(ctx, armed ? GColorPictonBlue : GColorLightGray);
      graphics_fill_radial(ctx, ring, GOvalScaleModeFitCircle, 3, 0,
                           (TRIG_MAX_ANGLE * p) / 100);
    }
  } else if (s_pull == PULL_LOADING && !prv_animations_on()) {
    // Still: a full ring in the working colour.
    graphics_context_set_fill_color(ctx, GColorPictonBlue);
    graphics_fill_radial(ctx, ring, GOvalScaleModeFitCircle, 3, 0, TRIG_MAX_ANGLE);
  } else if (s_pull == PULL_LOADING) {
    // About one turn every 0.8 s. A full turn and full progress are the same
    // number give or take one, so progress serves as the angle.
    const int32_t start = ((int32_t)s_tw[TW_SPIN].progress * (PULL_TIMEOUT_MS / 800)) %
                          TRIG_MAX_ANGLE;
    graphics_context_set_fill_color(ctx, GColorPictonBlue);
    graphics_fill_radial(ctx, ring, GOvalScaleModeFitCircle, 3, start,
                         start + TRIG_MAX_ANGLE * 110 / 360);
  } else {
    graphics_context_set_fill_color(ctx, s_pull_ok ? GColorMalachite : GColorRed);
    graphics_fill_radial(ctx, ring, GOvalScaleModeFitCircle, 3, 0, TRIG_MAX_ANGLE);
  }

  graphics_context_set_stroke_color(ctx, GColorWhite);
  graphics_context_set_stroke_width(ctx, 2);
  if (s_pull == PULL_DRAG) {
    // Points down while pulling, flips up once letting go will refresh.
    const int tip = armed ? -5 : 5;
    graphics_draw_line(ctx, GPoint(cx, cy - tip), GPoint(cx, cy + tip));
    graphics_draw_line(ctx, GPoint(cx - 4, cy + tip - (armed ? -4 : 4)), GPoint(cx, cy + tip));
    graphics_draw_line(ctx, GPoint(cx + 4, cy + tip - (armed ? -4 : 4)), GPoint(cx, cy + tip));
  } else if (s_pull == PULL_DONE && s_pull_ok) {
    graphics_draw_line(ctx, GPoint(cx - 5, cy), GPoint(cx - 1, cy + 4));
    graphics_draw_line(ctx, GPoint(cx - 1, cy + 4), GPoint(cx + 5, cy - 4));
  } else if (s_pull == PULL_DONE) {
    graphics_draw_line(ctx, GPoint(cx, cy - 6), GPoint(cx, cy + 1));
    graphics_context_set_fill_color(ctx, GColorWhite);
    graphics_fill_circle(ctx, GPoint(cx, cy + 5), 1);
  }
  graphics_context_set_stroke_width(ctx, 1);
}

// Edge arrows showing which ways a swipe goes from here: sideways between
// screens, up and down between list pages. A half-second flash after each
// touch and never otherwise, since the screen has no room to spare for them.
// The timer decides visibility; TW_HINT only shapes the flash, so with
// animations off the arrows still show, plain, for the same half second.
#define HINT_MS 500
static bool s_hints;
static AppTimer *s_hint_timer;

static void hint_timer_callback(void *data) {
  s_hint_timer = NULL;
  s_hints = false;
  prv_mark_dirty();
}

static void prv_show_hints(void) {
  s_hints = true;
  if (!s_hint_timer || !app_timer_reschedule(s_hint_timer, HINT_MS)) {
    s_hint_timer = app_timer_register(HINT_MS, hint_timer_callback, NULL);
  }
  tween_start(TW_HINT, HINT_MS, AnimationCurveLinear, 1);
  prv_mark_dirty();
}

// A chevron centred on c, pointing along (dx, dy), `size` px from centre to
// each arm's end, in `colour` on a black outline so it reads over anything.
static void draw_chevron(GContext *ctx, GPoint c, int dx, int dy, int size, GColor colour) {
  const int d = size / 2;
  const GPoint tip = GPoint(c.x + dx * d, c.y + dy * d);
  const GPoint a = GPoint(c.x - dx * d + dy * size, c.y - dy * d + dx * size);
  const GPoint b = GPoint(c.x - dx * d - dy * size, c.y - dy * d - dx * size);
  for (int pass = 0; pass < 2; pass++) {
    graphics_context_set_stroke_color(ctx, pass ? colour : GColorBlack);
    graphics_context_set_stroke_width(ctx, pass ? 3 : 5);
    graphics_draw_line(ctx, a, tip);
    graphics_draw_line(ctx, tip, b);
  }
  graphics_context_set_stroke_width(ctx, 1);
}

static void draw_hints(GContext *ctx, GRect bounds, bool left, bool right, bool up, bool down) {
  if (!s_hints) return;
  // The flash: a slightly larger white pop for the first fifth, then white,
  // light grey and dark grey before the timer takes them away.
  int size = 6;
  GColor colour = GColorWhite;
  if (tween_running(TW_HINT)) {
    const int t = tween_scaled(TW_HINT, 100);
    if (t < 20) size = 8;
    if (t >= 75) colour = GColorDarkGray;
    else if (t >= 50) colour = GColorLightGray;
  }
  const int w = bounds.size.w;
  const int h = bounds.size.h;
  if (left) draw_chevron(ctx, GPoint(6, h / 2), -1, 0, size, colour);
  if (right) draw_chevron(ctx, GPoint(w - 7, h / 2), 1, 0, size, colour);
  const int top = s_settings.show_time ? TIME_BAR_H : 0;
  const int bottom = s_status_text[0] != '\0' ? h - 22 : h;
  if (up) draw_chevron(ctx, GPoint(w / 2, top + 8), 0, -1, size, colour);
  if (down) draw_chevron(ctx, GPoint(w / 2, bottom - 8), 0, 1, size, colour);
}

// On a new reading the arrow nudges once in the direction it points.
static GPoint prv_nudged(GPoint centre) {
  if (!tween_running(TW_PULSE) || s_snap.trend < 0 || s_snap.trend >= 10 ||
      TREND_ANGLE_EIGHTHS[s_snap.trend] < 0) {
    return centre;
  }
  return polar(centre, tween_bump(TW_PULSE, 5), TREND_ANGLE_EIGHTHS[s_snap.trend] * (TRIG_MAX_ANGLE / 8));
}

#ifdef PBL_ROUND
#include "round_rim.h"
#include "round_main.h"
#endif

static void draw_main(Layer *layer, GContext *ctx) {
  GRect bounds = layer_get_bounds(layer);

  graphics_context_set_fill_color(ctx, GColorBlack);
  graphics_fill_rect(ctx, bounds, 0, GCornerNone);

  if (!s_snap.has_data) {
    draw_waiting(ctx, bounds);
    return;
  }

#ifdef PBL_ROUND
  draw_round_main(ctx, bounds);
  return;
#endif

  const int w = bounds.size.w;
  const bool big = !s_settings.show_graph;
  const bool mmol = prv_use_mmol();
  int age_seconds = (int)(time(NULL) - (time_t)s_snap.bg_epoch);
  bool stale = age_seconds > STALE_AFTER_SECONDS;

  GFont f14 = ui_font(UI_14);
  GFont f18 = ui_font(UI_18);
  GFont f18b = ui_font(UI_18_BOLD);
  const int detail_h = 22;

  // A failing fetch always gets the footer, even with the pump line turned
  // off: the screen is ageing and the reason must be visible.
  const bool has_status = s_status_text[0] != '\0';
  const bool show_footer = s_settings.show_pump || has_status;
  const int footer_y = bounds.size.h - 22;

  // With the graph, everything is laid out downwards from `top`, and each hidden
  // row hands its height to the graph. Without it the rows sit at the bottom, and
  // each hidden one hands its height to the glucose value.
  const int top = s_settings.show_time ? TIME_BAR_H : 0;
  const int rows_h = (s_settings.show_treatment_row ? 22 : 0) + (s_settings.show_loop_row ? 22 : 0);
  const int rows_top = (show_footer ? footer_y : bounds.size.h) - rows_h - (rows_h ? 2 : 0);
  if (s_settings.show_time) draw_time_bar(ctx, w);

  // --- Row 1: glucose, trend arrow, delta, age -----------------------------
  // A stale reading is greyed out wholesale. Showing an old number in its
  // normal in-range green would read as current, which is worse than nothing.
  GColor value_colour = stale ? GColorLightGray : colour_for_bg(s_snap.bg_mgdl);

  static char value_buf[12];
  format_value(value_buf, sizeof(value_buf), s_snap.bg_mgdl, mmol);

  static char age_buf[20];
  format_minutes(age_buf, sizeof(age_buf), age_seconds);
  const char *age_text = stale ? tr(T_STALE) : age_buf;
  GColor age_colour = stale ? GColorRed : GColorLightGray;

  // Restored from flash and the phone has not answered yet. Marked with a
  // trailing dot, the same convention row 3 uses for a suggested-only loop, so
  // "old because the link is down" reads differently from "old because it is
  // old". Cleared by the first live message.
  static char age_cached_buf[24];
  if (s_from_cache) {
    snprintf(age_cached_buf, sizeof(age_cached_buf), "%s .", age_text);
    age_text = age_cached_buf;
  }

  static char delta_buf[12];
  // No delta beats an old one: "--" when the previous reading was too far back
  // to compare against.
  if (s_snap.has_delta) {
    format_delta(delta_buf, sizeof(delta_buf), s_snap.delta_mgdl, mmol);
  } else {
    snprintf(delta_buf, sizeof(delta_buf), "--");
  }
  // Deliberately not the BG colour: the delta must never read as a second
  // glucose value.
  GColor delta_colour = stale ? GColorDarkGray : GColorWhite;

  int y;
  if (big) {
    // One line under the value for what cannot be hidden: trend, change, and how
    // old the reading is. The value takes everything between it and the clock,
    // and the two are centred together in whatever is left over.
    const int info_h = 34;
    const GRect area = GRect(4, top + 4, w - 8, rows_top - info_h - top - 6);
    const GSize size = big_text_size(value_buf, area.size);
    const int value_x = area.origin.x + (area.size.w - size.w) / 2;
    const int value_top = area.origin.y + (area.size.h - size.h) / 2;
    draw_big_text(ctx, value_buf, GRect(value_x, value_top, size.w, size.h), value_colour);

    const int info_y = value_top + size.h + (area.size.h - size.h) / 4;
    draw_trend_arrow(ctx, prv_nudged(GPoint(24, info_y + 18)), s_snap.trend, value_colour);
    draw_text(ctx, delta_buf, fonts_get_system_font(FONT_KEY_GOTHIC_28_BOLD),
              GRect(46, info_y, 74, 34), delta_colour, GTextAlignmentLeft);
    // Cut short, the age could not be told: smaller type instead, for a long word.
    const bool fits = measure_w(age_text, ui_font(UI_24_BOLD), w) <= 78;
    draw_text(ctx, age_text, fits ? ui_font(UI_24_BOLD) : f18b,
              GRect(w - 82, info_y + (fits ? 3 : 8), 78, 30), age_colour, GTextAlignmentRight);
    y = rows_top;
  } else {
    GFont value_font = fonts_get_system_font(FONT_KEY_BITHAM_42_BOLD);
    const int value_y = top;
    const int value_h = 50;
    GSize value_size = graphics_text_layout_get_content_size(
        value_buf, value_font, GRect(0, 0, w, value_h + 4),
        GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft);

    draw_text(ctx, value_buf, value_font, GRect(4, value_y, value_size.w + 6, value_h),
              value_colour, GTextAlignmentLeft);

    const int arrow_centre_x = 4 + value_size.w + 20;
    GPoint arrow_centre = GPoint(arrow_centre_x, top + 24);
    arrow_centre = prv_nudged(arrow_centre);
    draw_trend_arrow(ctx, arrow_centre, s_snap.trend, value_colour);

    // The delta belongs beside the reading, but the row is only 200px wide and
    // "12.3" in mmol/L is far wider than "112", so the layout is derived from
    // measured widths. Largest delta font that fits wins; the age is measured
    // first and never squeezed, because it carries the staleness signal.
    GFont delta_fonts[3] = {
      fonts_get_system_font(FONT_KEY_GOTHIC_28_BOLD),
      fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD),
      fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD),
    };
    const int delta_font_h[3] = { 30, 26, 20 };

    GFont age_fonts[2] = { f18b, f14 };
    const int arrow_right = arrow_centre_x + 14;

    int delta_pick = -1;
    int age_pick = 0;
    int age_w = 0;
    for (int a = 0; a < 2 && delta_pick < 0; a++) {
      int candidate_age_w = measure_w(age_text, age_fonts[a], w);
      for (int d = 0; d < 3; d++) {
        int delta_w = measure_w(delta_buf, delta_fonts[d], w);
        if (arrow_right + 4 + delta_w + 6 + candidate_age_w + 4 <= w) {
          delta_pick = d;
          age_pick = a;
          age_w = candidate_age_w;
          break;
        }
      }
    }

    if (delta_pick >= 0) {
      draw_text(ctx, age_text, age_fonts[age_pick],
                GRect(w - age_w - 6, top + 6, age_w + 2, detail_h),
                age_colour, GTextAlignmentRight);
      // Centred against the value so the two read as one line.
      const int delta_x = arrow_right + 4;
      draw_text(ctx, delta_buf, delta_fonts[delta_pick],
                GRect(delta_x, value_y + (value_h - delta_font_h[delta_pick]) / 2,
                      w - age_w - 10 - delta_x, delta_font_h[delta_pick] + 4),
                delta_colour, GTextAlignmentLeft);
    } else {
      // Nothing fits inline. Fall back to the stacked right-hand column, which always fits, rather
      // than clipping either value.
      draw_text(ctx, age_text, age_fonts[measure_w(age_text, f18b, w) <= 62 ? 0 : 1], GRect(w - 66, top + 6, 62, detail_h),
                age_colour, GTextAlignmentRight);
      draw_text(ctx, delta_buf, f18b, GRect(w - 66, top + 26, 62, detail_h),
                delta_colour, GTextAlignmentRight);
    }

    y = top + 50;
  }

  // --- Row 2: IOB / COB / basal --------------------------------------------
  if (s_settings.show_treatment_row) {
    const int row2_y = y;
    y += 22;
    static char iob_buf[16];
    if (s_snap.has_iob) {
      format_x100(iob_buf, sizeof(iob_buf), s_snap.iob_x100, tr(T_UNITS));
    } else {
      snprintf(iob_buf, sizeof(iob_buf), "--%s", tr(T_UNITS));
    }
    draw_text(ctx, iob_buf, f18, GRect(4, row2_y, 68, detail_h),
              GColorWhite, GTextAlignmentLeft);

    static char cob_buf[16];
    if (s_snap.cob_g < 0) {
      snprintf(cob_buf, sizeof(cob_buf), "%s", tr(T_GRAMS_UNKNOWN));
    } else {
      snprintf(cob_buf, sizeof(cob_buf), tr(T_GRAMS), s_snap.cob_g);
    }
    draw_text(ctx, cob_buf, f18, GRect(72, row2_y, 56, detail_h),
              GColorWhite, GTextAlignmentCenter);

    static char basal_buf[20];
    if (s_snap.basal_x100 >= 0) {
      format_x100(basal_buf, sizeof(basal_buf), s_snap.basal_x100, tr(T_UNITS_PER_H));
    } else {
      snprintf(basal_buf, sizeof(basal_buf), "--%s", tr(T_UNITS_PER_H));
    }
    // A running temp basal is highlighted: it is the thing most worth noticing
    // at a glance, since it means the loop is actively intervening.
    draw_text(ctx, basal_buf, s_snap.tbr_active ? f18b : f18,
              GRect(w - 84, row2_y, 80, detail_h),
              s_snap.tbr_active ? GColorCyan : GColorWhite, GTextAlignmentRight);
  }

  // --- Row 3: loop age, profile --------------------------------------------
  if (s_settings.show_loop_row) {
    const int row3_y = y;
    y += 22;
    static char loop_buf[32];
    GColor loop_colour = GColorDarkGray;
    if (s_snap.loop_epoch > 0) {
      int loop_age = (int)(time(NULL) - (time_t)s_snap.loop_epoch);
      static char loop_age_buf[20];
      format_minutes(loop_age_buf, sizeof(loop_age_buf), loop_age);
      // Always "Loop", so the row states what it is the age of. A run that only
      // produced a suggestion and changed nothing on the pump is marked with a
      // trailing dot and a dimmer green, rather than a separate word ("Sugg")
      // that means nothing without the loop's source in front of you.
      bool enacted = s_snap.loop_state == 2;
      snprintf(loop_buf, sizeof(loop_buf), tr(T_LOOP), loop_age_buf, enacted ? "" : " .");
      if (loop_age > LOOP_WARN_MINUTES * 60) {
        loop_colour = GColorRed;
      } else {
        loop_colour = enacted ? GColorGreen : GColorIslamicGreen;
      }
    } else {
      snprintf(loop_buf, sizeof(loop_buf), "%s", tr(T_NO_LOOP));
    }
    int loop_w = measure_w(loop_buf, f18, w) + 2;  // over 96 in some languages
    if (loop_w < 80) loop_w = 80;
    draw_text(ctx, loop_buf, f18, GRect(4, row3_y, loop_w, detail_h),
              loop_colour, GTextAlignmentLeft);

    if (s_snap.profile_text[0] != '\0') {
      draw_text(ctx, s_snap.profile_text, f18,
                GRect(4 + loop_w, row3_y, w - 8 - loop_w, 22),
                s_snap.temp_profile ? GColorVividCerulean : GColorLightGray,
                GTextAlignmentRight);
    }
  }

  // --- Graph ----------------------------------------------------------------
  if (s_settings.show_graph) {
    const int graph_top = y + 2;
    const int graph_bottom = show_footer ? footer_y - 2 : bounds.size.h - 2;
    draw_graph(ctx, GRect(0, graph_top, w, graph_bottom - graph_top));
    // Wipe-in: everything right of the edge stays black until the tween
    // passes it.
    if (tween_running(TW_REVEAL)) {
      const int edge = tween_scaled(TW_REVEAL, w);
      graphics_context_set_fill_color(ctx, GColorBlack);
      graphics_fill_rect(ctx, GRect(edge, graph_top, w - edge, graph_bottom - graph_top),
                         0, GCornerNone);
    }
  }

  // --- Footer: pump, or a link problem --------------------------------------
  // Each field is drawn separately and labelled. The previous single
  // concatenated line read "14.3U  pump 87%  ph 60%", which said nothing about
  // which number was which, or that the percentages were batteries at all.
  if (!show_footer) return;
  graphics_context_set_stroke_color(ctx, GColorDarkGray);
  graphics_draw_line(ctx, GPoint(0, footer_y), GPoint(w, footer_y));

  // A failing fetch takes the footer: the screen above is now ageing, and the
  // reason matters more than the pump numbers from the last good fetch.
  if (has_status) {
    draw_text(ctx, s_status_text, f14, GRect(4, footer_y + 2, w - 8, 18),
              STATUS_COLOUR, GTextAlignmentCenter);
    return;
  }

  if (s_snap.reservoir_x10 >= 0) {
    static char res_buf[40];
    snprintf(res_buf, sizeof(res_buf), tr(T_RESERVOIR),
             s_snap.reservoir_x10 / 10, s_snap.reservoir_x10 % 10);
    draw_text(ctx, res_buf, f14, GRect(4, footer_y + 2, 108, 18),
              GColorLightGray, GTextAlignmentLeft);
  }

  if (s_snap.pump_battery >= 0) {
    static char bat_buf[32];
    snprintf(bat_buf, sizeof(bat_buf), tr(T_PUMP_BAT), s_snap.pump_battery);
    draw_text(ctx, bat_buf, f14, GRect(w - 96, footer_y + 2, 92, 18),
              GColorLightGray, GTextAlignmentRight);
  }
}

static void root_update_proc(Layer *layer, GContext *ctx) {
  draw_main(layer, ctx);
  // Swiping right here leaves the app, so no arrow for it.
  draw_hints(ctx, layer_get_bounds(layer), false, prv_next_screen(s_window) != NULL, false, false);
  draw_pull(ctx, layer_get_bounds(layer));
}

// ---------------------------------------------------------------------------
// Details screen: loop decision and consumable ages
// ---------------------------------------------------------------------------

// Cannula and insulin colour on Nightscout's default CAGE/IAGE warn and urgent
// hours. Sensor and pump battery lifetimes depend on the hardware (7 to 15 day
// sensors), so those ages are shown without a judgement.
#define CAGE_WARN_H 48
#define CAGE_URGENT_H 72
#define IAGE_WARN_H 48
#define IAGE_URGENT_H 72

#define DETAIL_COL_W 96


static void draw_section_label(GContext *ctx, const char *text, int y, int w) {
  // Round: up against the centre line, with what belongs to it on the other side.
  draw_text(ctx, text, ui_font(UI_14_BOLD),
            PBL_IF_ROUND_ELSE(GRect(0, y, w / 2 - 4, 16), GRect(4, y, w - 8, 16)),
            GColorLightGray, PBL_IF_ROUND_ELSE(GTextAlignmentRight, GTextAlignmentLeft));
}

// The round version has no details screen: it goes from the main screen straight to
// the insulin list.
#ifndef PBL_ROUND

// One labelled value: small grey label over a larger value, in the left or
// right column.
static void draw_cell(GContext *ctx, int col, int y, const char *label, const char *value,
                      GColor colour) {
  const int x = col == 0 ? 4 : 4 + DETAIL_COL_W + 4;
  // The app's own fonts have taller digits, and letters that reach lower. Chinese and
  // Japanese ones fill the whole line.
  const bool dense = s_language == LANG_ZH || s_language == LANG_JA;
  draw_text(ctx, label, ui_font(UI_14),
            GRect(x, y - (dense ? 1 : 0), DETAIL_COL_W, 16), GColorLightGray, GTextAlignmentLeft);
  draw_text(ctx, value, ui_font(UI_18_BOLD),
            GRect(x, y + (dense ? 14 : (prv_own_fonts() ? 13 : 11)), DETAIL_COL_W, 22), colour, GTextAlignmentLeft);
}

static void draw_age_cell(GContext *ctx, int col, int y, const char *label, int32_t epoch,
                          int warn_h, int urgent_h, char *buf, size_t len) {
  if (epoch <= 0) {
    draw_cell(ctx, col, y, label, "--", GColorDarkGray);
    return;
  }
  const int age = (int)(time(NULL) - (time_t)epoch);
  format_age(buf, len, age);
  GColor colour = GColorWhite;
  if (urgent_h > 0 && age >= urgent_h * 3600) {
    colour = GColorRed;
  } else if (warn_h > 0 && age >= warn_h * 3600) {
    colour = GColorChromeYellow;
  }
  draw_cell(ctx, col, y, label, buf, colour);
}

static void draw_details(Layer *layer, GContext *ctx) {
  GRect bounds = layer_get_bounds(layer);
  const int w = bounds.size.w;
  graphics_context_set_fill_color(ctx, GColorBlack);
  graphics_fill_rect(ctx, bounds, 0, GCornerNone);

  if (!s_snap.has_data) {
    draw_waiting(ctx, bounds);
    return;
  }

  const bool mmol = prv_use_mmol();
  const time_t now = time(NULL);
  const int top = s_settings.show_time ? TIME_BAR_H : 0;
  if (s_settings.show_time) draw_time_bar(ctx, w);

  // --- Loop --------------------------------------------------------------------
  // Every value here belongs to the loop run whose age heads the section. Once
  // that run is overdue they are greyed together, as the main screen greys a
  // stale reading: an old decision must not read as the current one.
  int y = top;
  draw_section_label(ctx, tr(T_LOOP_HEAD), y, w);
  const bool has_loop = s_snap.loop_epoch > 0;
  bool loop_stale = true;
  static char loop_age_buf[24];
  GColor loop_age_colour = GColorDarkGray;
  if (has_loop) {
    const int loop_age = (int)(now - (time_t)s_snap.loop_epoch);
    const bool enacted = s_snap.loop_state == 2;
    static char mins[20];
    format_minutes(mins, sizeof(mins), loop_age);
    snprintf(loop_age_buf, sizeof(loop_age_buf), "%s%s", mins, enacted ? "" : " .");
    loop_stale = loop_age > LOOP_WARN_MINUTES * 60;
    loop_age_colour = loop_stale ? GColorRed : (enacted ? GColorGreen : GColorIslamicGreen);
  } else {
    snprintf(loop_age_buf, sizeof(loop_age_buf), "%s", tr(T_NO_LOOP_HEAD));
  }
  draw_text(ctx, loop_age_buf, ui_font(UI_14_BOLD),
            GRect(w / 2, y, w / 2 - 4, 16), loop_age_colour, GTextAlignmentRight);
  y += 16;

  const GColor value_colour = loop_stale ? GColorLightGray : GColorWhite;

  static char eventual_buf[12];
  static char target_buf[12];
  if (s_det.eventual_mgdl > 0) {
    format_value(eventual_buf, sizeof(eventual_buf), s_det.eventual_mgdl, mmol);
  } else {
    snprintf(eventual_buf, sizeof(eventual_buf), "--");
  }
  if (s_det.target_mgdl > 0) {
    format_value(target_buf, sizeof(target_buf), s_det.target_mgdl, mmol);
  } else {
    snprintf(target_buf, sizeof(target_buf), "--");
  }
  draw_cell(ctx, 0, y, tr(T_EVENTUAL), eventual_buf, value_colour);
  draw_cell(ctx, 1, y, tr(T_TARGET), target_buf, value_colour);
  y += 34;

  static char sens_buf[12];
  if (s_det.sens_x100 > 0) {
    snprintf(sens_buf, sizeof(sens_buf), "%d%%", s_det.sens_x100);
  } else {
    snprintf(sens_buf, sizeof(sens_buf), "--");
  }
  draw_cell(ctx, 0, y, tr(T_AUTOSENS), sens_buf, value_colour);

  // Time left on the running temp basal, counted down from the end time the
  // pump reported - so it stays right between messages.
  static char temp_buf[24];
  GColor temp_colour = value_colour;
  if (!s_snap.tbr_active) {
    snprintf(temp_buf, sizeof(temp_buf), "%s", has_loop ? tr(T_TEMP_NONE) : "--");
    temp_colour = GColorDarkGray;
  } else if (s_det.tbr_end > 0) {
    const int left = (int)((time_t)s_det.tbr_end - now);
    if (left > 0) {
      snprintf(temp_buf, sizeof(temp_buf), tr(T_TEMP_LEFT), (left + 59) / 60);
      if (!loop_stale) temp_colour = GColorCyan;
    } else {
      snprintf(temp_buf, sizeof(temp_buf), "%s", tr(T_TEMP_ENDED));
      temp_colour = GColorLightGray;
    }
  } else if (s_snap.basal_x100 >= 0) {
    format_x100(temp_buf, sizeof(temp_buf), s_snap.basal_x100, tr(T_UNITS_PER_H));
  } else {
    snprintf(temp_buf, sizeof(temp_buf), "%s", tr(T_TEMP_RUNNING));
  }
  draw_cell(ctx, 1, y, tr(T_TEMP_BASAL), temp_buf, temp_colour);
  y += 34;

  if (s_det.reason[0] != '\0') {
    draw_text(ctx, s_det.reason, ui_font(UI_14),
              GRect(4, y, w - 8, 16), loop_stale ? GColorDarkGray : GColorLightGray,
              GTextAlignmentLeft);
  }
  y += 18;

  graphics_context_set_stroke_color(ctx, GColorDarkGray);
  graphics_draw_line(ctx, GPoint(0, y + 1), GPoint(w, y + 1));
  y += 2;

  // --- Site ages -----------------------------------------------------------------
  // Absolute epochs, so these stay right however old the last message is.
  draw_section_label(ctx, tr(T_SITE_HEAD), y, w);
  y += 16;
  static char cage_buf[20], sage_buf[20], iage_buf[20], bage_buf[20];
  draw_age_cell(ctx, 0, y, tr(T_CANNULA), s_det.cage, CAGE_WARN_H, CAGE_URGENT_H,
                cage_buf, sizeof(cage_buf));
  draw_age_cell(ctx, 1, y, tr(T_SENSOR), s_det.sage, 0, 0, sage_buf, sizeof(sage_buf));
  y += 34;
  draw_age_cell(ctx, 0, y, tr(T_INSULIN), s_det.iage, IAGE_WARN_H, IAGE_URGENT_H,
                iage_buf, sizeof(iage_buf));
  draw_age_cell(ctx, 1, y, tr(T_PUMP_BATTERY), s_det.bage, 0, 0, bage_buf, sizeof(bage_buf));

  // A failing fetch shows here too: everything above is ageing.
  if (s_status_text[0] != '\0') {
    const int footer_y = bounds.size.h - 22;
    graphics_context_set_stroke_color(ctx, GColorDarkGray);
    graphics_draw_line(ctx, GPoint(0, footer_y), GPoint(w, footer_y));
    draw_text(ctx, s_status_text, ui_font(UI_14),
              GRect(4, footer_y + 2, w - 8, 18), STATUS_COLOUR, GTextAlignmentCenter);
  }
}

static void details_update_proc(Layer *layer, GContext *ctx) {
  draw_details(layer, ctx);
  draw_hints(ctx, layer_get_bounds(layer), true, prv_next_screen(s_details_window) != NULL, false, false);
  draw_pull(ctx, layer_get_bounds(layer));
}

#endif  // !PBL_ROUND

// ---------------------------------------------------------------------------
// List screens: last day's boluses, last day's carbs
// ---------------------------------------------------------------------------

#define LIST_ROW_H PBL_IF_ROUND_ELSE(26, 23)

// Lists page whole screens at a time. Only the first page carries the header
// (title, period and the IOB/COB/average line); later pages are rows only,
// so they hold more. Rows per page come from the last draw. The page resets
// to the first each time a list screen opens.
static int s_list_page[LIST_KINDS];
static int s_list_rows1[LIST_KINDS];  // rows on the first page
static int s_list_rowsn[LIST_KINDS];  // rows on each later page

static int prv_page_count(int n, int rows1, int rowsn) {
  if (s_settings.one_page) return 1;
  if (rows1 < 1) rows1 = 1;
  if (rowsn < 1) rowsn = 1;
  if (n <= rows1) return 1;
  return 1 + (n - rows1 + rowsn - 1) / rowsn;
}

static int prv_list_pages(ListKind kind) {
  return prv_page_count(s_lists.n[kind], s_list_rows1[kind], s_list_rowsn[kind]);
}

// Paging moves whole pages, the way swiping moves whole screens sideways:
// over TW_SCROLL the page on screen slides out through the top (paging down)
// or the bottom (paging up), and the next one follows it in.
#define LIST_PAGE_MS 300
static ListKind s_scroll_kind;
static int s_scroll_from;  // the page sliding out
static int s_scroll_dir;   // +1 paging down, -1 paging up

static void prv_list_entry(ListKind kind, int i, int32_t *epoch, int *value) {
  const uint8_t *b = prv_list_bytes(kind) + i * LIST_ENTRY_BYTES;
  *epoch = (int32_t)((uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) |
                     ((uint32_t)b[3] << 24));
  *value = b[4] | (b[5] << 8);
}

// One page of a list screen, drawn dy pixels down the screen (negative is
// up). Only the current page updates the paging state.
static void draw_list_page(GContext *ctx, GRect bounds, ListKind kind, int page, int dy,
                           bool current) {
  const int w = bounds.size.w;
  graphics_context_set_fill_color(ctx, GColorBlack);
  graphics_fill_rect(ctx, GRect(0, dy, w, bounds.size.h), 0, GCornerNone);

  const int top = dy + CONTENT_TOP;
  // What a row spans: edge to edge, or as much as a circle leaves every row.
  const int left = PBL_IF_ROUND_ELSE(w / 2 - ROUND_HALF_W, 4);
  const int right = w - left;
  const int rule_x = PBL_IF_ROUND_ELSE(left, 0);

  const bool bolus = kind == LIST_BOLUS;
  const bool readings = kind == LIST_READINGS;
  const bool mmol = prv_use_mmol();
  const int n = s_lists.n[kind];
  GFont f14 = ui_font(UI_14);
  GFont f18 = ui_font(UI_18);
  GFont f18b = ui_font(UI_18_BOLD);

  const bool has_status = s_status_text[0] != '\0';
  const int bottom = dy + bounds.size.h - (has_status ? PBL_IF_ROUND_ELSE(54, 22)
                                                      : PBL_IF_ROUND_ELSE(30, 0));

  // The first page's rows start below the header and its rule; later pages'
  // straight under the time.
  const int rows1_top = top + 16 + 22 + 3;
  const int rowsn_top = top + PBL_IF_ROUND_ELSE(6, 2);
  int rows1 = (bottom - rows1_top) / LIST_ROW_H;
  int rowsn = (bottom - rowsn_top) / LIST_ROW_H;
  if (rows1 < 1) rows1 = 1;
  if (rowsn < 1) rowsn = 1;
  const int pages = prv_page_count(n, rows1, rowsn);
  if (page > pages - 1) page = pages - 1;
  if (current) {
    s_list_rows1[kind] = rows1;
    s_list_rowsn[kind] = rowsn;
    s_list_page[kind] = page;
  }
  const bool header = page == 0;
  const int rows_top = header ? rows1_top : rowsn_top;
  const int visible = header ? rows1 : rowsn;
  const int first = header ? 0 : rows1 + (page - 1) * rowsn;

  const time_t now = time(NULL);
  for (int i = first; i < n && i < first + visible; i++) {
    const int y = rows_top + (i - first) * LIST_ROW_H;
    // While paging, half the rows of the two pages are off the screen.
    if (y + LIST_ROW_H <= 0 || y >= bounds.size.h) continue;
    int32_t epoch;
    int value;
    prv_list_entry(kind, i, &epoch, &value);
    // SMBs are drawn lighter and labelled, so a bolus someone gave stands out
    // from the loop's own.
    const bool smb = bolus && (value & LIST_SMB_FLAG);
    value &= ~LIST_SMB_FLAG;

    // Time of day, then how long ago, then the amount.
    static char time_buf[8];
    time_t at = (time_t)epoch;
    strftime(time_buf, sizeof(time_buf), clock_is_24h_style() ? "%H:%M" : "%l:%M",
             localtime(&at));
    const char *time_text = time_buf[0] == ' ' ? time_buf + 1 : time_buf;
    // Rows slide in from the right, each a little behind the one above.
    int dx = 0;
    if (tween_running(TW_LIST)) {
      int rp = tween_scaled(TW_LIST, 150) - ((i - first) * 50) / visible;
      if (rp < 0) rp = 0;
      if (rp > 100) rp = 100;
      dx = (w * (100 - rp)) / 100;
    }
    draw_text(ctx, time_text, f18b, GRect(left + dx, y, 56, 22), GColorWhite, GTextAlignmentLeft);

    static char mins_buf[20];
    static char ago_buf[36];
    format_minutes(mins_buf, sizeof(mins_buf), (int)(now - at));
    snprintf(ago_buf, sizeof(ago_buf), "%s%s", mins_buf, smb ? "  SMB" : "");
    if (readings && i + 1 < n) {
      // Change since the reading before, as measured - not scaled to five
      // minutes - and only across a short gap, so a hole in the data does
      // not pass for a slow drift.
      int32_t prev_at;
      int prev_v;
      prv_list_entry(kind, i + 1, &prev_at, &prev_v);
      if (epoch - prev_at <= 15 * 60) {
        static char delta_buf[10];
        format_delta(delta_buf, sizeof(delta_buf), value - prev_v, mmol);
        snprintf(ago_buf, sizeof(ago_buf), "%s  %s", mins_buf, delta_buf);
      }
    }
    draw_text(ctx, ago_buf, f14, GRect(left + PBL_IF_ROUND_ELSE(48, 58) + dx, y + 4, PBL_IF_ROUND_ELSE(76, 84), 18),
              GColorLightGray, GTextAlignmentLeft);

    static char amount_buf[16];
    GColor amount_colour;
    if (readings) {
      format_value(amount_buf, sizeof(amount_buf), value, mmol);
      amount_colour = colour_for_bg(value);
    } else if (bolus) {
      format_x100(amount_buf, sizeof(amount_buf), value, tr(T_UNITS));
      amount_colour = smb ? GColorPictonBlue : BOLUS_COLOUR;
    } else {
      snprintf(amount_buf, sizeof(amount_buf), tr(T_GRAMS), value);
      amount_colour = GColorChromeYellow;
    }
    draw_text(ctx, amount_buf, smb ? f18 : f18b, GRect(right - 66 + dx, y, 66, 22),
              amount_colour, GTextAlignmentRight);
  }


  if (s_settings.show_time) draw_time_bar_at(ctx, w, dy + TIME_BAR_Y);

  if (header) {
  static const TextId LABELS[LIST_KINDS] = { T_LIST_INSULIN, T_LIST_CARBS, T_LIST_READINGS };
  draw_section_label(ctx, tr(LABELS[kind]), top, w);
  // The period the list covers; the edge arrows show whether there is more. Kept to
  // one page they cannot, so the title says how much is missing instead: a short list
  // must not pass for the whole day. A full insulin or carb list may itself be cut off.
  const int shown = pages == 1 && n > rows1 ? rows1 : n;
  static char period[20];
  if (shown < n) {
    snprintf(period, sizeof(period), tr(T_SHOWN_OF), shown, n,
             !readings && n == prv_list_max(kind) ? "+" : "");
  } else {
    snprintf(period, sizeof(period), "%s", tr(readings ? T_LAST_2H : T_LAST_24H));
  }
  draw_text(ctx, period, f14, GRect(w / 2 + PBL_IF_ROUND_ELSE(4, 0), top, w / 2 - 4, 16),
            shown < n ? GColorLightGray : PBL_IF_ROUND_ELSE(GColorLightGray, GColorDarkGray),
            PBL_IF_ROUND_ELSE(GTextAlignmentLeft, GTextAlignmentRight));

  // The current total for this list's kind, the same figure as the main
  // screen's treatment row: IOB over the insulin list, COB over the carbs.
  // Over the readings, the average and range of the ones this list can show.
  int y = top + 16;
  static char total_buf[32];
#ifdef PBL_ROUND
  bool split = false;  // two figures, either side of the centre line
#endif
  if (readings) {
    if (s_lists.known[kind] && n > 0) {
      int32_t sum = 0;
      int lo = 0, hi = 0;
      for (int i = 0; i < shown; i++) {
        int32_t at;
        int v;
        prv_list_entry(kind, i, &at, &v);
        sum += v;
        if (i == 0 || v < lo) lo = v;
        if (i == 0 || v > hi) hi = v;
      }
      static char avg[8], lo_buf[8], hi_buf[8];
      static char range[24];
      format_value(avg, sizeof(avg), (int)((sum + shown / 2) / shown), mmol);
      format_value(lo_buf, sizeof(lo_buf), lo, mmol);
      format_value(hi_buf, sizeof(hi_buf), hi, mmol);
      snprintf(total_buf, sizeof(total_buf), tr(T_AVG), avg);
      snprintf(range, sizeof(range), "%s - %s", lo_buf, hi_buf);
      draw_text(ctx, range, f18, GRect(w / 2 + PBL_IF_ROUND_ELSE(4, 0), y, w / 2 - 4, 22),
                GColorLightGray, PBL_IF_ROUND_ELSE(GTextAlignmentLeft, GTextAlignmentRight));
#ifdef PBL_ROUND
      split = true;
#endif
    } else {
      snprintf(total_buf, sizeof(total_buf), tr(T_AVG), "--");
    }
  } else if (bolus) {
    if (s_snap.has_iob) {
      static char units[20];
      format_x100(units, sizeof(units), s_snap.iob_x100, tr(T_UNITS));
      snprintf(total_buf, sizeof(total_buf), "IOB %s", units);
    } else {
      snprintf(total_buf, sizeof(total_buf), "IOB --");
    }
  } else if (s_snap.cob_g >= 0) {
    static char grams[12];
    snprintf(grams, sizeof(grams), tr(T_GRAMS), s_snap.cob_g);
    snprintf(total_buf, sizeof(total_buf), "COB %s", grams);
  } else {
    snprintf(total_buf, sizeof(total_buf), "COB --");
  }
#ifdef PBL_ROUND
  draw_text(ctx, total_buf, f18b, GRect(0, y, split ? w / 2 - 4 : w, 22), GColorWhite,
            split ? GTextAlignmentRight : GTextAlignmentCenter);
#else
  draw_text(ctx, total_buf, f18b, GRect(4, y, w - 8, 22), GColorWhite, GTextAlignmentLeft);
#endif
  y += 22;
  graphics_context_set_stroke_color(ctx, GColorDarkGray);
  graphics_draw_line(ctx, GPoint(rule_x, y + 1), GPoint(w - rule_x, y + 1));
  }

  if (header && (!s_lists.known[kind] || n == 0)) {
    draw_text(ctx, tr(!s_lists.known[kind] ? T_NOT_AVAILABLE
                      : (readings ? T_NO_READINGS : (bolus ? T_NO_INSULIN : T_NO_CARBS))),
              f18, GRect(4, rows_top + 8, w - 8, 22), GColorLightGray, GTextAlignmentCenter);
  }

  if (has_status) {
    graphics_context_set_stroke_color(ctx, GColorDarkGray);
    graphics_draw_line(ctx, GPoint(rule_x, bottom), GPoint(w - rule_x, bottom));
    draw_text(ctx, s_status_text, f14, GRect(left, bottom + 2, right - left, 18),
              STATUS_COLOUR, GTextAlignmentCenter);
  }
}

#ifdef PBL_ROUND
// Which page of a long list this is, as a scroll mark on the right of the rim.
static void draw_page_mark(GContext *ctx, GRect bounds, int page, int pages) {
  if (pages < 2) return;
  const int from = 65, sweep = 50;  // degrees clockwise from the top
  const GRect rim = grect_inset(bounds, GEdgeInsets(3));
  graphics_context_set_fill_color(ctx, GColorDarkGray);
  graphics_fill_radial(ctx, rim, GOvalScaleModeFitCircle, 5, DEG_TO_TRIGANGLE(from),
                       DEG_TO_TRIGANGLE(from + sweep));
  graphics_context_set_fill_color(ctx, GColorWhite);
  graphics_fill_radial(ctx, rim, GOvalScaleModeFitCircle, 5,
                       DEG_TO_TRIGANGLE(from + (sweep * page) / pages),
                       DEG_TO_TRIGANGLE(from + (sweep * (page + 1)) / pages));
}
#endif

static void draw_list(GContext *ctx, GRect bounds, ListKind kind) {
  if (!s_snap.has_data) {
    graphics_context_set_fill_color(ctx, GColorBlack);
    graphics_fill_rect(ctx, bounds, 0, GCornerNone);
    draw_waiting(ctx, bounds);
    return;
  }
  if (tween_running(TW_SCROLL) && s_scroll_kind == kind) {
    const int h = bounds.size.h;
    const int moved = tween_scaled(TW_SCROLL, h);
    draw_list_page(ctx, bounds, kind, s_scroll_from, -s_scroll_dir * moved, false);
    draw_list_page(ctx, bounds, kind, s_list_page[kind], s_scroll_dir * (h - moved), true);
  } else {
    draw_list_page(ctx, bounds, kind, s_list_page[kind], 0, true);
  }
#ifdef PBL_ROUND
  draw_page_mark(ctx, bounds, s_list_page[kind], prv_list_pages(kind));
#endif
  draw_hints(ctx, bounds, true, prv_next_screen(s_list_window[kind]) != NULL, s_list_page[kind] > 0,
             s_list_page[kind] < prv_list_pages(kind) - 1);
}

static void bolus_list_update_proc(Layer *layer, GContext *ctx) {
  draw_list(ctx, layer_get_bounds(layer), LIST_BOLUS);
  draw_pull(ctx, layer_get_bounds(layer));
}

static void carb_list_update_proc(Layer *layer, GContext *ctx) {
  draw_list(ctx, layer_get_bounds(layer), LIST_CARBS);
  draw_pull(ctx, layer_get_bounds(layer));
}

static void readings_list_update_proc(Layer *layer, GContext *ctx) {
  draw_list(ctx, layer_get_bounds(layer), LIST_READINGS);
  draw_pull(ctx, layer_get_bounds(layer));
}

// ---------------------------------------------------------------------------
// Age refresh
// ---------------------------------------------------------------------------

// Nothing on screen shows seconds, so the minute tick redraws the clock and the
// ages. What cannot wait for it is the reading's age, and a reading or loop run
// going overdue: a timer redraws for those the moment they change.

static void age_timer_callback(void *data);

// Seconds until the first of those changes, or 0 if none is coming.
static int prv_next_age_change(void) {
  if (!s_snap.has_data) return 0;
  const time_t now = time(NULL);
  int next = 0;
  const int age = (int)(now - (time_t)s_snap.bg_epoch);
  if (age <= STALE_AFTER_SECONDS) {
    const int to_stale = STALE_AFTER_SECONDS + 1 - age;
    const int to_minute = age < 0 ? 60 - age : 60 - age % 60;
    next = to_stale < to_minute ? to_stale : to_minute;
  }
  const int loop_age = (int)(now - (time_t)s_snap.loop_epoch);
  if (s_snap.loop_epoch > 0 && loop_age <= LOOP_WARN_MINUTES * 60) {
    const int to_warn = LOOP_WARN_MINUTES * 60 + 1 - loop_age;
    if (next == 0 || to_warn < next) next = to_warn;
  }
  return next;
}

// Called on every tick and message, so anything over a minute off can be left
// to a later call, which also picks up a change to the watch's clock.
static void prv_schedule_age_redraw(void) {
  if (s_age_timer) {
    app_timer_cancel(s_age_timer);
    s_age_timer = NULL;
  }
  const int next = prv_next_age_change();
  if (next > 0 && next <= 60) {
    s_age_timer = app_timer_register(next * 1000, age_timer_callback, NULL);
  }
}

static void age_timer_callback(void *data) {
  s_age_timer = NULL;
  prv_mark_dirty();
  prv_schedule_age_redraw();
}

static void tick_handler(struct tm *tick_time, TimeUnits units_changed) {
  prv_mark_dirty();
  prv_schedule_age_redraw();
}

// ---------------------------------------------------------------------------
// AppMessage
// ---------------------------------------------------------------------------

// One send is in flight from here until the sent or failed callback.
static bool s_outbox_in_flight;
// Set once the firmware has refused every send for OUTBOX_STUCK_MS.
static bool s_outbox_stuck;
static AppTimer *s_outbox_timer;
// The firmware gives a send 10 s to be acknowledged. Being BUSY for this long
// with nothing in flight, or in flight for this long, is not waiting any more.
#define OUTBOX_STUCK_MS 15000

static void prv_start_refresh(void);
static void prv_restart_app(void);

static void prv_outbox_timer_stop(void) {
  if (s_outbox_timer) {
    app_timer_cancel(s_outbox_timer);
    s_outbox_timer = NULL;
  }
}

static void outbox_timer_callback(void *data) {
  s_outbox_timer = NULL;
  s_outbox_in_flight = false;
  s_outbox_stuck = true;
  prv_start_refresh();  // one more try: a restart if it is refused as well
}

// Asks the phone for a reading. False if an earlier send still holds the outbox,
// so this ask is worth repeating soon.
static bool request_update(void) {
  if (s_outbox_in_flight) return false;

  DictionaryIterator *iter;
  AppMessageResult result = app_message_outbox_begin(&iter);
  if (result != APP_MSG_OK) {
    APP_LOG(APP_LOG_LEVEL_ERROR, "outbox_begin failed: %d", (int)result);
    if (s_outbox_stuck) {
      prv_restart_app();
      return true;
    }
    if (!s_outbox_timer) {
      s_outbox_timer = app_timer_register(OUTBOX_STUCK_MS, outbox_timer_callback, NULL);
    }
    return false;
  }
  s_outbox_stuck = false;
  prv_outbox_timer_stop();

  // 2 asks for a fresh fetch (pull to refresh); 1 may be answered from the
  // phone's copy of the last send.
  dict_write_uint8(iter, MESSAGE_KEY_REQUEST, s_force_refresh ? 2 : 1);
  if (s_force_refresh) dict_write_uint32(iter, MESSAGE_KEY_REFRESH_ID, s_refresh_id);
  result = app_message_outbox_send();
  if (result != APP_MSG_OK) {
    APP_LOG(APP_LOG_LEVEL_ERROR, "outbox_send failed: %d", (int)result);
    return true;
  }
  s_outbox_in_flight = true;
  s_outbox_timer = app_timer_register(OUTBOX_STUCK_MS, outbox_timer_callback, NULL);
  return true;
}

// One request at open is not enough. The first send goes out from init(),
// before the event loop runs and usually before the phone has finished binding
// the companion, and every way it can fail is silent - so the ask is repeated
// on a backoff until an answer actually arrives. The last step repeats for as
// long as the app is open: a phone app that was asleep can take longer than
// the whole backoff to come round, and nothing else would ask it again.
static const uint16_t REFRESH_BACKOFF_MS[] = { 1500, 4000, 10000, 25000, 60000 };
#define REFRESH_STEPS \
    ((int)(sizeof(REFRESH_BACKOFF_MS) / sizeof(REFRESH_BACKOFF_MS[0])))
// After a request timed out: straight away, as the wait has been long enough.
#define REFRESH_RESEND_MS 500

// Once answered, the JS polls by itself, but a phone may suspend its timers in
// the background, so the watch asks again when a reading it should have had by
// now has not come. A JS that is polling gets there first (5 min 20 s after the
// reading), so this normally sends nothing.
#define EXPECT_AFTER_READING_SEC (6 * 60 + 40)
#define EXPECT_OVERDUE_SEC (6 * 60)

static int s_refresh_attempt;

static void refresh_timer_callback(void *data);

static void prv_cancel_refresh(void) {
  if (s_refresh_timer) {
    app_timer_cancel(s_refresh_timer);
    s_refresh_timer = NULL;
  }
}

static void prv_arm_refresh(uint32_t delay_ms) {
  prv_cancel_refresh();
  s_refresh_timer = app_timer_register(delay_ms, refresh_timer_callback, NULL);
}

// Asks now, and arms the next ask. A step of the backoff is not used up while an
// earlier send holds the outbox.
static void prv_ask(void) {
  const int step = s_refresh_attempt;
  if (request_update() && step < REFRESH_STEPS - 1) s_refresh_attempt++;
  prv_arm_refresh(REFRESH_BACKOFF_MS[step]);
}

// Starts a fresh round: ask now, then keep asking until an answer lands.
static void prv_start_refresh(void) {
  s_refresh_attempt = 0;
  prv_ask();
}

static void refresh_timer_callback(void *data) {
  s_refresh_timer = NULL;
  prv_ask();
}

// Answered: the next ask waits until the reading after this one is overdue.
static void prv_expect_next(int32_t bg_epoch) {
  int32_t wait = bg_epoch + EXPECT_AFTER_READING_SEC - (int32_t)time(NULL);
  if (wait < 60 || wait > EXPECT_AFTER_READING_SEC) wait = EXPECT_OVERDUE_SEC;
  s_refresh_attempt = 0;
  prv_arm_refresh((uint32_t)wait * 1000);
}

// The firmware can leave the outbox BUSY for good: when a send's
// acknowledgement times out and the send itself then fails, as when the link
// drops after the phone has been asleep, it waits for a callback that has
// already been (PebbleOS issue 3446). No request can leave the watch after
// that, a pull included, and only a new run of the app clears it. So the app
// closes and has a wakeup open it again a moment later.
#define RESTART_KEY 7
#define RESTART_MIN_SEC (5 * 60)
#define RESTART_DELAY_SEC 2
enum { RESTART_ROUTINE = 0, RESTART_PULL = 1 };

static void prv_restart_app(void) {
  // With no phone there is nobody to ask; connection_handler comes back here.
  if (!connection_service_peek_pebble_app_connection()) return;
  const int32_t now = (int32_t)time(NULL);
  const int32_t last = persist_exists(RESTART_KEY) ? persist_read_int(RESTART_KEY) : 0;
  if (now >= last && now - last < RESTART_MIN_SEC) return;  // never in a loop
  wakeup_cancel_all();
  const WakeupId id = wakeup_schedule(now + RESTART_DELAY_SEC,
                                      s_force_refresh ? RESTART_PULL : RESTART_ROUTINE, false);
  if (id < 0) {
    APP_LOG(APP_LOG_LEVEL_ERROR, "restart not scheduled: %d", (int)id);
    return;
  }
  persist_write_int(RESTART_KEY, now);
  APP_LOG(APP_LOG_LEVEL_WARNING, "outbox stuck, restarting");
  window_stack_pop_all(false);
}

// Whether this run was opened by prv_restart_app to finish a pull.
static bool prv_restarted_for_pull(void) {
  WakeupId id;
  int32_t reason;
  return launch_reason() == APP_LAUNCH_WAKEUP && wakeup_get_launch_event(&id, &reason) &&
         reason == RESTART_PULL;
}

// Ends the spinner with a tick (data arrived) or a "!" (a status, or nothing).
static void prv_pull_finish(bool ok) {
  s_force_refresh = false;
  if (s_pull_timer) {
    app_timer_cancel(s_pull_timer);
    s_pull_timer = NULL;
  }
  if (s_pull != PULL_LOADING) return;
  s_pull = PULL_DONE;
  s_pull_ok = ok;
  tween_stop(TW_SPIN);
  tween_start(TW_DONE, PULL_DONE_MS, AnimationCurveEaseIn, 1);
  prv_mark_dirty();
}

static void pull_timeout_callback(void *data) {
  s_pull_timer = NULL;
  prv_pull_finish(false);
}

static int32_t tuple_to_int32(const Tuple *tuple);

// A message has arrived: whether it settles what the watch was asking for.
// While a pull is waiting only its own answer does - a routine poll landing
// meanwhile is shown, but is neither a tick nor a reason to stop asking.
static void prv_answered(DictionaryIterator *iter, bool ok) {
  if (s_pull == PULL_LOADING) {
    const Tuple *id = dict_find(iter, MESSAGE_KEY_REFRESH_ID);
    if (!id || (uint32_t)tuple_to_int32(id) != s_refresh_id) return;
  }
  const Tuple *epoch = dict_find(iter, MESSAGE_KEY_BG_EPOCH);
  prv_expect_next(epoch ? tuple_to_int32(epoch) : 0);
  prv_pull_finish(ok);
}

// A pull or SELECT: fetch now, from Nightscout rather than the phone's cache.
static void prv_manual_refresh(void) {
  if (s_pull == PULL_LOADING) return;  // one already running answers this too
  s_pull = PULL_LOADING;
  s_force_refresh = true;
  // From the clock, so an id from an earlier run of the app is never reused
  // and a kept-alive JS cannot answer with that run's data.
  const uint32_t now = (uint32_t)time(NULL);
  s_refresh_id = now > s_refresh_id ? now : s_refresh_id + 1;
  if (s_pull_timer) app_timer_cancel(s_pull_timer);
  s_pull_timer = app_timer_register(PULL_TIMEOUT_MS, pull_timeout_callback, NULL);
  tween_stop(TW_DONE);
  tween_start(TW_SPIN, PULL_TIMEOUT_MS, AnimationCurveLinear, 1);
  prv_start_refresh();
}

static void connection_handler(bool connected) {
  if (!connected) return;
  // Back in range: ask again rather than sitting on whatever was cached until
  // the JS next polls.
  APP_LOG(APP_LOG_LEVEL_INFO, "phone connected, re-requesting");
  prv_start_refresh();
}

// A Tuple's storage is only as wide as the value that was written, so reading
// value->int32 from a one-byte tuple runs off the end of it and into the next
// tuple's header. PebbleKit JS picks the narrowest width that fits each number,
// so the width has to be honoured rather than assumed.
//
// Strings are parsed too: Clay sends a select's value as "0"/"1"/"2", and
// reading that as 0 would silently pin the units setting to its default.
static int32_t tuple_to_int32(const Tuple *tuple) {
  if (tuple->type == TUPLE_CSTRING) {
    // Bounded by the tuple's own length rather than trusting a terminator,
    // and capped well short of int32 overflow: these are small settings
    // values, so anything longer is malformed.
    const char *c = tuple->value->cstring;
    const uint16_t n = tuple->length;
    uint16_t i = 0;
    int32_t sign = 1, value = 0;
    if (n > 0 && c[0] == '-') { sign = -1; i = 1; }
    for (; i < n && c[i] >= '0' && c[i] <= '9'; i++) {
      if (value > 99999999) break;
      value = value * 10 + (c[i] - '0');
    }
    return sign * value;
  }
  if (tuple->type == TUPLE_INT) {
    switch (tuple->length) {
      case 1: return tuple->value->int8;
      case 2: return tuple->value->int16;
      default: return tuple->value->int32;
    }
  }
  if (tuple->type == TUPLE_UINT) {
    switch (tuple->length) {
      case 1: return tuple->value->uint8;
      case 2: return tuple->value->uint16;
      default: return (int32_t)tuple->value->uint32;
    }
  }
  return 0;
}

static void copy_text_tuple(const Tuple *tuple, char *dest, size_t dest_len) {
  if (tuple->type != TUPLE_CSTRING) return;
  strncpy(dest, tuple->value->cstring, dest_len - 1);
  dest[dest_len - 1] = '\0';
}

// Clay settings arrive as their own AppMessage from PebbleKit JS, separate from
// the data messages, so they have to be handled before the BG_MGDL check below
// rejects the message as dataless.
static bool handle_settings_message(DictionaryIterator *iter) {
  const Settings before = s_settings;
  bool changed = false;
  Tuple *t;

  if ((t = dict_find(iter, MESSAGE_KEY_CFG_SHOW_GRAPH))) {
    s_settings.show_graph = tuple_to_int32(t) != 0;
    changed = true;
  }
  if ((t = dict_find(iter, MESSAGE_KEY_CFG_SHOW_INSULIN))) {
    s_settings.show_insulin = tuple_to_int32(t) != 0;
    changed = true;
  }
  // The element toggles all share one shape.
  const struct { uint32_t key; bool *field; } toggles[] = {
    { MESSAGE_KEY_CFG_SHOW_TIME, &s_settings.show_time },
    { MESSAGE_KEY_CFG_SHOW_TREATMENT_ROW, &s_settings.show_treatment_row },
    { MESSAGE_KEY_CFG_SHOW_LOOP_ROW, &s_settings.show_loop_row },
    { MESSAGE_KEY_CFG_SHOW_PUMP, &s_settings.show_pump },
    { MESSAGE_KEY_CFG_SHOW_BOLUSES, &s_settings.show_boluses },
    { MESSAGE_KEY_CFG_SHOW_PREDICTIONS, &s_settings.show_predictions },
    { MESSAGE_KEY_CFG_ANIMATIONS, &s_settings.animations },
    { MESSAGE_KEY_CFG_BACK_CLOSES, &s_settings.back_closes },
    // Its own key on round, where the default differs: see config.js.
    { PBL_IF_ROUND_ELSE(MESSAGE_KEY_CFG_GRAPH_LINE_ROUND, MESSAGE_KEY_CFG_GRAPH_LINE), &s_settings.graph_line },
    { MESSAGE_KEY_CFG_GRAPH_RIM, &s_settings.graph_rim },
    { MESSAGE_KEY_CFG_ONE_PAGE, &s_settings.one_page },
  };
  for (size_t i = 0; i < sizeof(toggles) / sizeof(toggles[0]); i++) {
    if ((t = dict_find(iter, toggles[i].key))) {
      *toggles[i].field = tuple_to_int32(t) != 0;
      changed = true;
    }
  }
  // Its own keys on round, which has no details screen: see config.js.
  const uint32_t screen_keys[] = {
#ifdef PBL_ROUND
    MESSAGE_KEY_CFG_SCREEN_ROUND_1, MESSAGE_KEY_CFG_SCREEN_ROUND_2, MESSAGE_KEY_CFG_SCREEN_ROUND_3,
#else
    MESSAGE_KEY_CFG_SCREEN_1, MESSAGE_KEY_CFG_SCREEN_2, MESSAGE_KEY_CFG_SCREEN_3, MESSAGE_KEY_CFG_SCREEN_4,
#endif
  };
  for (size_t i = 0; i < sizeof(screen_keys) / sizeof(screen_keys[0]); i++) {
    if ((t = dict_find(iter, screen_keys[i]))) {
      const int32_t screen = tuple_to_int32(t);
      if (screen >= SCREEN_NONE && screen < SCREEN_IDS) {
        s_settings.screens[i] = (uint8_t)screen;
        changed = true;
      }
    }
  }
  if ((t = dict_find(iter, MESSAGE_KEY_CFG_UNITS))) {
    int32_t units = tuple_to_int32(t);
    if (units >= UNITS_FOLLOW_SERVER && units <= UNITS_MMOL) {
      s_settings.units = (uint8_t)units;
      changed = true;
    }
  }
  // Never "automatic": the phone sends the language it works out to.
  if ((t = dict_find(iter, MESSAGE_KEY_CFG_LANGUAGE))) {
    const int32_t language = tuple_to_int32(t);
    if (language >= LANG_EN && language < LANG_END) {
      s_settings.language = (uint8_t)language;
      s_language = s_settings.language;
      changed = true;
    }
  }
  // Clay's colour picker sends 0xRRGGBB, which GColorFromHEX maps onto the
  // nearest colour the display can actually produce.
  if ((t = dict_find(iter, MESSAGE_KEY_CFG_COLOR_LOW))) {
    s_settings.colour_low = GColorFromHEX(tuple_to_int32(t));
    changed = true;
  }
  if ((t = dict_find(iter, MESSAGE_KEY_CFG_COLOR_IN_RANGE))) {
    s_settings.colour_in_range = GColorFromHEX(tuple_to_int32(t));
    changed = true;
  }
  if ((t = dict_find(iter, MESSAGE_KEY_CFG_COLOR_HIGH))) {
    s_settings.colour_high = GColorFromHEX(tuple_to_int32(t));
    changed = true;
  }

  if (changed) {
    // The JS repeats the settings at every start: no flash write for the same ones.
    if (memcmp(&before, &s_settings, sizeof(before)) != 0) prv_save_settings();
    // The screens behind the one on top are in the old order, and it may itself have
    // been hidden: start again from the main screen.
    if (memcmp(before.screens, s_settings.screens, sizeof(before.screens)) != 0 &&
        window_stack_contains_window(s_window)) {
      while (window_stack_get_top_window() != s_window) window_stack_pop(false);
    }
    if (!s_settings.animations) {
      // Turned off mid-flourish: finish it now rather than let it play out.
      const TweenId decorative[] = { TW_REVEAL, TW_PULSE, TW_WAIT, TW_LIST, TW_SCROLL, TW_HINT };
      for (size_t i = 0; i < sizeof(decorative) / sizeof(decorative[0]); i++) {
        tween_stop(decorative[i]);
      }
    }
    APP_LOG(APP_LOG_LEVEL_INFO, "settings updated: graph=%d units=%d",
            (int)s_settings.show_graph, (int)s_settings.units);
    prv_mark_dirty();
  }
  return changed;
}

// Copies a byte-array tuple into a bucket array, returning the new length.
static int copy_buckets(const Tuple *t, uint8_t *dest, int max) {
  if (t->type != TUPLE_BYTE_ARRAY) return 0;
  int len = t->length;
  if (len > max) len = max;
  memcpy(dest, t->value->data, len);
  return len;
}

// Every data message is a complete snapshot built by the JS from fresh
// Nightscout responses, so anything it could not read is simply absent and
// must show as unknown. This is the opposite of the AAPS app, which carries
// absent sections forward because AAPS broadcasts partial bundles; nothing
// here produces a partial message, so a carried value could only be a stale
// one. Units and thresholds are the exception: they are server settings, not
// readings, and the JS leaves them out only when status.json failed.
static void prv_reset_readings(void) {
  s_snap.trend = 0;
  s_snap.has_delta = false;
  s_snap.delta_mgdl = 0;
  s_snap.has_iob = false;
  s_snap.iob_x100 = 0;
  s_snap.cob_g = -1;
  s_snap.basal_x100 = -1;
  s_snap.tbr_active = false;
  s_snap.loop_epoch = 0;
  s_snap.loop_state = 0;
  s_snap.pump_battery = -1;
  s_snap.reservoir_x10 = -1;
  s_snap.profile_text[0] = '\0';
  s_snap.temp_profile = false;
  s_snap.history_len = 0;
  s_snap.iob_history_len = 0;
  s_snap.pred_iob_len = 0;
  s_snap.pred_uam_len = 0;
  s_tx.bolus_len = 0;
  s_tx.smb_len = 0;
  memset(&s_det, 0, sizeof(s_det));
  memset(&s_lists, 0, sizeof(s_lists));
}

static void inbox_received_callback(DictionaryIterator *iter, void *context) {
  bool was_settings = handle_settings_message(iter);

  Tuple *t;
  Tuple *status = dict_find(iter, MESSAGE_KEY_STATUS_TEXT);
  Tuple *bg = dict_find(iter, MESSAGE_KEY_BG_MGDL);

  if (!bg) {
    if (status) {
      // The JS answered, with a problem rather than data. It retries on its
      // own schedule, so stop asking; what is on screen stays, ageing into
      // STALE as it should, with the reason in the footer.
      copy_text_tuple(status, s_status_text, sizeof(s_status_text));
      tween_stop(TW_WAIT);  // the text takes the dots' place
      prv_answered(iter, false);
      APP_LOG(APP_LOG_LEVEL_INFO, "status: %s", s_status_text);
      prv_mark_dirty();
    } else if (!was_settings) {
      APP_LOG(APP_LOG_LEVEL_INFO, "message without BG_MGDL, ignoring");
    }
    return;
  }

  // For the arrival animations below.
  const bool had_data = s_snap.has_data;
  const int32_t prev_epoch = s_snap.bg_epoch;

  prv_reset_readings();
  s_status_text[0] = '\0';
  if (status) copy_text_tuple(status, s_status_text, sizeof(s_status_text));

  s_snap.bg_mgdl = (int)tuple_to_int32(bg);
  s_snap.has_data = true;
  s_data_at = (int32_t)time(NULL);
  s_unsaved = true;
  // Live data supersedes anything restored from flash, and the ask is answered.
  s_from_cache = false;
  prv_answered(iter, true);

  if ((t = dict_find(iter, MESSAGE_KEY_TREND))) s_snap.trend = (int)tuple_to_int32(t);
  if ((t = dict_find(iter, MESSAGE_KEY_DELTA_MGDL))) {
    s_snap.delta_mgdl = (int)tuple_to_int32(t);
    s_snap.has_delta = true;
  }
  if ((t = dict_find(iter, MESSAGE_KEY_BG_EPOCH))) s_snap.bg_epoch = tuple_to_int32(t);
  if ((t = dict_find(iter, MESSAGE_KEY_UNITS_MMOL))) s_snap.mmol = tuple_to_int32(t) != 0;
  if ((t = dict_find(iter, MESSAGE_KEY_HIGH_MGDL))) s_snap.high_mgdl = (int)tuple_to_int32(t);
  if ((t = dict_find(iter, MESSAGE_KEY_LOW_MGDL))) s_snap.low_mgdl = (int)tuple_to_int32(t);

  if ((t = dict_find(iter, MESSAGE_KEY_IOB_X100))) {
    s_snap.iob_x100 = (int)tuple_to_int32(t);
    s_snap.has_iob = true;
  }
  if ((t = dict_find(iter, MESSAGE_KEY_COB_G))) s_snap.cob_g = (int)tuple_to_int32(t);
  if ((t = dict_find(iter, MESSAGE_KEY_BASAL_X100))) s_snap.basal_x100 = (int)tuple_to_int32(t);
  if ((t = dict_find(iter, MESSAGE_KEY_TBR_ACTIVE))) s_snap.tbr_active = tuple_to_int32(t) != 0;

  if ((t = dict_find(iter, MESSAGE_KEY_LOOP_EPOCH))) s_snap.loop_epoch = tuple_to_int32(t);
  if ((t = dict_find(iter, MESSAGE_KEY_LOOP_STATE))) s_snap.loop_state = (int)tuple_to_int32(t);

  if ((t = dict_find(iter, MESSAGE_KEY_PUMP_BATTERY))) s_snap.pump_battery = (int)tuple_to_int32(t);
  if ((t = dict_find(iter, MESSAGE_KEY_RESERVOIR_X10))) s_snap.reservoir_x10 = (int)tuple_to_int32(t);

  if ((t = dict_find(iter, MESSAGE_KEY_PROFILE_TEXT))) {
    copy_text_tuple(t, s_snap.profile_text, sizeof(s_snap.profile_text));
  }
  if ((t = dict_find(iter, MESSAGE_KEY_TEMP_PROFILE))) s_snap.temp_profile = tuple_to_int32(t) != 0;

  if ((t = dict_find(iter, MESSAGE_KEY_HISTORY_STEP_MIN))) {
    s_snap.history_step_min = prv_step_min((int)tuple_to_int32(t));
  }
  if ((t = dict_find(iter, MESSAGE_KEY_BG_HISTORY))) {
    s_snap.history_len = copy_buckets(t, s_snap.history, HISTORY_MAX);
  }
  if ((t = dict_find(iter, MESSAGE_KEY_IOB_HISTORY))) {
    s_snap.iob_history_len = copy_buckets(t, s_snap.iob_history, HISTORY_MAX);
  }
  if ((t = dict_find(iter, MESSAGE_KEY_PRED_IOB))) {
    s_snap.pred_iob_len = copy_buckets(t, s_snap.pred_iob, FUTURE_MAX);
  }
  if ((t = dict_find(iter, MESSAGE_KEY_PRED_UAM))) {
    s_snap.pred_uam_len = copy_buckets(t, s_snap.pred_uam, FUTURE_MAX);
  }
  if ((t = dict_find(iter, MESSAGE_KEY_BOLUS_HISTORY))) {
    s_tx.bolus_len = copy_buckets(t, s_tx.bolus, HISTORY_MAX);
  }
  if ((t = dict_find(iter, MESSAGE_KEY_SMB_HISTORY))) {
    s_tx.smb_len = copy_buckets(t, s_tx.smb, HISTORY_MAX);
  }

  if ((t = dict_find(iter, MESSAGE_KEY_EVENTUAL_MGDL))) s_det.eventual_mgdl = (int)tuple_to_int32(t);
  if ((t = dict_find(iter, MESSAGE_KEY_TARGET_MGDL))) s_det.target_mgdl = (int)tuple_to_int32(t);
  if ((t = dict_find(iter, MESSAGE_KEY_SENS_X100))) s_det.sens_x100 = (int)tuple_to_int32(t);
  if ((t = dict_find(iter, MESSAGE_KEY_TBR_END_EPOCH))) s_det.tbr_end = tuple_to_int32(t);
  if ((t = dict_find(iter, MESSAGE_KEY_LOOP_REASON))) {
    copy_text_tuple(t, s_det.reason, sizeof(s_det.reason));
  }
  if ((t = dict_find(iter, MESSAGE_KEY_CAGE_EPOCH))) s_det.cage = tuple_to_int32(t);
  if ((t = dict_find(iter, MESSAGE_KEY_SAGE_EPOCH))) s_det.sage = tuple_to_int32(t);
  if ((t = dict_find(iter, MESSAGE_KEY_IAGE_EPOCH))) s_det.iage = tuple_to_int32(t);
  if ((t = dict_find(iter, MESSAGE_KEY_BAGE_EPOCH))) s_det.bage = tuple_to_int32(t);
  const uint32_t list_keys[LIST_KINDS] = { MESSAGE_KEY_BOLUS_LIST, MESSAGE_KEY_CARB_LIST,
                                           MESSAGE_KEY_READING_LIST };
  for (int i = 0; i < LIST_KINDS; i++) {
    if ((t = dict_find(iter, list_keys[i])) && t->type == TUPLE_BYTE_ARRAY) {
      // A lone 0 byte is the JS saying "none": known, but empty.
      int len = t->length;
      const int cap = prv_list_max((ListKind)i) * LIST_ENTRY_BYTES;
      if (len > cap) len = cap;
      memcpy(prv_list_bytes((ListKind)i), t->value->data, len);
      s_lists.n[i] = (uint8_t)(len / LIST_ENTRY_BYTES);
      s_lists.known[i] = true;
    }
  }

  APP_LOG(APP_LOG_LEVEL_INFO, "bg=%d trend=%d iob=%d cob=%d hist=%d bolus=%d smb=%d",
          s_snap.bg_mgdl, s_snap.trend, s_snap.iob_x100, s_snap.cob_g, s_snap.history_len,
          s_tx.bolus_len, s_tx.smb_len);

  // First data: the graph wipes in. A newer reading than the one on screen:
  // the pulse - but never for a reading already old enough to be STALE,
  // since a flourish would dress it up as news.
  if (!had_data) {
    tween_stop(TW_WAIT);
    tween_start(TW_REVEAL, 600, AnimationCurveEaseOut, 1);
  } else if (s_snap.bg_epoch != prev_epoch &&
             time(NULL) - (time_t)s_snap.bg_epoch <= STALE_AFTER_SECONDS) {
    tween_start(TW_PULSE, 900, AnimationCurveEaseOut, 1);
  }

  // Only when the reading itself moved on: the JS polls more often than the
  // CGM reports, and deinit() catches whatever changed in between.
  if (s_snap.bg_epoch != s_saved_epoch) {
    prv_save_snapshot();
  }

  prv_schedule_age_redraw();
  prv_mark_dirty();
}

static void inbox_dropped_callback(AppMessageResult reason, void *context) {
  APP_LOG(APP_LOG_LEVEL_ERROR, "inbox dropped: %d", (int)reason);
}

static void outbox_failed_callback(DictionaryIterator *iter, AppMessageResult reason,
                                   void *context) {
  APP_LOG(APP_LOG_LEVEL_ERROR, "outbox failed: %d", (int)reason);
  s_outbox_in_flight = false;
  prv_outbox_timer_stop();
  // The timer armed with the request covers a quick failure, nearly always "the
  // phone link was not up yet". One that took the whole ten seconds to fail has
  // waited long enough, and a pull has not much longer. Not once the backoff is
  // down to its last step, though: that would keep the radio busy for nobody.
  if (reason == APP_MSG_SEND_TIMEOUT &&
      (s_force_refresh || s_refresh_attempt < REFRESH_STEPS - 1)) {
    prv_arm_refresh(REFRESH_RESEND_MS);
  }
}

static void outbox_sent_callback(DictionaryIterator *iter, void *context) {
  APP_LOG(APP_LOG_LEVEL_DEBUG, "outbox sent");
  s_outbox_in_flight = false;
  prv_outbox_timer_stop();
}

// ---------------------------------------------------------------------------
// Demo data (emulator only, compiled out of release builds)
// ---------------------------------------------------------------------------

#ifdef PBLNS_DEMO
static int s_demo_index = 0;

static void demo_fill_history(int end_bg) {
  s_snap.history_len = 24;
  s_snap.history_step_min = 5;
  for (int i = 0; i < s_snap.history_len; i++) {
    if (i >= 7 && i <= 9) {   // a deliberate CGM dropout
      s_snap.history[i] = 0;
      continue;
    }
    // Crude arc so the plot has shape without needing floating point.
    int t = i - 12;
    int value = end_bg - 20 + (144 - t * t) / 4;
    if (value < 40) value = 40;
    if (value > 340) value = 340;
    s_snap.history[i] = (uint8_t)(value / 2);
  }
  s_snap.history[s_snap.history_len - 1] = (uint8_t)(end_bg / 2);

  // A bolus partway in decaying towards the current IOB, with its own gap in
  // different buckets from the glucose one so the two read as independent.
  s_snap.iob_history_len = s_snap.history_len;
  const int end_x10 = s_snap.iob_x100 / 10;
  for (int i = 0; i < s_snap.iob_history_len; i++) {
    if (i == 3 || i == 4) {
      s_snap.iob_history[i] = 0;
      continue;
    }
    int x10 = i < 8 ? 4 + i * 3 : end_x10 + (36 - end_x10) * (24 - i) / 16;
    s_snap.iob_history[i] = (uint8_t)(x10 + IOB_BYTE_OFFSET);
  }
  s_snap.iob_history[s_snap.iob_history_len - 1] = (uint8_t)(end_x10 + IOB_BYTE_OFFSET);

  // A meal bolus, a correction inside the CGM dropout (so its marker has to
  // find a neighbouring reading), a small one, and a run of SMBs.
  memset(&s_tx, 0, sizeof(s_tx));
  s_tx.bolus_len = s_snap.history_len;
  s_tx.smb_len = s_snap.history_len;
  s_tx.bolus[4] = 45;
  s_tx.bolus[9] = 12;
  s_tx.bolus[15] = 8;
  s_tx.smb[17] = 3;
  s_tx.smb[18] = 2;
  s_tx.smb[20] = 4;
  s_tx.smb[22] = 1;
}

// IOB drifts down from the current value; UAM rises, so the two curves are
// visibly distinct and the auto-scaling gets exercised in both directions.
static void demo_fill_predictions(int end_bg) {
  s_snap.pred_iob_len = 12;
  s_snap.pred_uam_len = 12;
  for (int i = 0; i < 12; i++) {
    int iob = end_bg - (i * i) / 2;
    if (iob < 40) iob = 40;
    if (iob > 340) iob = 340;
    s_snap.pred_iob[i] = (uint8_t)(iob / 2);

    int uam = end_bg + i * 6;
    if (uam > 340) uam = 340;
    s_snap.pred_uam[i] = (uint8_t)(uam / 2);
  }
}

#define DEMO_STATES 7

// pairs = { minutes ago, value, ... }
static void demo_set_list(ListKind kind, int32_t now, const int *pairs, int n) {
  for (int i = 0; i < n; i++) {
    const uint32_t t = (uint32_t)(now - pairs[2 * i] * 60);
    const int v = pairs[2 * i + 1];
    uint8_t *b = prv_list_bytes(kind) + i * LIST_ENTRY_BYTES;
    b[0] = t & 255; b[1] = (t >> 8) & 255; b[2] = (t >> 16) & 255; b[3] = (t >> 24) & 255;
    b[4] = v & 255; b[5] = (v >> 8) & 255;
  }
  s_lists.n[kind] = (uint8_t)n;
  s_lists.known[kind] = true;
}

// The readings list from the demo graph's buckets, newest first.
static void demo_readings_from_history(int32_t now) {
  int n = 0;
  for (int i = s_snap.history_len - 1; i >= 0 && n < READING_LIST_MAX; i--) {
    if (!s_snap.history[i]) continue;
    const uint32_t t = (uint32_t)(now - 30 - (s_snap.history_len - 1 - i) * 300);
    const int v = s_snap.history[i] * 2;
    uint8_t *b = s_reading_bytes + n * LIST_ENTRY_BYTES;
    b[0] = t & 255; b[1] = (t >> 8) & 255; b[2] = (t >> 16) & 255; b[3] = (t >> 24) & 255;
    b[4] = v & 255; b[5] = (v >> 8) & 255;
    n++;
  }
  s_lists.n[LIST_READINGS] = (uint8_t)n;
  s_lists.known[LIST_READINGS] = true;
}

static void demo_apply(int index) {
  s_snap.has_data = true;
  s_status_text[0] = '\0';
  s_snap.has_delta = true;
  s_snap.has_iob = true;
  s_snap.mmol = false;
  s_snap.high_mgdl = 180;
  s_snap.low_mgdl = 72;
  s_snap.bg_epoch = (int32_t)time(NULL);
  s_snap.iob_x100 = 191;
  s_snap.cob_g = 24;
  s_snap.basal_x100 = 85;
  s_snap.tbr_active = true;
  s_snap.loop_epoch = (int32_t)time(NULL) - 180;
  s_snap.loop_state = 2;
  s_snap.pump_battery = 87;
  s_snap.reservoir_x10 = 1430;
  strncpy(s_snap.profile_text, "Default (90%)", sizeof(s_snap.profile_text) - 1);
  s_snap.temp_profile = true;

  const int32_t demo_now = (int32_t)time(NULL);
  memset(&s_det, 0, sizeof(s_det));
  s_det.eventual_mgdl = 104;
  s_det.target_mgdl = 100;
  s_det.sens_x100 = 110;
  s_det.tbr_end = demo_now + 23 * 60;
  strncpy(s_det.reason, "ISF 50 CR 8 Dev -9 BGI -1.2", sizeof(s_det.reason) - 1);
  s_det.cage = demo_now - (2 * 86400 + 4 * 3600);   // past CAGE_WARN_H: yellow
  s_det.sage = demo_now - (6 * 86400 + 21 * 3600);
  s_det.iage = demo_now - (3 * 86400 + 1 * 3600);   // past IAGE_URGENT_H: red
  s_det.bage = 0;                                    // none on record
  // Enough SMBs between the boluses that the insulin list scrolls.
  demo_set_list(LIST_BOLUS, demo_now, (const int[]) {
    5, 30 | LIST_SMB_FLAG, 15, 20 | LIST_SMB_FLAG, 35, 450, 50, 40 | LIST_SMB_FLAG,
    70, 10 | LIST_SMB_FLAG, 120, 25 | LIST_SMB_FLAG, 190, 125, 260, 15 | LIST_SMB_FLAG,
    420, 600, 480, 35 | LIST_SMB_FLAG }, 10);
  demo_set_list(LIST_CARBS, demo_now, (const int[]) { 40, 45, 195, 15, 425, 60 }, 3);

  switch (index % DEMO_STATES) {
    case 0:  // in range, flat
      s_snap.bg_mgdl = 112; s_snap.trend = 5; s_snap.delta_mgdl = -2;
      break;
    case 1:  // low, falling fast
      s_snap.bg_mgdl = 58; s_snap.trend = 2; s_snap.delta_mgdl = -14;
      break;
    case 2:  // high, rising
      s_snap.bg_mgdl = 243; s_snap.trend = 8; s_snap.delta_mgdl = 17;
      break;
    case 3:  // stale, loop overdue, and the fetch failing
      s_snap.bg_mgdl = 137; s_snap.trend = 6; s_snap.delta_mgdl = 4;
      s_snap.bg_epoch = (int32_t)time(NULL) - (42 * 60);
      s_snap.loop_epoch = (int32_t)time(NULL) - (35 * 60);
      strncpy(s_status_text, "Nightscout unreachable", sizeof(s_status_text) - 1);
      break;
    case 4:  // mmol/L, unknown trend, no delta, negative IOB, no temp basal or COB
      s_snap.bg_mgdl = 112; s_snap.trend = 0; s_snap.has_delta = false;
      s_snap.mmol = true; s_snap.tbr_active = false; s_snap.cob_g = -1;
      s_det.tbr_end = 0;
      s_snap.iob_x100 = -32;
      s_snap.temp_profile = false;
      strncpy(s_snap.profile_text, "Default", sizeof(s_snap.profile_text) - 1);
      break;
    case 5:  // a CGM-only site: no loop, pump or insulin data at all
      s_snap.bg_mgdl = 154; s_snap.trend = 6; s_snap.delta_mgdl = 5;
      s_snap.has_iob = false; s_snap.cob_g = -1; s_snap.basal_x100 = -1;
      s_snap.tbr_active = false; s_snap.loop_epoch = 0; s_snap.loop_state = 0;
      s_snap.pump_battery = -1; s_snap.reservoir_x10 = -1;
      s_snap.profile_text[0] = '\0'; s_snap.temp_profile = false;
      // Only the sensor is logged on a CGM-only site.
      memset(&s_det, 0, sizeof(s_det));
      s_det.sage = demo_now - (2 * 86400 + 3 * 3600);
      break;
    case 6:  // no history yet, the state after a fresh install
      s_snap.bg_mgdl = 96; s_snap.trend = 5; s_snap.delta_mgdl = 1;
      break;
  }

  if (index % DEMO_STATES == 6) {
    // Fresh install: nothing accumulated, and no loop run to forecast from.
    s_snap.history_len = 0;
    s_snap.iob_history_len = 0;
    s_snap.pred_iob_len = 0;
    s_snap.pred_uam_len = 0;
    s_tx.bolus_len = 0;
    s_tx.smb_len = 0;
  } else {
    demo_fill_history(s_snap.bg_mgdl);
    if (index % DEMO_STATES == 5) {
      // No loop: no insulin series, no boluses recorded, no forecast.
      s_snap.iob_history_len = 0;
      s_tx.bolus_len = 0;
      s_tx.smb_len = 0;
      s_snap.pred_iob_len = 0;
      s_snap.pred_uam_len = 0;
    } else if (index % DEMO_STATES == 3) {
      // Stale reading: the loop is overdue, so there is no current forecast.
      s_snap.pred_iob_len = 0;
      s_snap.pred_uam_len = 0;
    } else {
      demo_fill_predictions(s_snap.bg_mgdl);
    }
  }
  demo_readings_from_history(demo_now);
  prv_mark_dirty();
}

static void up_click_handler(ClickRecognizerRef recognizer, void *context) {
  demo_apply(++s_demo_index);
  prv_schedule_age_redraw();
  // Each demo state stands in for a new reading arriving, which also
  // answers a pending pull.
  prv_pull_finish(true);
  tween_start(TW_PULSE, 900, AnimationCurveEaseOut, 1);
  // Finished animations are freed by the system; a heap that climbs press
  // after press here would mean they are not.
  APP_LOG(APP_LOG_LEVEL_DEBUG, "heap used %d", (int)heap_bytes_used());
}

// Clears to the waiting screen; a second press shows it with a status line,
// the way a missing URL appears on first launch.
static void down_click_handler(ClickRecognizerRef recognizer, void *context) {
  if (!s_snap.has_data && s_status_text[0] == '\0') {
    strncpy(s_status_text, "Set Nightscout URL", sizeof(s_status_text) - 1);
  } else {
    s_status_text[0] = '\0';
  }
  s_snap.has_data = false;
  tween_start(TW_WAIT, WAIT_DOTS_MS, AnimationCurveLinear, 1);
  prv_mark_dirty();
}

// The emulator has no phone to deliver Clay settings, so expose the
// layout toggle on a button to make both modes screenshottable.
static void demo_toggle_graph(ClickRecognizerRef recognizer, void *context) {
  s_settings.show_graph = !s_settings.show_graph;
  prv_mark_dirty();
}

// The emulator has no touch either: long UP steps the pull badge through a
// half pull, an armed pull, and back to nothing.
static void demo_pull_preview(ClickRecognizerRef recognizer, void *context) {
  if (s_pull != PULL_DRAG) {
    s_pull = PULL_DRAG;
    s_pull_dy = PULL_TRIGGER / 2;
  } else if (s_pull_dy < PULL_TRIGGER) {
    s_pull_dy = PULL_TRIGGER;
  } else {
    s_pull = PULL_IDLE;
    s_pull_dy = 0;
  }
  prv_mark_dirty();
}
#endif  // PBLNS_DEMO

// ---------------------------------------------------------------------------
// Window / lifecycle
// ---------------------------------------------------------------------------

static void select_click_handler(ClickRecognizerRef recognizer, void *context) {
  // The same as a pull, badge included, for anyone using the buttons.
  prv_manual_refresh();
#ifdef PBLNS_DEMO
  prv_show_hints();  // the emulator has no touch to show them
#endif
}

// ---------------------------------------------------------------------------
// Screens and touch: swipe left for details, swipe right to go back / exit
// ---------------------------------------------------------------------------

// Pages a list screen by one page; dir +1 is down. Returns false when
// already at that end, so DOWN can move on to the next screen instead.
static bool prv_list_scroll(ListKind kind, int dir) {
  const int next = s_list_page[kind] + dir;
  if (next < 0 || next >= prv_list_pages(kind)) return false;
  s_scroll_from = s_list_page[kind];
  s_scroll_dir = dir;
  s_scroll_kind = kind;
  s_list_page[kind] = next;
  tween_start(TW_SCROLL, LIST_PAGE_MS, AnimationCurveEaseInOut, 1);
  prv_mark_dirty();
  return true;
}

// The ListKind of the list screen on top, or -1.
static int prv_top_list(void) {
  Window *top = window_stack_get_top_window();
  for (int i = 0; i < LIST_KINDS; i++) {
    if (top == s_list_window[i]) return i;
  }
  return -1;
}

// Screens run from the main one through s_settings.screens: by default details (not on
// round) -> boluses -> carbs -> readings. Forward is swipe left or
// DOWN; back is swipe right, UP or BACK. Swipe right and BACK exit from the main
// screen, UP never does. With back_closes set, BACK exits from every screen.
static void prv_show_next(void) {
  Window *next = prv_next_screen(window_stack_get_top_window());
  if (next) window_stack_push(next, prv_animations_on());
}

// A deliberate horizontal stroke: at least this far across the 200px screen,
// mostly horizontal, and quick. Loose enough for a thumb, tight enough that a
// sleeve brushing the glass or a slow drag does not close the app.
#define SWIPE_MIN_DX 60
#define SWIPE_MAX_MS 1000

typedef enum { SWIPE_NONE = 0, SWIPE_RIGHT, SWIPE_LEFT, SWIPE_UP, SWIPE_DOWN } SwipeDir;

static struct {
  bool active;
  bool pull;  // this stroke may become a pull to refresh
  SwipeDir dir;
  int16_t x0, y0;
  uint32_t t0_ms;
} s_swipe;

static uint32_t prv_now_ms(void) {
  time_t sec;
  uint16_t ms;
  time_ms(&sec, &ms);
  return (uint32_t)sec * 1000u + ms;
}

// A pull starts only where there is nothing above to scroll back to: the
// main and details screens, and a list already showing its first row.
static bool prv_pull_allowed(void) {
  if (s_pull == PULL_LOADING) return false;
  Window *top = window_stack_get_top_window();
  if (top == s_window || (s_details_window && top == s_details_window)) return true;
  const int kind = prv_top_list();
  return kind >= 0 && s_list_page[kind] == 0;
}

// A light tick as the pull crosses the trigger, so letting go is a choice.
static const uint32_t PULL_TICK[] = { 25 };

static void prv_pull_track(int16_t x, int16_t y) {
  if (s_pull == PULL_LOADING) return;  // SELECT pressed with a finger down
  const int dx = x - s_swipe.x0;
  const int dy = y - s_swipe.y0;
  const int adx = dx < 0 ? -dx : dx;
  if (dy >= 10 && adx * 2 <= dy) {
    const bool was_armed = s_pull == PULL_DRAG && s_pull_dy >= PULL_TRIGGER;
    // Past the trigger the badge no longer moves.
    if (was_armed && dy >= PULL_TRIGGER) return;
    if (s_pull != PULL_DRAG) tween_stop(TW_DONE);
    s_pull = PULL_DRAG;
    s_pull_dy = dy;
    if (!was_armed && dy >= PULL_TRIGGER) {
      vibes_enqueue_custom_pattern((VibePattern) { .durations = PULL_TICK, .num_segments = 1 });
    }
    prv_mark_dirty();
  } else if (s_pull == PULL_DRAG) {
    // Back up, or turned sideways: no longer a pull.
    s_pull = PULL_IDLE;
    s_pull_dy = 0;
    prv_mark_dirty();
  }
}

static SwipeDir prv_swipe_dir(int16_t x, int16_t y) {
  const int dx = x - s_swipe.x0;
  const int dy = y - s_swipe.y0;
  const int adx = dx < 0 ? -dx : dx;
  const int ady = dy < 0 ? -dy : dy;
  if (adx >= SWIPE_MIN_DX && ady * 2 <= adx) return dx > 0 ? SWIPE_RIGHT : SWIPE_LEFT;
  if (ady >= SWIPE_MIN_DX && adx * 2 <= ady) return dy < 0 ? SWIPE_UP : SWIPE_DOWN;
  return SWIPE_NONE;
}

// Qualifies the stroke as it moves rather than only at lift-off, so the
// gesture does not depend on what coordinates a Liftoff event carries.
static void touch_handler(const TouchEvent *event, void *context) {
  switch (event->type) {
    case TouchEvent_Touchdown:
      prv_show_hints();
      s_swipe.active = true;
      s_swipe.pull = prv_pull_allowed();
      s_swipe.dir = SWIPE_NONE;
      s_swipe.x0 = event->x;
      s_swipe.y0 = event->y;
      s_swipe.t0_ms = prv_now_ms();
      break;
    case TouchEvent_PositionUpdate:
      if (s_swipe.active) {
        SwipeDir d = prv_swipe_dir(event->x, event->y);
        if (d != SWIPE_NONE) s_swipe.dir = d;
        if (s_swipe.pull) prv_pull_track(event->x, event->y);
      }
      break;
    case TouchEvent_Liftoff: {
      if (!s_swipe.active) break;
      s_swipe.active = false;
      // Again on lift, so a swipe that changed screen or page shows the
      // arrows for where it landed.
      prv_show_hints();
      // A pull is judged on how far it went, not how fast - a slow pull is
      // still a pull - and it is never also a swipe.
      if (s_pull == PULL_DRAG) {
        const bool armed = s_pull_dy >= PULL_TRIGGER;
        s_pull = PULL_IDLE;
        s_pull_dy = 0;
        if (armed) {
          APP_LOG(APP_LOG_LEVEL_INFO, "pull: refresh");
          prv_manual_refresh();
        } else {
          prv_mark_dirty();
        }
        break;
      }
      if (s_swipe.dir == SWIPE_NONE && (event->x != 0 || event->y != 0)) {
        s_swipe.dir = prv_swipe_dir(event->x, event->y);
      }
      if (s_swipe.dir == SWIPE_NONE || prv_now_ms() - s_swipe.t0_ms > SWIPE_MAX_MS) break;
      if (s_swipe.dir == SWIPE_RIGHT) {
        // Back one screen, and from the main screen out of the app. The pop
        // animation slides right, the way the finger went.
        APP_LOG(APP_LOG_LEVEL_INFO, "swipe right: back");
        window_stack_pop(prv_animations_on());
      } else if (s_swipe.dir == SWIPE_LEFT) {
        prv_show_next();
      } else if (prv_top_list() >= 0) {
        // Finger up scrolls the list on, like any phone list.
        prv_list_scroll((ListKind)prv_top_list(), s_swipe.dir == SWIPE_UP ? 1 : -1);
      }
      break;
    }
  }
}

static void next_click_handler(ClickRecognizerRef recognizer, void *context) {
  prv_show_next();
}

// DOWN opens the next screen for anyone not using touch. The demo build
// already spends a short DOWN press, so there it is a long press.
static void click_config_provider(void *context) {
  window_single_click_subscribe(BUTTON_ID_SELECT, select_click_handler);
#ifdef PBLNS_DEMO
  window_single_click_subscribe(BUTTON_ID_UP, up_click_handler);
  window_single_click_subscribe(BUTTON_ID_DOWN, down_click_handler);
  window_long_click_subscribe(BUTTON_ID_SELECT, 500, demo_toggle_graph, NULL);
  window_long_click_subscribe(BUTTON_ID_DOWN, 500, next_click_handler, NULL);
  window_long_click_subscribe(BUTTON_ID_UP, 500, demo_pull_preview, NULL);
#else
  window_single_click_subscribe(BUTTON_ID_DOWN, next_click_handler);
#endif
}

// The secondary screens: UP (on a list, from its first page) and BACK pop one
// screen, SELECT refreshes, DOWN moves on to the next screen.
// BACK on a secondary screen, so the pop honours the animations setting; the
// system's own BACK always slides.
static void back_click_handler(ClickRecognizerRef recognizer, void *context) {
  if (s_settings.back_closes) {
    window_stack_pop_all(prv_animations_on());
  } else {
    window_stack_pop(prv_animations_on());
  }
}

// UP, where there is nothing to page up to.
static void prev_click_handler(ClickRecognizerRef recognizer, void *context) {
  window_stack_pop(prv_animations_on());
}

#ifndef PBL_ROUND
static void details_click_config_provider(void *context) {
  window_single_click_subscribe(BUTTON_ID_SELECT, select_click_handler);
  window_single_click_subscribe(BUTTON_ID_BACK, back_click_handler);
  window_single_click_subscribe(BUTTON_ID_UP, prev_click_handler);
  window_single_click_subscribe(BUTTON_ID_DOWN, next_click_handler);
}

static void details_window_load(Window *window) {
  s_details_layer = window_get_root_layer(window);
  layer_set_update_proc(s_details_layer, details_update_proc);
}

static void details_window_unload(Window *window) {
  s_details_layer = NULL;
}
#endif

// Pages up; at the top of the list, goes back to the previous screen, which is
// still on the page it was left on.
static void list_up_handler(ClickRecognizerRef recognizer, void *context) {
  const int kind = prv_top_list();
  if (kind >= 0 && prv_list_scroll((ListKind)kind, -1)) return;
  prev_click_handler(recognizer, context);
}

// Pages down; at the end of the list, moves on to the next screen.
static void list_down_handler(ClickRecognizerRef recognizer, void *context) {
  const int kind = prv_top_list();
  if (kind >= 0 && prv_list_scroll((ListKind)kind, 1)) return;
  prv_show_next();
}

static void list_click_config_provider(void *context) {
  window_single_click_subscribe(BUTTON_ID_SELECT, select_click_handler);
  window_single_click_subscribe(BUTTON_ID_BACK, back_click_handler);
  window_single_click_subscribe(BUTTON_ID_UP, list_up_handler);
  window_single_click_subscribe(BUTTON_ID_DOWN, list_down_handler);
}

// Each list window carries its ListKind as user data.
static void list_window_load(Window *window) {
  const ListKind kind = (ListKind)(uintptr_t)window_get_user_data(window);
  s_list_page[kind] = 0;
  tween_stop(TW_SCROLL);
  s_list_layer[kind] = window_get_root_layer(window);
  tween_start(TW_LIST, 450, AnimationCurveEaseOut, 1);
  static const LayerUpdateProc PROCS[LIST_KINDS] = {
    bolus_list_update_proc, carb_list_update_proc, readings_list_update_proc,
  };
  layer_set_update_proc(s_list_layer[kind], PROCS[kind]);
}

static void list_window_unload(Window *window) {
  s_list_layer[(ListKind)(uintptr_t)window_get_user_data(window)] = NULL;
}

static void window_load(Window *window) {
  s_root_layer = window_get_root_layer(window);
  layer_set_update_proc(s_root_layer, root_update_proc);
}

static void window_unload(Window *window) {
}

static void init(void) {
  prv_load_settings();

  s_snap.has_data = false;
  // Fallbacks so colouring is defined even if a message omits them: 9.0 and 5.0
  // mmol/L. Must match DEFAULT_HIGH_MGDL / DEFAULT_LOW_MGDL in model.js.
  s_snap.high_mgdl = 162;
  s_snap.low_mgdl = 90;
  s_snap.cob_g = -1;
  s_snap.basal_x100 = -1;
  s_snap.pump_battery = -1;
  s_snap.reservoir_x10 = -1;
  s_snap.history_step_min = 5;

  // Anything cached from the last run goes up before the first frame, so the
  // waiting screen only ever appears when there genuinely is nothing to show.
  prv_load_snapshot();

  s_window = window_create();
  window_set_background_color(s_window, GColorBlack);
  window_set_click_config_provider(s_window, click_config_provider);
  window_set_window_handlers(s_window, (WindowHandlers) {
    .load = window_load,
    .unload = window_unload,
  });
  window_stack_push(s_window, prv_animations_on());

#ifndef PBL_ROUND
  s_details_window = window_create();
  window_set_background_color(s_details_window, GColorBlack);
  window_set_click_config_provider(s_details_window, details_click_config_provider);
  window_set_window_handlers(s_details_window, (WindowHandlers) {
    .load = details_window_load,
    .unload = details_window_unload,
  });
#endif

  for (int i = 0; i < LIST_KINDS; i++) {
    s_list_window[i] = window_create();
    window_set_user_data(s_list_window[i], (void *)(uintptr_t)i);
    window_set_background_color(s_list_window[i], GColorBlack);
    window_set_click_config_provider(s_list_window[i], list_click_config_provider);
    window_set_window_handlers(s_list_window[i], (WindowHandlers) {
      .load = list_window_load,
      .unload = list_window_unload,
    });
  }

  touch_service_subscribe(touch_handler, NULL);

  // Callbacks must be registered before the buffers are opened. The inbox has
  // to hold the full snapshot including five bucket arrays, the profile string
  // and the details-screen fields, which runs to roughly 550 bytes.
  app_message_register_inbox_received(inbox_received_callback);
  app_message_register_inbox_dropped(inbox_dropped_callback);
  app_message_register_outbox_failed(outbox_failed_callback);
  app_message_register_outbox_sent(outbox_sent_callback);
  app_message_open(1024, 64);

  // The JS fetches on its own "ready" event, so this is a backstop - but keep
  // asking until data or a status arrives, because every way this first
  // request can fail is silent.
  if (prv_restarted_for_pull()) {
    prv_manual_refresh();
  } else {
    prv_start_refresh();
  }

  connection_service_subscribe((ConnectionHandlers) {
    .pebble_app_connection_handler = connection_handler,
  });

  tick_timer_service_subscribe(MINUTE_UNIT, tick_handler);

#ifdef PBLNS_DEMO
  demo_apply(s_demo_index);
#endif
  prv_schedule_age_redraw();

  // Whatever is on screen at open - restored from flash, or the demo -
  // wipes in; with nothing yet, the waiting dots run for half a minute.
  if (s_snap.has_data) {
    tween_start(TW_REVEAL, 600, AnimationCurveEaseOut, 1);
  } else {
    tween_start(TW_WAIT, WAIT_DOTS_MS, AnimationCurveLinear, 1);
  }
}

static void deinit(void) {
  animation_unschedule_all();
  // Catches whatever moved since the last write - IOB, the loop age, the pump
  // fields, a bolus recorded late - none of which change bg_epoch and so none
  // of which trigger the write in the inbox handler.
  prv_save_snapshot();
  connection_service_unsubscribe();
  tick_timer_service_unsubscribe();
  touch_service_unsubscribe();
  prv_cancel_refresh();
  prv_outbox_timer_stop();
  if (s_hint_timer) app_timer_cancel(s_hint_timer);
  if (s_pull_timer) app_timer_cancel(s_pull_timer);
  if (s_age_timer) {
    app_timer_cancel(s_age_timer);
  }
  for (int i = 0; i < LIST_KINDS; i++) window_destroy(s_list_window[i]);
  if (s_details_window) window_destroy(s_details_window);
  window_destroy(s_window);
  ui_fonts_unload();
}

int main(void) {
  init();
  app_event_loop();
  deinit();
}
