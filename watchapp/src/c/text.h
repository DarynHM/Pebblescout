// Every word the watch shows, in each language, and the fonts to show it in.
//
// English is drawn in the system fonts. Those have no Cyrillic without a language
// pack - it comes out as boxes - so Russian brings its own: PT Sans Narrow, limited
// to the characters in package.json. Its sizes stand on the system fonts' baselines.
//
// To add a language: a column here, a Language value (the same number as in
// src/pkjs/i18n.js), and a font if the system ones lack its letters. i18n.test.js
// checks that every translation keeps its %d and %s and that the font has its letters.
//
// The Russian for "STALE" has to stay short: it shares a line with the reading.

#pragma once

#include <pebble.h>

// Numbers are stored and sent: do not renumber.
typedef enum {
  LANG_UNSET = 0,  // English, until the phone says
  LANG_EN = 1,
  LANG_RU = 2,
} Language;

#define TEXTS(X) \
  X(T_STALE,         "STALE",                  "СТАРОЕ") \
  X(T_NOW,           "now",                    "сейчас") \
  X(T_MINUTES,       "%dm",                    "%d мин") \
  X(T_HOURS,         "%dh",                    "%d ч") \
  X(T_DAYS_HOURS,    "%dd %dh",                "%d д %d ч") \
  X(T_UNITS,         "U",                      " ед") \
  X(T_UNITS_PER_H,   "U/h",                    " ед/ч") \
  X(T_GRAMS,         "%dg",                    "%d г") \
  X(T_GRAMS_UNKNOWN, "--g",                    "-- г") \
  X(T_COLLECTING,    "collecting history...",  "собираем данные...") \
  X(T_WAITING,       "Waiting for Nightscout", "Ожидание Nightscout") \
  X(T_LOOP,          "Loop %s%s",              "Цикл %s%s") \
  X(T_NO_LOOP,       "No loop data",           "Цикл --") \
  X(T_RESERVOIR,     "Reservoir %d.%dU",       "Резервуар %d.%d ед") \
  X(T_PUMP_BAT,      "Pump bat %d%%",          "Батарея %d%%") \
  X(T_RES_SHORT,     "Res %d.%dU",             "Рез. %d.%d ед") \
  X(T_BAT_SHORT,     "Bat %d%%",               "Бат. %d%%") \
  X(T_LOOP_HEAD,     "LOOP",                   "ЦИКЛ") \
  X(T_NO_LOOP_HEAD,  "No loop data",           "Нет данных") \
  X(T_EVENTUAL,      "Eventual",               "Прогноз") \
  X(T_TARGET,        "Target",                 "Цель") \
  X(T_AUTOSENS,      "Autosens",               "Autosens") \
  X(T_TEMP_BASAL,    "Temp basal",             "Врем. базал") \
  X(T_TEMP_NONE,     "none",                   "нет") \
  X(T_TEMP_LEFT,     "%dm left",               "ещё %d мин") \
  X(T_TEMP_ENDED,    "ended",                  "закончен") \
  X(T_TEMP_RUNNING,  "running",                "активен") \
  X(T_SITE_HEAD,     "SITE",                   "РАСХОДНИКИ") \
  X(T_CANNULA,       "Cannula",                "Канюля") \
  X(T_SENSOR,        "Sensor",                 "Сенсор") \
  X(T_INSULIN,       "Insulin",                "Инсулин") \
  X(T_PUMP_BATTERY,  "Pump battery",           "Батарея помпы") \
  X(T_LIST_INSULIN,  "INSULIN",                "ИНСУЛИН") \
  X(T_LIST_CARBS,    "CARBS",                  "УГЛЕВОДЫ") \
  X(T_LIST_READINGS, "READINGS",               "ГЛЮКОЗА") \
  X(T_LAST_2H,       "last 2h",                "за 2 ч") \
  X(T_LAST_24H,      "last 24h",               "за 24 ч") \
  X(T_SHOWN_OF,      "%d of %d%s",             "%d из %d%s") \
  X(T_AVG,           "Avg %s",                 "Средн. %s") \
  X(T_NOT_AVAILABLE, "Not available",          "Недоступно") \
  X(T_NO_READINGS,   "No readings",            "Нет показаний") \
  X(T_NO_INSULIN,    "No insulin",             "Инсулина нет") \
  X(T_NO_CARBS,      "No carbs",               "Углеводов нет")

typedef enum {
#define X(id, en, ru) id,
  TEXTS(X)
#undef X
  TEXT_COUNT
} TextId;

static uint8_t s_language;

static const char *tr(TextId id) {
  static const char *const EN[TEXT_COUNT] = {
#define X(id, en, ru) en,
    TEXTS(X)
#undef X
  };
  static const char *const RU[TEXT_COUNT] = {
#define X(id, en, ru) ru,
    TEXTS(X)
#undef X
  };
  return s_language == LANG_RU ? RU[id] : EN[id];
}

typedef enum { UI_14, UI_14_BOLD, UI_18, UI_18_BOLD, UI_24_BOLD, UI_FONTS } UiFont;

static GFont s_ui_fonts[UI_FONTS];  // loaded when first drawn with

static GFont ui_font(UiFont which) {
  static const char *const SYSTEM[UI_FONTS] = {
    FONT_KEY_GOTHIC_14, FONT_KEY_GOTHIC_14_BOLD, FONT_KEY_GOTHIC_18, FONT_KEY_GOTHIC_18_BOLD,
    FONT_KEY_GOTHIC_24_BOLD,
  };
  if (s_language != LANG_RU) return fonts_get_system_font(SYSTEM[which]);
  static const uint32_t OWN[UI_FONTS] = {
    RESOURCE_ID_TEXT_14, RESOURCE_ID_TEXT_BOLD_14, RESOURCE_ID_TEXT_18, RESOURCE_ID_TEXT_BOLD_18,
    RESOURCE_ID_TEXT_BOLD_24,
  };
  if (!s_ui_fonts[which]) s_ui_fonts[which] = fonts_load_custom_font(resource_get_handle(OWN[which]));
  return s_ui_fonts[which];
}

static void ui_fonts_unload(void) {
  for (int i = 0; i < UI_FONTS; i++) {
    if (s_ui_fonts[i]) fonts_unload_custom_font(s_ui_fonts[i]);
    s_ui_fonts[i] = NULL;
  }
}
