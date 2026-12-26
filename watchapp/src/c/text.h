// Every word the watch shows, in each language, and the fonts to show it in.
//
// The system fonts have the accented Latin letters of German, French and Spanish, and
// of most of Europe. Anything else comes out as boxes without a language pack, so those
// languages bring their own:
//   Russian: PT Sans Narrow, limited to the characters in package.json.
//   Chinese (Simplified) and Japanese: tools/gen_cjk_fonts.py puts just the characters
//   used here and in src/pkjs/i18n.js together with PT Sans Narrow's Latin. Run it after
//   changing any of their text. A profile name with other characters shows boxes.
// All of them stand on the system fonts' baselines.
//
// To add a language: a column here, a Language value (the same number as in
// src/pkjs/i18n.js), and a font if it needs one. i18n.test.js checks that every
// translation keeps its %d and %s and that the font has its letters.
//
// The word for "STALE" has to stay short: it shares a line with the reading. So do the
// list titles: a round watch has room for about ten letters.

#pragma once

#include <pebble.h>

// Numbers are stored and sent: do not renumber.
typedef enum {
  LANG_UNSET = 0,  // English, until the phone says
  LANG_EN = 1,
  LANG_RU = 2,
  LANG_DE = 3,
  LANG_FR = 4,
  LANG_ES = 5,
  LANG_ZH = 6,
  LANG_JA = 7,
  LANG_END,
} Language;

