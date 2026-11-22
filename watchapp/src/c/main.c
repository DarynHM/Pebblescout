// PebblAPS - AndroidAPS status display for Pebble Time 2 (emery, 200x228).
//
// All data arrives over AppMessage from the Android companion app, which in
// turn receives it from AndroidAPS. Everything on the wire is mg/dL; the
// conversion to mmol/L happens here so the wire format never depends on a
// display preference.

#include <pebble.h>

// Anything older than this is not presented as a current reading.
#define STALE_AFTER_SECONDS (15 * 60)

// Age lines are recomputed on this cadence so "n min ago" stays honest without
// waiting for the next message.
#define AGE_REFRESH_MS 20000

#define MGDL_PER_MMOL 18

// Must match PebbleProtocol.HISTORY_BUCKETS / FUTURE_BUCKETS on the phone.
#define HISTORY_MAX 32
#define FUTURE_MAX 16

// AAPS considers a loop stale past this; mirrors the AAPS watchface convention.
#define LOOP_WARN_MINUTES 14

// Height of the insulin strip under the plot, when there is IOB to draw.
#define INSULIN_BAND_H 22

// Must match PebbleProtocol.IOB_BYTE_OFFSET. One byte per bucket as with
// glucose, but glucose can reserve 0 for "no data" because 0 mg/dL is
// impossible, whereas 0 U of IOB is an ordinary reading and IOB goes negative
// after a zero temp. Hence the shift: tenths of a unit = value - offset.
#define IOB_BYTE_OFFSET 51

static Window *s_window;
static Layer *s_root_layer;
static AppTimer *s_age_timer;
static AppTimer *s_refresh_timer;

typedef struct {
  bool has_data;
  int bg_mgdl;
  int trend;       // 0 none, 1 TripleDown .. 5 Flat .. 9 TripleUp
  int delta_mgdl;
  int32_t bg_epoch;  // unix seconds of the reading
  bool mmol;
  int high_mgdl;
  int low_mgdl;

  int iob_x100;
  int cob_g;        // -1 when AAPS reports COB unavailable
  int basal_x100;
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

  // AAPS predBGs, same encoding as history but running forward from now.
  uint8_t pred_iob[FUTURE_MAX];
  int pred_iob_len;
  uint8_t pred_uam[FUTURE_MAX];
  int pred_uam_len;
} Snapshot;

static Snapshot s_snap;

// ---------------------------------------------------------------------------
// Settings (Clay)
// ---------------------------------------------------------------------------

#define SETTINGS_KEY 1

typedef enum {
  UNITS_FOLLOW_AAPS = 0,
  UNITS_MGDL = 1,
  UNITS_MMOL = 2,
} UnitsSetting;

typedef struct {
  bool show_graph;
  uint8_t units;        // UnitsSetting
  GColor colour_low;
  GColor colour_in_range;
  GColor colour_high;
  // Appended, not inserted: prv_load_settings relies on a shorter stored blob
  // leaving any newer field at its default.
  bool show_insulin;
} Settings;

static Settings s_settings;

// Must match the defaultValue entries in src/pkjs/config.js, otherwise the
// config page shows different values from the ones actually in use before the
// user has saved anything.
static void prv_default_settings(void) {
  s_settings.show_graph = true;
  s_settings.units = UNITS_FOLLOW_AAPS;
  s_settings.colour_low = GColorRed;
  s_settings.colour_in_range = GColorGreen;
  s_settings.colour_high = GColorYellow;
  s_settings.show_insulin = true;
}

