// The main screen on a round display (gabbro, 260x260). Included by main.c, so it
// shares that file's state, formatting and drawing helpers; only the layout is here.
//
// The graph is bent round the rim: time runs clockwise from lower left to lower
// right, and a higher glucose sits further from the centre. The same two hours
// that get 200 px on a rectangle get about 440 px this way, and the middle, where a
// circle has room, is left for the reading. The rows go in the opening at the
// bottom.
//
// The safety rules are the rectangular screen's: gaps stay gaps, a forecast is
// smaller and past a divider, and a stale reading is grey and says STALE.

#pragma once

// The graph's sweep, in degrees clockwise from the top.
#define DIAL_START_DEG (-120)
#define DIAL_SWEEP_DEG 240
#define DIAL_OUTER_R 124    // the highest glucose
#define DIAL_IOB_IN_R 62    // the insulin ring: its inner edge...
#define DIAL_IOB_H 13       // ...and depth
#define DIAL_IOB_GAP 6

typedef struct {
  GPoint c;
  int slots;
  int inner_r;
  int min_mgdl;
  int span;
} Dial;

static int32_t dial_angle(const Dial *d, int slot) {
  // Half a slot of margin at each end, so the end dots are not on the edge.
  return DEG_TO_TRIGANGLE(DIAL_START_DEG) +
         (int32_t)(((2 * slot + 1) * (int32_t)DEG_TO_TRIGANGLE(DIAL_SWEEP_DEG)) / (2 * d->slots));
}

static int dial_radius(const Dial *d, int mgdl) {
  return d->inner_r + ((mgdl - d->min_mgdl) * (DIAL_OUTER_R - d->inner_r)) / d->span;
}

static GRect dial_square(GPoint c, int r) {
  return GRect(c.x - r, c.y - r, 2 * r + 1, 2 * r + 1);
}

static void dial_arc(GContext *ctx, const Dial *d, int r, GColor colour) {
  graphics_context_set_stroke_color(ctx, colour);
  graphics_draw_arc(ctx, dial_square(d->c, r), GOvalScaleModeFitCircle,
                    DEG_TO_TRIGANGLE(DIAL_START_DEG),
                    DEG_TO_TRIGANGLE(DIAL_START_DEG + DIAL_SWEEP_DEG));
}

// A triangle on the ray at `angle`, its tip at radius r, widening outwards when
// h is positive and inwards when it is negative.
static void dial_triangle(GContext *ctx, const Dial *d, int32_t angle, int r, int half_w, int h,
                          GColor colour) {
  const GPoint base = polar(d->c, r + h, angle);
  GPoint points[3] = { polar(d->c, r, angle), polar(base, half_w, angle - TRIG_MAX_ANGLE / 4),
                       polar(base, half_w, angle + TRIG_MAX_ANGLE / 4) };
  GPath path = { .num_points = 3, .points = points };
  graphics_context_set_fill_color(ctx, colour);
  gpath_draw_filled(ctx, &path);
}

static void dial_widen(const uint8_t *buckets, int len, int *lo, int *hi) {
  for (int i = 0; i < len; i++) {
    if (buckets[i] == 0) continue;
    const int v = buckets[i] * 2;
    if (v < *lo) *lo = v;
    if (v > *hi) *hi = v;
  }
}

static void dial_forecast(GContext *ctx, const Dial *d, const uint8_t *buckets, int len,
                          GColor colour) {
  graphics_context_set_fill_color(ctx, colour);
  for (int i = 0; i < len; i++) {
    if (buckets[i] == 0) continue;
    graphics_fill_circle(ctx, polar(d->c, dial_radius(d, buckets[i] * 2),
                                    dial_angle(d, s_snap.history_len + i)), 1);
  }
}

// Insulin on board, as blocks round the inside of the graph, on the same time scale.
static void dial_insulin(GContext *ctx, const Dial *d) {
  int max_x10 = 10;  // never scaled to less than 1.00U, as on the rectangular graph
  int min_x10 = 0;
  for (int i = 0; i < s_snap.iob_history_len; i++) {
    if (s_snap.iob_history[i] == 0) continue;
    const int v = (int)s_snap.iob_history[i] - IOB_BYTE_OFFSET;
    if (v > max_x10) max_x10 = v;
    if (v < min_x10) min_x10 = v;
  }
  const int span = max_x10 - min_x10;
  const int zero_r = DIAL_IOB_IN_R + (-min_x10 * DIAL_IOB_H) / span;
  const int32_t half = DEG_TO_TRIGANGLE(DIAL_SWEEP_DEG) / d->slots / 3;
  graphics_context_set_fill_color(ctx, GColorTiffanyBlue);
  for (int i = 0; i < s_snap.iob_history_len; i++) {
    if (s_snap.iob_history[i] == 0) continue;
    const int v = (int)s_snap.iob_history[i] - IOB_BYTE_OFFSET;
    const int r = DIAL_IOB_IN_R + ((v - min_x10) * DIAL_IOB_H) / span;
    const int outer = r > zero_r ? r : zero_r;
    int depth = r > zero_r ? r - zero_r : zero_r - r;
    if (depth < 1) depth = 1;  // zero IOB still shows, unlike no reading
    const int32_t a = dial_angle(d, i);
    graphics_fill_radial(ctx, dial_square(d->c, outer), GOvalScaleModeFitCircle, depth,
                         a - half, a + half);
  }
}

