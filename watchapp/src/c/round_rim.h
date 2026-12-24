// The graph bent round the rim of a round display: an option (CFG_GRAPH_RIM) in place
// of draw_graph. Included by main.c on round watches.
//
// Time runs clockwise from lower left to lower right, and a higher glucose sits further
// from the centre. It follows draw_graph's rules: gaps stay gaps, and a forecast is
// smaller and past a divider.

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
    const GPoint at = polar(c, dial_radius(&d, v), dial_angle(&d, i));
    if (s_settings.graph_line && i > 0 && s_snap.history[i - 1] != 0) {
      const int before = s_snap.history[i - 1] * 2;
      draw_reading_line(ctx, polar(c, dial_radius(&d, before), dial_angle(&d, i - 1)), before, at, v);
    }
    if (prv_reading_has_dot(i)) {
      graphics_context_set_fill_color(ctx, colour_for_bg(v));
      graphics_fill_circle(ctx, at, 3);
    }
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
      const int32_t a = dial_angle(&d, i);
      if (r > DIAL_OUTER_R - 5) {
        // No room outside the curve: inside it instead, still pointing at the reading.
        r -= 10;
        dial_triangle(ctx, &d, a, r, 4, -7, BOLUS_COLOUR);
      } else {
        dial_triangle(ctx, &d, a, r, 4, 7, BOLUS_COLOUR);
      }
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