// English, Russian, German, French, Spanish, Chinese, Japanese.
#define TEXTS(X) \
  X(T_STALE, "STALE", "СТАРОЕ", \
    "ALT", "ANCIEN", "ANTIGUO", "已过期", "古い値") \
  X(T_NOW, "now", "сейчас", \
    "jetzt", "< 1 min", "ahora", "刚刚", "今") \
  X(T_MINUTES, "%dm", "%d мин", \
    "%d min", "%d min", "%d min", "%d分", "%d分") \
  X(T_HOURS, "%dh", "%d ч", \
    "%d h", "%d h", "%d h", "%d小时", "%d時間") \
  X(T_DAYS_HOURS, "%dd %dh", "%d д %d ч", \
    "%d T %d h", "%d j %d h", "%d d %d h", "%d天%d小时", "%d日%d時間") \
  X(T_UNITS, "U", " ед", \
    " E", " U", " U", "U", "U") \
  X(T_UNITS_PER_H, "U/h", " ед/ч", \
    " E/h", " U/h", " U/h", "U/h", "U/h") \
  X(T_GRAMS, "%dg", "%d г", \
    "%d g", "%d g", "%d g", "%dg", "%dg") \
  X(T_GRAMS_UNKNOWN, "--g", "-- г", \
    "-- g", "-- g", "-- g", "--g", "--g") \
  X(T_COLLECTING, "collecting history...", "собираем данные...", \
    "sammle Verlauf...", "collecte des données...", "recopilando datos...", "正在收集数据...", "データ収集中...") \
  X(T_WAITING, "Waiting for Nightscout", "Ожидание Nightscout", \
    "Warte auf Nightscout", "En attente de Nightscout", "Esperando a Nightscout", "等待 Nightscout", "Nightscout 待機中") \
  X(T_LOOP, "Loop %s%s", "Цикл %s%s", \
    "Loop %s%s", "Boucle %s%s", "Lazo %s%s", "闭环 %s%s", "ループ %s%s") \
  X(T_NO_LOOP, "No loop data", "Цикл --", \
    "Loop --", "Boucle --", "Lazo --", "闭环 --", "ループ --") \
  X(T_RESERVOIR, "Reservoir %d.%dU", "Резервуар %d.%d ед", \
    "Reservoir %d.%d E", "Réservoir %d.%d U", "Reservorio %d.%d U", "储药器 %d.%dU", "リザーバ %d.%dU") \
  X(T_PUMP_BAT, "Pump bat %d%%", "Батарея %d%%", \
    "Batterie %d%%", "Batterie %d%%", "Batería %d%%", "泵电量 %d%%", "電池 %d%%") \
  X(T_RES_SHORT, "Res %d.%dU", "Рез. %d.%d ед", \
    "Res. %d.%d E", "Rés. %d.%d U", "Res. %d.%d U", "储药 %d.%dU", "残量 %d.%dU") \
  X(T_BAT_SHORT, "Bat %d%%", "Бат. %d%%", \
    "Bat. %d%%", "Bat. %d%%", "Bat. %d%%", "电量 %d%%", "電池 %d%%") \
  X(T_LOOP_HEAD, "LOOP", "ЦИКЛ", \
    "LOOP", "BOUCLE", "LAZO", "闭环", "ループ") \
  X(T_NO_LOOP_HEAD, "No loop data", "Нет данных", \
    "Keine Daten", "Aucune donnée", "Sin datos", "无数据", "データなし") \
  X(T_EVENTUAL, "Eventual", "Прогноз", \
    "Prognose", "Prévision", "Previsión", "预计血糖", "予測血糖") \
  X(T_TARGET, "Target", "Цель", \
    "Ziel", "Cible", "Objetivo", "目标", "目標") \
  X(T_AUTOSENS, "Autosens", "Autosens", \
    "Autosens", "Autosens", "Autosens", "Autosens", "Autosens") \
  X(T_TEMP_BASAL, "Temp basal", "Врем. базал", \
    "Temp. Basal", "Basal temp.", "Basal temp.", "临时基础率", "一時基礎") \
  X(T_TEMP_NONE, "none", "нет", \
    "keine", "aucun", "ninguna", "无", "なし") \
  X(T_TEMP_LEFT, "%dm left", "ещё %d мин", \
    "noch %d min", "reste %d min", "queda %d min", "剩%d分", "残り%d分") \
  X(T_TEMP_ENDED, "ended", "закончен", \
    "beendet", "terminé", "terminada", "已结束", "終了") \
  X(T_TEMP_RUNNING, "running", "активен", \
    "läuft", "actif", "activa", "运行中", "実行中") \
  X(T_SITE_HEAD, "SITE", "РАСХОДНИКИ", \
    "MATERIAL", "CONSOMMABLES", "CONSUMIBLES", "耗材", "消耗品") \
  X(T_CANNULA, "Cannula", "Канюля", \
    "Kanüle", "Canule", "Cánula", "套管", "カニューレ") \
  X(T_SENSOR, "Sensor", "Сенсор", \
    "Sensor", "Capteur", "Sensor", "传感器", "センサー") \
  X(T_INSULIN, "Insulin", "Инсулин", \
    "Insulin", "Insuline", "Insulina", "胰岛素", "インスリン") \
  X(T_PUMP_BATTERY, "Pump battery", "Батарея помпы", \
    "Pumpenbatterie", "Batterie pompe", "Batería bomba", "泵电池", "ポンプ電池") \
  X(T_LIST_INSULIN, "INSULIN", "ИНСУЛИН", \
    "INSULIN", "INSULINE", "INSULINA", "胰岛素", "インスリン") \
  X(T_LIST_CARBS, "CARBS", "УГЛЕВОДЫ", \
    "KH", "GLUCIDES", "HIDRATOS", "碳水", "糖質") \
  X(T_LIST_READINGS, "READINGS", "ГЛЮКОЗА", \
    "MESSWERTE", "GLYCÉMIE", "GLUCOSA", "血糖", "血糖値") \
  X(T_LAST_2H, "last 2h", "за 2 ч", \
    "letzte 2 h", "sur 2 h", "últimas 2 h", "近2小时", "過去2時間") \
  X(T_LAST_24H, "last 24h", "за 24 ч", \
    "letzte 24 h", "sur 24 h", "últimas 24 h", "近24小时", "過去24時間") \
  X(T_SHOWN_OF, "%d of %d%s", "%d из %d%s", \
    "%d von %d%s", "%d sur %d%s", "%d de %d%s", "%d / %d%s", "%d / %d%s") \
  X(T_AVG, "Avg %s", "Средн. %s", \
    "Mittel %s", "Moy. %s", "Media %s", "平均 %s", "平均 %s") \
  X(T_NOT_AVAILABLE, "Not available", "Недоступно", \
    "Nicht verfügbar", "Non disponible", "No disponible", "无法获取", "取得できません") \
  X(T_NO_READINGS, "No readings", "Нет показаний", \
    "Keine Messwerte", "Aucune mesure", "Sin lecturas", "无读数", "測定値なし") \
  X(T_NO_INSULIN, "No insulin", "Инсулина нет", \
    "Kein Insulin", "Pas d'insuline", "Sin insulina", "无胰岛素记录", "インスリン記録なし") \
  X(T_NO_CARBS, "No carbs", "Углеводов нет", \
    "Keine Kohlenhydrate", "Pas de glucides", "Sin carbohidratos", "无碳水记录", "糖質記録なし")