static void draw_dial(GContext *ctx, GPoint c) {
  const int iob_len = s_settings.show_predictions ? s_snap.pred_iob_len : 0;
  const int uam_len = s_settings.show_predictions ? s_snap.pred_uam_len : 0;
  const int future = iob_len > uam_len ? iob_len : uam_len;

  bool insulin = false;
  for (int i = 0; i < s_snap.iob_history_len; i++) insulin |= s_snap.iob_history[i] != 0;
  insulin = insulin && s_settings.show_insulin;

  Dial d = { .c = c, .slots = s_snap.history_len + future };
  if (d.slots < 2) d.slots = 2;
  d.inner_r = DIAL_IOB_IN_R + (insulin ? DIAL_IOB_H + DIAL_IOB_GAP : 4);

  int lo = s_snap.low_mgdl - 30;
  int hi = s_snap.high_mgdl + 40;
  dial_widen(s_snap.history, s_snap.history_len, &lo, &hi);
  dial_widen(s_snap.pred_iob, iob_len, &lo, &hi);
  dial_widen(s_snap.pred_uam, uam_len, &lo, &hi);
  if (lo < 0) lo = 0;
  d.min_mgdl = lo;
  d.span = hi - lo < 20 ? 20 : hi - lo;

  dial_arc(ctx, &d, dial_radius(&d, s_snap.high_mgdl), GColorYellow);
  dial_arc(ctx, &d, dial_radius(&d, s_snap.low_mgdl), GColorRed);

  if (s_snap.history_len <= 0 && future <= 0) {
    draw_text(ctx, "collecting history...", fonts_get_system_font(FONT_KEY_GOTHIC_14),
              GRect(c.x - 60, 32, 120, 18), GColorLightGray, GTextAlignmentCenter);
    return;
  }

  if (insulin) dial_insulin(ctx, &d);

  if (future > 0) {
    const int32_t a = (dial_angle(&d, s_snap.history_len - 1) + dial_angle(&d, s_snap.history_len)) / 2;
    graphics_context_set_stroke_color(ctx, GColorLightGray);
    graphics_draw_line(ctx, polar(c, DIAL_IOB_IN_R, a), polar(c, DIAL_OUTER_R + 4, a));
    dial_forecast(ctx, &d, s_snap.pred_iob, iob_len, GColorPictonBlue);
    dial_forecast(ctx, &d, s_snap.pred_uam, uam_len, GColorMagenta);
  }

  for (int i = 0; i < s_snap.history_len; i++) {
    if (s_snap.history[i] == 0) continue;  // gap, draw nothing
    const int v = s_snap.history[i] * 2;
    graphics_context_set_fill_color(ctx, colour_for_bg(v));
    graphics_fill_circle(ctx, polar(c, dial_radius(&d, v), dial_angle(&d, i)), 3);
  }

  if (tween_running(TW_PULSE)) {
    for (int i = s_snap.history_len - 1; i >= 0 && i >= s_snap.history_len - 2; i--) {
      if (s_snap.history[i] == 0) continue;
      const int v = s_snap.history[i] * 2;
      graphics_context_set_stroke_color(
          ctx, tween_scaled(TW_PULSE, 100) < 50 ? colour_for_bg(v) : GColorDarkGray);
      graphics_draw_circle(ctx, polar(c, dial_radius(&d, v), dial_angle(&d, i)),
                           4 + tween_scaled(TW_PULSE, 10));
      break;
    }
  }

  if (s_settings.show_boluses) {
    for (int i = 0; i < s_tx.smb_len && i < s_snap.history_len; i++) {
      if (s_tx.smb[i]) dial_triangle(ctx, &d, dial_angle(&d, i), d.inner_r + 5, 3, -6, BOLUS_COLOUR);
    }
    GFont f14 = fonts_get_system_font(FONT_KEY_GOTHIC_14);
    int last = -10;
    for (int i = 0; i < s_tx.bolus_len && i < s_snap.history_len; i++) {
      if (s_tx.bolus[i] == 0) continue;
      // On the reading in this bucket or the nearest beside it, else mid-plot.
      int r = (d.inner_r + DIAL_OUTER_R) / 2;
      for (int k = 0; k <= 2; k++) {
        int pick = -1;
        if (i - k >= 0 && s_snap.history[i - k]) pick = i - k;
        else if (i + k < s_snap.history_len && s_snap.history[i + k]) pick = i + k;
        if (pick >= 0) {
          r = dial_radius(&d, s_snap.history[pick] * 2) + 5;
          break;
        }
      }
      if (r > DIAL_OUTER_R - 5) r = DIAL_OUTER_R - 5;
      const int32_t a = dial_angle(&d, i);
      dial_triangle(ctx, &d, a, r, 4, 7, BOLUS_COLOUR);
      // The amount goes inside the curve, where the rim cannot cut it off, unless the
      // curve is so low that it would land on the insulin.
      if (i - last >= 2) {
        static char amount[8];
        snprintf(amount, sizeof(amount), "%d.%d", s_tx.bolus[i] / 10, s_tx.bolus[i] % 10);
        const GPoint at = polar(c, r - 19 >= d.inner_r ? r - 19 : r + 17, a);
        draw_text(ctx, amount, f14, GRect(at.x - 14, at.y - 10, 28, 16), BOLUS_COLOUR,
                  GTextAlignmentCenter);
        last = i;
      }
    }
  }

  // Wipe-in: sweeps round like a hand.
  if (tween_running(TW_REVEAL)) {
    const int32_t from = DEG_TO_TRIGANGLE(DIAL_START_DEG) +
                         tween_scaled(TW_REVEAL, DEG_TO_TRIGANGLE(DIAL_SWEEP_DEG));
    graphics_context_set_fill_color(ctx, GColorBlack);
    graphics_fill_radial(ctx, dial_square(c, 130), GOvalScaleModeFitCircle, 130 - DIAL_IOB_IN_R,
                         from, DEG_TO_TRIGANGLE(DIAL_START_DEG + DIAL_SWEEP_DEG + 3));
  }
}

