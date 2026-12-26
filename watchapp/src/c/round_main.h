// The main screen on a round display (gabbro, 260x260). Included by main.c, so it
// shares that file's state, formatting, graph and drawing helpers; only the layout
// is here.
//
// With the rim graph (round_rim.h, an option) the reading is in the middle instead.
// Otherwise: the circle is widest across the middle, so the graph goes there, wider than on the
// rectangular screen. The reading is centred above it and the rows below, each no
// wider than the circle is at that height.
//
// The safety rules are the rectangular screen's: a stale reading is grey and says
// STALE, and a failed fetch always says why.

#pragma once

// Half the width of the display's circle over the whole of y0..y1.
static int round_half_width(GRect bounds, int y0, int y1) {
  const int r = bounds.size.h / 2;
  const int a = y0 < r ? r - y0 : y0 - r;
  const int b = y1 < r ? r - y1 : y1 - r;
  const int dy = a > b ? a : b;
  int half = r;
  while (half > 0 && half * half + dy * dy > r * r) half--;
  return half;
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
  const bool rim = !big && s_settings.graph_rim;
  const int age_seconds = (int)(time(NULL) - (time_t)s_snap.bg_epoch);
  const bool stale = age_seconds > STALE_AFTER_SECONDS;
  const bool has_status = s_status_text[0] != '\0';
  GFont f14 = ui_font(UI_14);
  GFont f18 = ui_font(UI_18);
  GFont f18b = ui_font(UI_18_BOLD);
  GFont f24b = fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD);

  if (rim) draw_dial(ctx, c);

  // --- The reading ----------------------------------------------------------
  const GColor delta_colour = stale ? GColorDarkGray : GColorWhite;
  const GColor age_colour = stale ? GColorRed : GColorLightGray;
  static char value_buf[12], delta_buf[12], mins[20], age_buf[24];
  const GColor value_colour = stale ? GColorLightGray : colour_for_bg(s_snap.bg_mgdl);
  format_value(value_buf, sizeof(value_buf), s_snap.bg_mgdl, mmol);
  if (s_snap.has_delta) {
    format_delta(delta_buf, sizeof(delta_buf), s_snap.delta_mgdl, mmol);
  } else {
    snprintf(delta_buf, sizeof(delta_buf), "--");
  }
  format_minutes(mins, sizeof(mins), age_seconds);
  snprintf(age_buf, sizeof(age_buf), "%s%s", stale ? tr(T_STALE) : mins, s_from_cache ? " ." : "");

  if (s_settings.show_time) draw_time_bar_at(ctx, bounds.size.w, big ? 14 : (rim ? c.y - 58 : TIME_BAR_Y));
  if (rim) {
    draw_text(ctx, value_buf, fonts_get_system_font(FONT_KEY_BITHAM_42_BOLD),
              GRect(c.x - 62, c.y - 46, 124, 50), value_colour, GTextAlignmentCenter);
  }
  if (big) {
    const GRect area = GRect(c.x - 98, 40, 196, 92);
    const GSize size = big_text_size(value_buf, area.size);
    draw_big_text(ctx, value_buf,
                  GRect(c.x - size.w / 2, area.origin.y + (area.size.h - size.h) / 2,
                        size.w, size.h),
                  value_colour);
  }
  if (big || rim) {
    // The arrow and the change, centred together under the value.
    const int line_y = big ? c.y + 4 : c.y - 1;
    const int delta_w = measure_w(delta_buf, f24b, 80);
    const int x = c.x - (28 + 6 + delta_w) / 2;
    draw_trend_arrow(ctx, prv_nudged(GPoint(x + 14, line_y + 17)), s_snap.trend, value_colour);
    draw_text(ctx, delta_buf, f24b, GRect(x + 34, line_y, delta_w + 4, 30), delta_colour,
              GTextAlignmentLeft);
    draw_text(ctx, age_buf, f18b, GRect(c.x - 40, line_y + 25, 80, 22), age_colour,
              GTextAlignmentCenter);
  } else {
    // Value, arrow and change on one line, centred, in the largest type for the change
    // that fits. The age goes under them.
    GFont value_font = fonts_get_system_font(FONT_KEY_BITHAM_42_BOLD);
    GFont fonts[3] = { fonts_get_system_font(FONT_KEY_GOTHIC_28_BOLD), f24b, fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD) };
    const int font_h[3] = { 30, 26, 20 };
    const int value_y = 20;
    const int max_w = 2 * round_half_width(bounds, value_y + 14, value_y + 44) - 8;
    const int value_w = measure_w(value_buf, value_font, 200);
    int pick = 0, delta_w = 0, total = 0;
    for (; pick < 3; pick++) {
      delta_w = measure_w(delta_buf, fonts[pick], 100);
      total = value_w + 8 + 28 + 6 + delta_w;
      if (total <= max_w || pick == 2) break;
    }
    int x = c.x - total / 2;
    draw_text(ctx, value_buf, value_font, GRect(x, value_y, value_w + 4, 50), value_colour,
              GTextAlignmentLeft);
    x += value_w + 8;
    draw_trend_arrow(ctx, prv_nudged(GPoint(x + 14, value_y + 25)), s_snap.trend, value_colour);
    x += 28 + 6;
    draw_text(ctx, delta_buf, fonts[pick],
              GRect(x, value_y + (50 - font_h[pick]) / 2, delta_w + 4, font_h[pick] + 4), delta_colour,
              GTextAlignmentLeft);
    draw_text(ctx, age_buf, f18b, GRect(c.x - 50, value_y + 44, 100, 22), age_colour,
              GTextAlignmentCenter);
  }

  // --- The rows, and the graph above them --------------------------------------
  // The circle narrows downwards, so the longest row is highest. A hidden row's height
  // goes to the graph, up to where the circle gets too narrow for the row left.
  int y = c.y + 48;
  if (!big && !rim) {
    const int rows_h = (s_settings.show_treatment_row ? 20 : 0) + (has_status ? 18 : 0) +
                       (s_settings.show_loop_row ? 20 : 0) +
                       (s_settings.show_pump && !has_status ? 18 : 0);
    y = 236 - rows_h;
    if (y > 198) y = rows_h ? 198 : 206;

    const int graph_top = 88;
    const int graph_h = y - 2 - graph_top;
    const int half = round_half_width(bounds, graph_top, graph_top + graph_h) - 4;
    draw_graph(ctx, GRect(c.x - half, graph_top, 2 * half, graph_h));
    if (tween_running(TW_REVEAL)) {
      const int edge = c.x - half + tween_scaled(TW_REVEAL, 2 * half);
      graphics_context_set_fill_color(ctx, GColorBlack);
      graphics_fill_rect(ctx, GRect(edge, graph_top, c.x + half + 1 - edge, graph_h), 0, GCornerNone);
    }
  }
  if (s_settings.show_treatment_row) {
    static char iob[16], cob[16], basal[20];
    if (s_snap.has_iob) format_x100(iob, sizeof(iob), s_snap.iob_x100, tr(T_UNITS));
    else snprintf(iob, sizeof(iob), "--%s", tr(T_UNITS));
    if (s_snap.cob_g >= 0) snprintf(cob, sizeof(cob), tr(T_GRAMS), s_snap.cob_g);
    else snprintf(cob, sizeof(cob), "%s", tr(T_GRAMS_UNKNOWN));
    if (s_snap.basal_x100 >= 0) format_x100(basal, sizeof(basal), s_snap.basal_x100, tr(T_UNITS_PER_H));
    else snprintf(basal, sizeof(basal), "--%s", tr(T_UNITS_PER_H));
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
    static char loop_mins[20], loop[32];
    GColor colour = GColorDarkGray;
    if (s_snap.loop_epoch > 0) {
      const int loop_age = (int)(time(NULL) - (time_t)s_snap.loop_epoch);
      const bool enacted = s_snap.loop_state == 2;
      format_minutes(loop_mins, sizeof(loop_mins), loop_age);
      snprintf(loop, sizeof(loop), tr(T_LOOP), loop_mins, enacted ? "" : " .");
      colour = loop_age > LOOP_WARN_MINUTES * 60 ? GColorRed
                                                 : (enacted ? GColorGreen : GColorIslamicGreen);
    } else {
      snprintf(loop, sizeof(loop), "%s", tr(T_NO_LOOP));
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
    static char res[32], bat[24];
    RoundItem items[2];
    int n = 0;
    if (s_snap.reservoir_x10 >= 0) {
      snprintf(res, sizeof(res), tr(T_RES_SHORT), s_snap.reservoir_x10 / 10, s_snap.reservoir_x10 % 10);
      items[n++] = (RoundItem) { res, GColorLightGray };
    }
    if (s_snap.pump_battery >= 0) {
      snprintf(bat, sizeof(bat), tr(T_BAT_SHORT), s_snap.pump_battery);
      items[n++] = (RoundItem) { bat, GColorLightGray };
    }
    draw_round_row(ctx, c.x, y + 3, 140, f14, items, n);
  }
}