typedef enum {
#define X(id, ...) id,
  TEXTS(X)
#undef X
  TEXT_COUNT
} TextId;

static uint8_t s_language;

static const char *tr(TextId id) {
  static const char *const WORDS[TEXT_COUNT][LANG_END - LANG_EN] = {
#define X(id, ...) { __VA_ARGS__ },
    TEXTS(X)
#undef X
  };
  return WORDS[id][s_language >= LANG_EN && s_language < LANG_END ? s_language - LANG_EN : 0];
}

typedef enum { UI_14, UI_14_BOLD, UI_18, UI_18_BOLD, UI_24_BOLD, UI_FONTS } UiFont;

// The language's own fonts, or NULL for the system's.
static const uint32_t *prv_own_fonts(void) {
  static const uint32_t RU[UI_FONTS] = {
    RESOURCE_ID_TEXT_14, RESOURCE_ID_TEXT_BOLD_14, RESOURCE_ID_TEXT_18, RESOURCE_ID_TEXT_BOLD_18,
    RESOURCE_ID_TEXT_BOLD_24,
  };
  // No bold at 14: strokes this dense run together.
  static const uint32_t ZH[UI_FONTS] = {
    RESOURCE_ID_ZH_14, RESOURCE_ID_ZH_14, RESOURCE_ID_ZH_18, RESOURCE_ID_ZH_BOLD_18,
    RESOURCE_ID_ZH_BOLD_24,
  };
  static const uint32_t JA[UI_FONTS] = {
    RESOURCE_ID_JA_14, RESOURCE_ID_JA_14, RESOURCE_ID_JA_18, RESOURCE_ID_JA_BOLD_18,
    RESOURCE_ID_JA_BOLD_24,
  };
  switch (s_language) {
    case LANG_RU: return RU;
    case LANG_ZH: return ZH;
    case LANG_JA: return JA;
    default: return NULL;
  }
}

static GFont s_ui_fonts[UI_FONTS];  // loaded when first drawn with
static uint8_t s_ui_fonts_language;

static void ui_fonts_unload(void) {
  for (int i = 0; i < UI_FONTS; i++) {
    if (s_ui_fonts[i]) fonts_unload_custom_font(s_ui_fonts[i]);
    s_ui_fonts[i] = NULL;
  }
}

static GFont ui_font(UiFont which) {
  static const char *const SYSTEM[UI_FONTS] = {
    FONT_KEY_GOTHIC_14, FONT_KEY_GOTHIC_14_BOLD, FONT_KEY_GOTHIC_18, FONT_KEY_GOTHIC_18_BOLD,
    FONT_KEY_GOTHIC_24_BOLD,
  };
  const uint32_t *own = prv_own_fonts();
  if (!own) return fonts_get_system_font(SYSTEM[which]);
  if (s_ui_fonts_language != s_language) {
    ui_fonts_unload();
    s_ui_fonts_language = s_language;
  }
  if (!s_ui_fonts[which]) s_ui_fonts[which] = fonts_load_custom_font(resource_get_handle(own[which]));
  return s_ui_fonts[which];
}