// Up to three texts set side by side and centred together, since a round row has
// no edges to align to. The last is shortened if the row would pass max_w, as a long
// profile name can.
typedef struct {
  const char *text;
  GColor colour;
} RoundItem;

static void draw_round_row(GContext *ctx, int cx, int y, int max_w, GFont font,
                           const RoundItem *items, int n) {
  const int gap = 10;
  int w[3], total = 0;
  for (int i = 0; i < n; i++) {
    w[i] = measure_w(items[i].text, font, 200);
    total += w[i] + (i ? gap : 0);
  }
  if (n > 0 && total > max_w) {
    w[n - 1] -= total - max_w;
    total = max_w;
  }
  int x = cx - total / 2;
  for (int i = 0; i < n; i++) {
    draw_text(ctx, items[i].text, font, GRect(x, y, w[i] + 2, 22), items[i].colour,
              GTextAlignmentLeft);
    x += w[i] + gap;
  }
}

static void draw_round_main(GContext *ctx, GRect bounds) {
  const GPoint c = GPoint(bounds.size.w / 2, bounds.size.h / 2);
  const bool mmol = prv_use_mmol();
  const bool big = !s_settings.show_graph;
  const int age_seconds = (int)(time(NULL) - (time_t)s_snap.bg_epoch);
  const bool stale = age_seconds > STALE_AFTER_SECONDS;
  const bool has_status = s_status_text[0] != '\0';
  GFont f14 = fonts_get_system_font(FONT_KEY_GOTHIC_14);
  GFont f18 = fonts_get_system_font(FONT_KEY_GOTHIC_18);
  GFont f18b = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);
  GFont f24b = fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD);

  if (!big) draw_dial(ctx, c);

  // --- The reading ----------------------------------------------------------
  static char value_buf[12], delta_buf[12], mins[12], age_buf[16];
  const GColor value_colour = stale ? GColorLightGray : colour_for_bg(s_snap.bg_mgdl);
  format_value(value_buf, sizeof(value_buf), s_snap.bg_mgdl, mmol);
  if (s_snap.has_delta) {
    format_delta(delta_buf, sizeof(delta_buf), s_snap.delta_mgdl, mmol);
  } else {
    snprintf(delta_buf, sizeof(delta_buf), "--");
  }
  format_minutes(mins, sizeof(mins), age_seconds);
  snprintf(age_buf, sizeof(age_buf), "%s%s", stale ? "STALE" : mins, s_from_cache ? " ." : "");

  if (s_settings.show_time) draw_time_bar_at(ctx, bounds.size.w, big ? 14 : c.y - 58);
  if (big) {
    const GRect area = GRect(c.x - 98, 40, 196, 92);
    const GSize size = big_text_size(value_buf, area.size);
    draw_big_text(ctx, value_buf,
                  GRect(c.x - size.w / 2, area.origin.y + (area.size.h - size.h) / 2,
                        size.w, size.h),
                  value_colour);
  } else {
    draw_text(ctx, value_buf, fonts_get_system_font(FONT_KEY_BITHAM_42_BOLD),
              GRect(c.x - 62, c.y - 46, 124, 50), value_colour, GTextAlignmentCenter);
  }

  // The arrow and the change, centred together under the value.
  const int line_y = big ? c.y + 4 : c.y - 1;
  const int delta_w = measure_w(delta_buf, f24b, 80);
  const int x = c.x - (28 + 6 + delta_w) / 2;
  draw_trend_arrow(ctx, prv_nudged(GPoint(x + 14, line_y + 17)), s_snap.trend, value_colour);
  draw_text(ctx, delta_buf, f24b, GRect(x + 34, line_y, delta_w + 4, 30),
            stale ? GColorDarkGray : GColorWhite, GTextAlignmentLeft);
  draw_text(ctx, age_buf, f18b, GRect(c.x - 40, line_y + 25, 80, 22),
            stale ? GColorRed : GColorLightGray, GTextAlignmentCenter);

  // --- The opening at the bottom ----------------------------------------------
  // The circle narrows downwards, so the longest line is highest.
  int y = c.y + 48;
  if (s_settings.show_treatment_row) {
    static char iob[16], cob[16], basal[20];
    if (s_snap.has_iob) format_x100(iob, sizeof(iob), s_snap.iob_x100, "U");
    else snprintf(iob, sizeof(iob), "--U");
    if (s_snap.cob_g >= 0) snprintf(cob, sizeof(cob), "%dg", s_snap.cob_g);
    else snprintf(cob, sizeof(cob), "--g");
    if (s_snap.basal_x100 >= 0) format_x100(basal, sizeof(basal), s_snap.basal_x100, "U/h");
    else snprintf(basal, sizeof(basal), "--U/h");
    draw_round_row(ctx, c.x, y, 190, f18, (RoundItem[]) {
      { iob, GColorWhite }, { cob, GColorWhite },
      { basal, s_snap.tbr_active ? GColorCyan : GColorWhite } }, 3);
    y += 20;
  }
  // Why the last fetch failed, always shown; it needs the width more than what
  // follows, and takes the pump line's place.
  if (has_status) {
    draw_text(ctx, s_status_text, f14, GRect(c.x - 86, y + 3, 172, 18), STATUS_COLOUR,
              GTextAlignmentCenter);
    y += 18;
  }
  if (s_settings.show_loop_row) {
    static char loop_mins[12], loop[24];
    GColor colour = GColorDarkGray;
    if (s_snap.loop_epoch > 0) {
      const int loop_age = (int)(time(NULL) - (time_t)s_snap.loop_epoch);
      const bool enacted = s_snap.loop_state == 2;
      format_minutes(loop_mins, sizeof(loop_mins), loop_age);
      snprintf(loop, sizeof(loop), "Loop %s%s", loop_mins, enacted ? "" : " .");
      colour = loop_age > LOOP_WARN_MINUTES * 60 ? GColorRed
                                                 : (enacted ? GColorGreen : GColorIslamicGreen);
    } else {
      snprintf(loop, sizeof(loop), "No loop data");
    }
    // Under a status there is only width for the loop's age.
    const bool profile = !has_status && s_snap.profile_text[0] != '\0';
    draw_round_row(ctx, c.x, y, 180, f18, (RoundItem[]) {
      { loop, colour },
      { s_snap.profile_text, s_snap.temp_profile ? GColorVividCerulean : GColorLightGray } },
      profile ? 2 : 1);
    y += 20;
  }
  if (s_settings.show_pump && !has_status) {
    static char res[24], bat[24];
    RoundItem items[2];
    int n = 0;
    if (s_snap.reservoir_x10 >= 0) {
      snprintf(res, sizeof(res), "Res %d.%dU", s_snap.reservoir_x10 / 10, s_snap.reservoir_x10 % 10);
      items[n++] = (RoundItem) { res, GColorLightGray };
    }
    if (s_snap.pump_battery >= 0) {
      snprintf(bat, sizeof(bat), "Bat %d%%", s_snap.pump_battery);
      items[n++] = (RoundItem) { bat, GColorLightGray };
    }
    draw_round_row(ctx, c.x, y + 3, 140, f14, items, n);
  }
}