static void prv_load_settings(void) {
  prv_default_settings();
  // Partial reads leave the defaults in place for anything the stored struct
  // did not cover, which is what makes adding a setting later non-breaking.
  persist_read_data(SETTINGS_KEY, &s_settings, sizeof(s_settings));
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
#ifdef PBLAPS_DEMO
#define SNAPSHOT_PERSIST_ENABLED false
#else
#define SNAPSHOT_PERSIST_ENABLED true
#endif

#define SNAPSHOT_KEY 2
// Bump on any change to Snapshot's layout: this is what invalidates a blob
// written by an older build. 2 added iob_history.
#define SNAPSHOT_FORMAT 2

typedef struct {
  uint16_t format;
  int32_t saved_at;  // time(NULL) at write; anchors the history buckets
  Snapshot snap;
} StoredSnapshot;

// One persist value is capped at PERSIST_DATA_MAX_LENGTH. Snapshot has grown
// before and will again, so fail the build rather than the write.
typedef char snapshot_fits_in_persist[
    (sizeof(StoredSnapshot) <= PERSIST_DATA_MAX_LENGTH) ? 1 : -1];

// Kept off the stack: this is a couple of hundred bytes and the app stack is
// not somewhere to spend that.
static StoredSnapshot s_stored;

// bg_epoch of the blob currently on flash. AAPS broadcasts three times per CGM
// sample, so gating on this turns three writes into one.
static int32_t s_saved_epoch;

// Whether what is on screen came off flash rather than from the phone. Only
// affects the age marker, and clears the moment a live message lands.
static bool s_from_cache;

static void prv_save_snapshot(void) {
  if (!SNAPSHOT_PERSIST_ENABLED) return;
  if (!s_snap.has_data) return;
  s_stored.format = SNAPSHOT_FORMAT;
  s_stored.saved_at = (int32_t)time(NULL);
  s_stored.snap = s_snap;
  persist_write_data(SNAPSHOT_KEY, &s_stored, sizeof(s_stored));
  s_saved_epoch = s_snap.bg_epoch;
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

static void prv_load_snapshot(void) {
  if (!SNAPSHOT_PERSIST_ENABLED) return;
  int read = persist_read_data(SNAPSHOT_KEY, &s_stored, sizeof(s_stored));
  if (read != (int)sizeof(s_stored)) return;
  if (s_stored.format != SNAPSHOT_FORMAT) return;
  if (!s_stored.snap.has_data) return;

  s_snap = s_stored.snap;
  s_saved_epoch = s_snap.bg_epoch;
  s_from_cache = true;

  const int step_min = s_snap.history_step_min > 0 ? s_snap.history_step_min : 5;
  int elapsed = (int)(time(NULL) - (time_t)s_stored.saved_at) / (step_min * 60);
  // A clock that moved backwards must not scroll the graph the wrong way.
  if (elapsed < 0) elapsed = 0;
  prv_age_buckets(s_snap.history, s_snap.history_len, elapsed);
  prv_age_buckets(s_snap.iob_history, s_snap.iob_history_len, elapsed);

  // A restored forecast is stale by definition, and the rule the inbox applies
  // on every message - a forecast must never linger looking current - applies
  // here too. Dropping beats shifting a curve the next message replaces
  // wholesale anyway.
  s_snap.pred_iob_len = 0;
  s_snap.pred_uam_len = 0;

  APP_LOG(APP_LOG_LEVEL_INFO, "restored bg=%d age=%ds buckets_dropped=%d",
          s_snap.bg_mgdl, (int)(time(NULL) - (time_t)s_snap.bg_epoch), elapsed);
}

// Whether to render in mmol/L, honouring an explicit override over AAPS.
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

// Renders a hundredths-scaled integer as a decimal with two places.
static void format_x100(char *buf, size_t len, int value_x100, const char *suffix) {
  snprintf(buf, len, "%d.%02d%s", value_x100 / 100, value_x100 % 100, suffix);
}

static void format_minutes(char *buf, size_t len, int seconds) {
  if (seconds < 0) {
    snprintf(buf, len, "now");
  } else if (seconds < 60) {
    snprintf(buf, len, "now");
  } else if (seconds < 3600) {
    snprintf(buf, len, "%dm", seconds / 60);
  } else {
    snprintf(buf, len, "%dh", seconds / 3600);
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

// ---------------------------------------------------------------------------
// Graph
// ---------------------------------------------------------------------------

// Plots history as discrete dots with the in-range band marked by a yellow high
// line and a red low line, then AAPS's own predicted curves to the right of a
// "now" divider. Dots rather than a polyline because gaps in CGM data are
// common and a line would invent readings across them.
static void draw_graph(GContext *ctx, GRect box) {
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
  for (int i = 0; i < s_snap.pred_iob_len; i++) {
    if (s_snap.pred_iob[i] == 0) continue;
    int value = s_snap.pred_iob[i] * 2;
    if (value < min_mgdl) min_mgdl = value;
    if (value > max_mgdl) max_mgdl = value;
  }
  for (int i = 0; i < s_snap.pred_uam_len; i++) {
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

  if (s_snap.history_len <= 0 && s_snap.pred_iob_len <= 0 && s_snap.pred_uam_len <= 0) {
    draw_text(ctx, "collecting history...",
              fonts_get_system_font(FONT_KEY_GOTHIC_14),
              GRect(box.origin.x, box.origin.y + box.size.h / 2 - 10, box.size.w, 18),
              GColorDarkGray, GTextAlignmentCenter);
    return;
  }

  // The x axis covers history then forecast, so both share one time scale and a
  // predicted dip lines up with the readings that led to it.
  int future_len = s_snap.pred_iob_len > s_snap.pred_uam_len
                   ? s_snap.pred_iob_len : s_snap.pred_uam_len;
  int total_slots = s_snap.history_len + future_len;
  if (total_slots < 2) total_slots = 2;

  const int usable_w = box.size.w - 6;
  #define GRAPH_X(i) (box.origin.x + 3 + ((i) * usable_w) / (total_slots - 1))

  for (int i = 0; i < s_snap.history_len; i++) {
    if (s_snap.history[i] == 0) continue;  // gap, draw nothing
    int value = s_snap.history[i] * 2;
    graphics_context_set_fill_color(ctx, colour_for_bg(value));
    graphics_fill_circle(ctx, GPoint(GRAPH_X(i), GRAPH_Y(value)), 2);
  }

  if (future_len > 0) {
    // Divider so a forecast is never mistaken for a reading that happened.
    int divider_x = GRAPH_X(s_snap.history_len) - 2;
    graphics_context_set_stroke_color(ctx, GColorDarkGray);
    graphics_draw_line(ctx, GPoint(divider_x, plot_top),
                       GPoint(divider_x, plot_top + plot_height));

    // Predictions are drawn smaller and unfilled-looking so they read as
    // forecast rather than data, and the two curves are colour-separated.
    for (int i = 0; i < s_snap.pred_iob_len; i++) {
      if (s_snap.pred_iob[i] == 0) continue;
      int value = s_snap.pred_iob[i] * 2;
      graphics_context_set_fill_color(ctx, GColorPictonBlue);
      graphics_fill_circle(ctx, GPoint(GRAPH_X(s_snap.history_len + i), GRAPH_Y(value)), 1);
    }
    for (int i = 0; i < s_snap.pred_uam_len; i++) {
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

static void draw_waiting(GContext *ctx, GRect bounds) {
  draw_text(ctx, "PebblAPS", fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD),
            GRect(0, bounds.size.h / 2 - 40, bounds.size.w, 32),
            GColorLightGray, GTextAlignmentCenter);
  draw_text(ctx, "Waiting for AAPS...", fonts_get_system_font(FONT_KEY_GOTHIC_18),
            GRect(0, bounds.size.h / 2, bounds.size.w, 24),
            GColorLightGray, GTextAlignmentCenter);
}

static void root_update_proc(Layer *layer, GContext *ctx) {
  GRect bounds = layer_get_bounds(layer);

  graphics_context_set_fill_color(ctx, GColorBlack);
  graphics_fill_rect(ctx, bounds, 0, GCornerNone);

  if (!s_snap.has_data) {
    draw_waiting(ctx, bounds);
    return;
  }

  const int w = bounds.size.w;
  const bool big = !s_settings.show_graph;
  const bool mmol = prv_use_mmol();
  int age_seconds = (int)(time(NULL) - (time_t)s_snap.bg_epoch);
  bool stale = age_seconds > STALE_AFTER_SECONDS;

  GFont f14 = fonts_get_system_font(FONT_KEY_GOTHIC_14);
  GFont f18 = fonts_get_system_font(FONT_KEY_GOTHIC_18);
  GFont f18b = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);
  // With the graph hidden there is room for a much larger readout. LECO_60 is
  // the only system font above 42px that renders a decimal point - the obvious
  // alternative, ROBOTO_BOLD_SUBSET_49, is digit-only and would silently show
  // 6.2 mmol/L as "62".
  GFont detail_font = big ? fonts_get_system_font(FONT_KEY_GOTHIC_24) : f18;
  GFont detail_font_bold = big ? fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD) : f18b;
  const int detail_h = big ? 28 : 22;

  // --- Row 1: glucose, trend arrow, delta, age -----------------------------
  // A stale reading is greyed out wholesale. Showing an old number in its
  // normal in-range green would read as current, which is worse than nothing.
  GColor value_colour = stale ? GColorLightGray : colour_for_bg(s_snap.bg_mgdl);

  static char value_buf[12];
  format_value(value_buf, sizeof(value_buf), s_snap.bg_mgdl, mmol);

  GFont value_font = big
      ? fonts_get_system_font(FONT_KEY_LECO_60_BOLD_NUMBERS_AM_PM)
      : fonts_get_system_font(FONT_KEY_BITHAM_42_BOLD);
  const int value_y = big ? 4 : 0;
  const int value_h = big ? 68 : 50;
  GSize value_size = graphics_text_layout_get_content_size(
      value_buf, value_font, GRect(0, 0, w, value_h + 4),
      GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft);

  draw_text(ctx, value_buf, value_font, GRect(4, value_y, value_size.w + 6, value_h),
            value_colour, GTextAlignmentLeft);

  const int arrow_centre_x = 4 + value_size.w + (big ? 28 : 20);
  draw_trend_arrow(ctx, GPoint(arrow_centre_x, big ? 40 : 24), s_snap.trend, value_colour);

  static char age_buf[12];
  format_minutes(age_buf, sizeof(age_buf), age_seconds);
  const char *age_text = stale ? "STALE" : age_buf;
  GColor age_colour = stale ? GColorRed : GColorLightGray;

  // Restored from flash and the phone has not answered yet. Marked with a
  // trailing dot, the same convention row 3 uses for a suggested-only loop, so
  // "old because the link is down" reads differently from "old because it is
  // old". Cleared by the first live message.
  static char age_cached_buf[16];
  if (s_from_cache) {
    snprintf(age_cached_buf, sizeof(age_cached_buf), "%s .", age_text);
    age_text = age_cached_buf;
  }

  static char delta_buf[12];
  format_delta(delta_buf, sizeof(delta_buf), s_snap.delta_mgdl, mmol);
  // Deliberately not the BG colour: the delta must never read as a second
  // glucose value.
  GColor delta_colour = stale ? GColorDarkGray : GColorWhite;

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

  GFont age_fonts[2] = { big ? detail_font_bold : f18b, f14 };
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
              GRect(w - age_w - 6, big ? 14 : 6, age_w + 2, detail_h),
              age_colour, GTextAlignmentRight);
    // Centred against the value so the two read as one line.
    const int delta_x = arrow_right + 4;
    draw_text(ctx, delta_buf, delta_fonts[delta_pick],
              GRect(delta_x, value_y + (value_h - delta_font_h[delta_pick]) / 2,
                    w - age_w - 10 - delta_x, delta_font_h[delta_pick] + 4),
              delta_colour, GTextAlignmentLeft);
  } else {
    // Nothing fits inline - a wide mmol/L reading in the large layout, say.
    // Fall back to the stacked right-hand column, which always fits, rather
    // than clipping either value.
    draw_text(ctx, age_text, age_fonts[0], GRect(w - 66, big ? 14 : 6, 62, detail_h),
              age_colour, GTextAlignmentRight);
    draw_text(ctx, delta_buf, detail_font_bold, GRect(w - 66, big ? 42 : 26, 62, detail_h),
              delta_colour, GTextAlignmentRight);
  }

  // --- Row 2: IOB / COB / basal --------------------------------------------
  const int row2_y = big ? 84 : 50;
  static char iob_buf[16];
  format_x100(iob_buf, sizeof(iob_buf), s_snap.iob_x100, "U");
  draw_text(ctx, iob_buf, detail_font, GRect(4, row2_y, big ? 84 : 68, detail_h),
            GColorWhite, GTextAlignmentLeft);

  static char cob_buf[16];
  if (s_snap.cob_g < 0) {
    snprintf(cob_buf, sizeof(cob_buf), "--g");
  } else {
    snprintf(cob_buf, sizeof(cob_buf), "%dg", s_snap.cob_g);
  }
  draw_text(ctx, cob_buf, detail_font, GRect(big ? 88 : 72, row2_y, 56, detail_h),
            GColorWhite, GTextAlignmentCenter);

  static char basal_buf[20];
  format_x100(basal_buf, sizeof(basal_buf), s_snap.basal_x100, "U/h");
  // A running temp basal is highlighted: it is the thing most worth noticing
  // at a glance, since it means the loop is actively intervening.
  draw_text(ctx, basal_buf, s_snap.tbr_active ? detail_font_bold : detail_font,
            GRect(w - (big ? 104 : 84), row2_y + (big ? 32 : 0), big ? 100 : 80, detail_h),
            s_snap.tbr_active ? GColorCyan : GColorWhite, GTextAlignmentRight);

  // --- Row 3: loop age, profile --------------------------------------------
  const int row3_y = big ? 148 : 72;
  static char loop_buf[24];
  GColor loop_colour = GColorDarkGray;
  if (s_snap.loop_epoch > 0) {
    int loop_age = (int)(time(NULL) - (time_t)s_snap.loop_epoch);
    static char loop_age_buf[12];
    format_minutes(loop_age_buf, sizeof(loop_age_buf), loop_age);
    // Always "Loop", so the row states what it is the age of. A run that only
    // produced a suggestion and changed nothing on the pump is marked with a
    // trailing dot and a dimmer green, rather than a separate word ("Sugg")
    // that means nothing without the AAPS source in front of you.
    bool enacted = s_snap.loop_state == 2;
    snprintf(loop_buf, sizeof(loop_buf), "Loop %s%s", loop_age_buf, enacted ? "" : " .");
    if (loop_age > LOOP_WARN_MINUTES * 60) {
      loop_colour = GColorRed;
    } else {
      loop_colour = enacted ? GColorGreen : GColorIslamicGreen;
    }
  } else {
    snprintf(loop_buf, sizeof(loop_buf), "No loop data");
  }
  draw_text(ctx, loop_buf, detail_font, GRect(4, row3_y, big ? 120 : 96, detail_h),
            loop_colour, GTextAlignmentLeft);

  if (s_snap.profile_text[0] != '\0') {
    draw_text(ctx, s_snap.profile_text, big ? f18 : f18,
              GRect(w - 116, row3_y + (big ? 4 : 0), 112, 22),
              s_snap.temp_profile ? GColorVividCerulean : GColorLightGray,
              GTextAlignmentRight);
  }

  // --- Graph ----------------------------------------------------------------
  if (s_settings.show_graph) {
    const int graph_top = 96;
    const int graph_height = bounds.size.h - graph_top - 24;
    draw_graph(ctx, GRect(0, graph_top, w, graph_height));
  }

  // --- Footer: pump ---------------------------------------------------------
  // Each field is drawn separately and labelled. The previous single
  // concatenated line read "14.3U  pump 87%  ph 60%", which said nothing about
  // which number was which, or that the percentages were batteries at all.
  const int footer_y = bounds.size.h - 22;
  graphics_context_set_stroke_color(ctx, GColorDarkGray);
  graphics_draw_line(ctx, GPoint(0, footer_y), GPoint(w, footer_y));

  if (s_snap.reservoir_x10 >= 0) {
    static char res_buf[24];
    snprintf(res_buf, sizeof(res_buf), "Reservoir %d.%dU",
             s_snap.reservoir_x10 / 10, s_snap.reservoir_x10 % 10);
    draw_text(ctx, res_buf, f14, GRect(4, footer_y + 2, 108, 18),
              GColorLightGray, GTextAlignmentLeft);
  }

  if (s_snap.pump_battery >= 0) {
    static char bat_buf[24];
    snprintf(bat_buf, sizeof(bat_buf), "Pump bat %d%%", s_snap.pump_battery);
    draw_text(ctx, bat_buf, f14, GRect(w - 96, footer_y + 2, 92, 18),
              GColorLightGray, GTextAlignmentRight);
  }
}

// ---------------------------------------------------------------------------
// Age refresh
// ---------------------------------------------------------------------------

static void age_timer_callback(void *data) {
  layer_mark_dirty(s_root_layer);
  s_age_timer = app_timer_register(AGE_REFRESH_MS, age_timer_callback, NULL);
}

// ---------------------------------------------------------------------------
// AppMessage
// ---------------------------------------------------------------------------

static void request_update(void) {
  DictionaryIterator *iter;
  AppMessageResult result = app_message_outbox_begin(&iter);
  if (result != APP_MSG_OK) {
    APP_LOG(APP_LOG_LEVEL_ERROR, "outbox_begin failed: %d", (int)result);
    return;
  }

  dict_write_uint8(iter, MESSAGE_KEY_REQUEST, 1);
  result = app_message_outbox_send();
  if (result != APP_MSG_OK) {
    APP_LOG(APP_LOG_LEVEL_ERROR, "outbox_send failed: %d", (int)result);
  }
}

// One request at open is not enough. The first send goes out from init(),
// before the event loop runs and usually before the phone has finished binding
// the companion, and every way it can fail is silent - so the ask is repeated
// on a backoff until an answer actually arrives.
static const uint16_t REFRESH_BACKOFF_MS[] = { 1500, 4000, 10000, 25000 };
#define REFRESH_ATTEMPTS \
    ((int)(sizeof(REFRESH_BACKOFF_MS) / sizeof(REFRESH_BACKOFF_MS[0])))

static int s_refresh_attempt;

static void refresh_timer_callback(void *data);

static void prv_cancel_refresh(void) {
  if (s_refresh_timer) {
    app_timer_cancel(s_refresh_timer);
    s_refresh_timer = NULL;
  }
}

// Arms the next attempt, or stops once the backoff is exhausted. Giving up is
// deliberate: past ~40s the phone is not coming, and retrying forever would
// keep waking the radio for a screen the user has probably already left.
static void prv_arm_refresh(void) {
  if (s_refresh_attempt >= REFRESH_ATTEMPTS) return;
  prv_cancel_refresh();
  s_refresh_timer = app_timer_register(REFRESH_BACKOFF_MS[s_refresh_attempt],
                                       refresh_timer_callback, NULL);
  s_refresh_attempt++;
}

// Starts a fresh round: ask now, then keep asking until an answer lands.
static void prv_start_refresh(void) {
  s_refresh_attempt = 0;
  request_update();
  prv_arm_refresh();
}

static void refresh_timer_callback(void *data) {
  s_refresh_timer = NULL;
  request_update();
  prv_arm_refresh();
}

static void connection_handler(bool connected) {
  if (!connected) return;
  // Back in range: ask again rather than sitting on whatever was cached until
  // AAPS next broadcasts.
  APP_LOG(APP_LOG_LEVEL_INFO, "phone connected, re-requesting");
  prv_start_refresh();
}

// A Tuple's storage is only as wide as the value that was written, so reading
// value->int32 from a one-byte tuple runs off the end of it and into the next
// tuple's header. The companion sends several fields as UInt8, so the width has
// to be honoured rather than assumed.
static int32_t tuple_to_int32(const Tuple *tuple) {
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
// the data messages the Android companion sends, so they have to be handled
// before the BG_MGDL check below rejects the message as dataless.
static bool handle_settings_message(DictionaryIterator *iter) {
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
  if ((t = dict_find(iter, MESSAGE_KEY_CFG_UNITS))) {
    int32_t units = tuple_to_int32(t);
    if (units >= UNITS_FOLLOW_AAPS && units <= UNITS_MMOL) {
      s_settings.units = (uint8_t)units;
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
    prv_save_settings();
    APP_LOG(APP_LOG_LEVEL_INFO, "settings updated: graph=%d units=%d",
            (int)s_settings.show_graph, (int)s_settings.units);
    layer_mark_dirty(s_root_layer);
  }
  return changed;
}

static void inbox_received_callback(DictionaryIterator *iter, void *context) {
  bool was_settings = handle_settings_message(iter);

  Tuple *bg = dict_find(iter, MESSAGE_KEY_BG_MGDL);
  if (!bg) {
    if (!was_settings) {
      APP_LOG(APP_LOG_LEVEL_INFO, "message without BG_MGDL, ignoring");
    }
    return;
  }

  s_snap.bg_mgdl = (int)tuple_to_int32(bg);
  s_snap.has_data = true;
  // Live data supersedes anything restored from flash, and the ask is answered.
  s_from_cache = false;
  prv_cancel_refresh();

  Tuple *t;
  if ((t = dict_find(iter, MESSAGE_KEY_TREND))) s_snap.trend = (int)tuple_to_int32(t);
  if ((t = dict_find(iter, MESSAGE_KEY_DELTA_MGDL))) s_snap.delta_mgdl = (int)tuple_to_int32(t);
  if ((t = dict_find(iter, MESSAGE_KEY_BG_EPOCH))) s_snap.bg_epoch = tuple_to_int32(t);
  if ((t = dict_find(iter, MESSAGE_KEY_UNITS_MMOL))) s_snap.mmol = tuple_to_int32(t) != 0;
  if ((t = dict_find(iter, MESSAGE_KEY_HIGH_MGDL))) s_snap.high_mgdl = (int)tuple_to_int32(t);
  if ((t = dict_find(iter, MESSAGE_KEY_LOW_MGDL))) s_snap.low_mgdl = (int)tuple_to_int32(t);

  if ((t = dict_find(iter, MESSAGE_KEY_IOB_X100))) s_snap.iob_x100 = (int)tuple_to_int32(t);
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

  if ((t = dict_find(iter, MESSAGE_KEY_BG_HISTORY)) && t->type == TUPLE_BYTE_ARRAY) {
    int len = t->length;
    if (len > HISTORY_MAX) len = HISTORY_MAX;
    memcpy(s_snap.history, t->value->data, len);
    s_snap.history_len = len;
  }
  if ((t = dict_find(iter, MESSAGE_KEY_HISTORY_STEP_MIN))) {
    s_snap.history_step_min = (int)tuple_to_int32(t);
  }
  // Overwritten only when present, like BG history rather than like the
  // predictions below: the phone sends it alongside BG history or not at all,
  // and the step key above covers both.
  if ((t = dict_find(iter, MESSAGE_KEY_IOB_HISTORY)) && t->type == TUPLE_BYTE_ARRAY) {
    int len = t->length;
    if (len > HISTORY_MAX) len = HISTORY_MAX;
    memcpy(s_snap.iob_history, t->value->data, len);
    s_snap.iob_history_len = len;
  }

  // Predictions are cleared each message: a loop run that produced no forecast
  // must not leave the previous one on screen looking current.
  s_snap.pred_iob_len = 0;
  s_snap.pred_uam_len = 0;
  if ((t = dict_find(iter, MESSAGE_KEY_PRED_IOB)) && t->type == TUPLE_BYTE_ARRAY) {
    int len = t->length;
    if (len > FUTURE_MAX) len = FUTURE_MAX;
    memcpy(s_snap.pred_iob, t->value->data, len);
    s_snap.pred_iob_len = len;
  }
  if ((t = dict_find(iter, MESSAGE_KEY_PRED_UAM)) && t->type == TUPLE_BYTE_ARRAY) {
    int len = t->length;
    if (len > FUTURE_MAX) len = FUTURE_MAX;
    memcpy(s_snap.pred_uam, t->value->data, len);
    s_snap.pred_uam_len = len;
  }

  APP_LOG(APP_LOG_LEVEL_INFO, "bg=%d trend=%d iob=%d cob=%d hist=%d",
          s_snap.bg_mgdl, s_snap.trend, s_snap.iob_x100, s_snap.cob_g, s_snap.history_len);

  // Only when the reading itself moved on: the other two broadcasts per sample
  // carry the same bg_epoch, and deinit() catches whatever changed in between.
  if (s_snap.bg_epoch != s_saved_epoch) {
    prv_save_snapshot();
  }

  layer_mark_dirty(s_root_layer);
}

static void inbox_dropped_callback(AppMessageResult reason, void *context) {
  APP_LOG(APP_LOG_LEVEL_ERROR, "inbox dropped: %d", (int)reason);
}

static void outbox_failed_callback(DictionaryIterator *iter, AppMessageResult reason,
                                   void *context) {
  APP_LOG(APP_LOG_LEVEL_ERROR, "outbox failed: %d", (int)reason);
  // Nearly always "the phone link was not up yet", so try again instead of
  // leaving the app waiting on the next AAPS broadcast.
  prv_arm_refresh();
}

static void outbox_sent_callback(DictionaryIterator *iter, void *context) {
  APP_LOG(APP_LOG_LEVEL_DEBUG, "outbox sent");
}

// ---------------------------------------------------------------------------
// Demo data (emulator only, compiled out of release builds)
// ---------------------------------------------------------------------------

#ifdef PBLAPS_DEMO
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

static void demo_apply(int index) {
  s_snap.has_data = true;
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

  switch (index % 6) {
    case 0:  // in range, flat
      s_snap.bg_mgdl = 112; s_snap.trend = 5; s_snap.delta_mgdl = -2;
      break;
    case 1:  // low, falling fast
      s_snap.bg_mgdl = 58; s_snap.trend = 2; s_snap.delta_mgdl = -14;
      break;
    case 2:  // high, rising
      s_snap.bg_mgdl = 243; s_snap.trend = 8; s_snap.delta_mgdl = 17;
      break;
    case 3:  // stale, loop overdue
      s_snap.bg_mgdl = 137; s_snap.trend = 6; s_snap.delta_mgdl = 4;
      s_snap.bg_epoch = (int32_t)time(NULL) - (42 * 60);
      s_snap.loop_epoch = (int32_t)time(NULL) - (35 * 60);
      break;
    case 4:  // mmol/L rendering, unknown trend, no temp basal or COB
      s_snap.bg_mgdl = 112; s_snap.trend = 0; s_snap.delta_mgdl = -2;
      s_snap.mmol = true; s_snap.tbr_active = false; s_snap.cob_g = -1;
      s_snap.temp_profile = false;
      strncpy(s_snap.profile_text, "Default", sizeof(s_snap.profile_text) - 1);
      break;
    case 5:  // no history yet, the state after a fresh install
      s_snap.bg_mgdl = 96; s_snap.trend = 5; s_snap.delta_mgdl = 1;
      break;
  }

  if (index % 6 == 5) {
    // Fresh install: nothing accumulated, and no loop run to forecast from.
    s_snap.history_len = 0;
    s_snap.iob_history_len = 0;
    s_snap.pred_iob_len = 0;
    s_snap.pred_uam_len = 0;
  } else {
    demo_fill_history(s_snap.bg_mgdl);
    if (index % 6 == 3) {
      // Stale reading: the loop is overdue, so there is no current forecast.
      s_snap.pred_iob_len = 0;
      s_snap.pred_uam_len = 0;
    } else {
      demo_fill_predictions(s_snap.bg_mgdl);
    }
  }
  layer_mark_dirty(s_root_layer);
}

static void up_click_handler(ClickRecognizerRef recognizer, void *context) {
  demo_apply(++s_demo_index);
}

static void down_click_handler(ClickRecognizerRef recognizer, void *context) {
  s_snap.has_data = false;
  layer_mark_dirty(s_root_layer);
}

// The emulator has no companion app to deliver Clay settings, so expose the
// layout toggle on a button to make both modes screenshottable.
static void demo_toggle_graph(ClickRecognizerRef recognizer, void *context) {
  s_settings.show_graph = !s_settings.show_graph;
  layer_mark_dirty(s_root_layer);
}
#endif  // PBLAPS_DEMO

// ---------------------------------------------------------------------------
// Window / lifecycle
// ---------------------------------------------------------------------------

static void select_click_handler(ClickRecognizerRef recognizer, void *context) {
  // A restart, not a single shot - a manual refresh is exactly when the link is
  // most likely to need more than one attempt.
  prv_start_refresh();
}

static void click_config_provider(void *context) {
  window_single_click_subscribe(BUTTON_ID_SELECT, select_click_handler);
#ifdef PBLAPS_DEMO
  window_single_click_subscribe(BUTTON_ID_UP, up_click_handler);
  window_single_click_subscribe(BUTTON_ID_DOWN, down_click_handler);
  window_long_click_subscribe(BUTTON_ID_SELECT, 500, demo_toggle_graph, NULL);
#endif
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
  // Sensible fallbacks so colouring is defined even if a message omits them.
  s_snap.high_mgdl = 180;
  s_snap.low_mgdl = 72;
  s_snap.cob_g = -1;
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
  window_stack_push(s_window, true);

  // Callbacks must be registered before the buffers are opened. The inbox has
  // to hold the full status dictionary including the history array, which runs
  // to roughly 280 bytes.
  app_message_register_inbox_received(inbox_received_callback);
  app_message_register_inbox_dropped(inbox_dropped_callback);
  app_message_register_outbox_failed(outbox_failed_callback);
  app_message_register_outbox_sent(outbox_sent_callback);
  app_message_open(512, 64);

  // Ask immediately rather than waiting up to five minutes for AAPS to
  // broadcast on its own schedule - and keep asking, because this first send
  // usually predates the phone finishing its bind.
  prv_start_refresh();

  connection_service_subscribe((ConnectionHandlers) {
    .pebble_app_connection_handler = connection_handler,
  });

  s_age_timer = app_timer_register(AGE_REFRESH_MS, age_timer_callback, NULL);

#ifdef PBLAPS_DEMO
  demo_apply(s_demo_index);
#endif
}

static void deinit(void) {
  // Catches whatever moved since the last write - IOB, the loop age, the pump
  // fields - none of which change bg_epoch and so none of which trigger the
  // write in the inbox handler.
  prv_save_snapshot();
  connection_service_unsubscribe();
  prv_cancel_refresh();
  if (s_age_timer) {
    app_timer_cancel(s_age_timer);
  }
  window_destroy(s_window);
}

int main(void) {
  init();
  app_event_loop();
  deinit();
}
