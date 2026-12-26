// The phone side's text in other languages: the settings page and the problem
// reports sent to the watch. The watch's own words are in src/c/text.h.
//
// English is the text itself, wherever it is used; a translation is looked up by it.
// i18n.test.js fails if any of it has none. Pure, like model.js.
//
// What the plugin offers other watchfaces stays in English: they draw it in the
// watch's own fonts, which have only Latin letters.

// As sent to the watch: the Language values in text.h.
var EN = 1;
var RU = 2;
var DE = 3;
var FR = 4;
var ES = 5;
var ZH = 6;  // Simplified
var JA = 7;
var LAST = JA;

// Status texts share the watch's bottom line: at most about 30 characters.
var STATUS = {};
STATUS[RU] = {
  'Set Nightscout URL': 'Укажите адрес Nightscout',
  'Allow site in Pebble app': 'Разрешите сайт в Pebble',
  'Bad Nightscout data': 'Ошибка данных Nightscout',
  'No readings in 2 hours': 'Нет показаний за 2 часа',
  'Nightscout unreachable': 'Nightscout недоступен',
  'Nightscout 401: check token': 'Ошибка 401: проверьте токен',
  'Nightscout 403: check token': 'Ошибка 403: проверьте токен',
  'Nightscout 404: check URL': 'Ошибка 404: проверьте адрес',
  'Nightscout error': 'Ошибка Nightscout',  // followed by its number
};
STATUS[DE] = {
  'Set Nightscout URL': 'Nightscout-Adresse eingeben',
  'Allow site in Pebble app': 'Seite in Pebble-App erlauben',
  'Bad Nightscout data': 'Nightscout-Daten fehlerhaft',
  'No readings in 2 hours': 'Seit 2 h keine Messwerte',
  'Nightscout unreachable': 'Nightscout nicht erreichbar',
  'Nightscout 401: check token': 'Fehler 401: Token prüfen',
  'Nightscout 403: check token': 'Fehler 403: Token prüfen',
  'Nightscout 404: check URL': 'Fehler 404: Adresse prüfen',
  'Nightscout error': 'Nightscout-Fehler',
};
STATUS[FR] = {
  'Set Nightscout URL': 'Saisir l\'adresse Nightscout',
  'Allow site in Pebble app': 'Autoriser le site dans Pebble',
  'Bad Nightscout data': 'Données Nightscout invalides',
  'No readings in 2 hours': 'Aucune mesure depuis 2 h',
  'Nightscout unreachable': 'Nightscout injoignable',
  'Nightscout 401: check token': 'Erreur 401 : vérifier le token',
  'Nightscout 403: check token': 'Erreur 403 : vérifier le token',
  'Nightscout 404: check URL': 'Erreur 404 : vérifier l\'URL',
  'Nightscout error': 'Erreur Nightscout',
};
STATUS[ES] = {
  'Set Nightscout URL': 'Indica la URL de Nightscout',
  'Allow site in Pebble app': 'Permite el sitio en Pebble',
  'Bad Nightscout data': 'Datos de Nightscout erróneos',
  'No readings in 2 hours': 'Sin lecturas en 2 horas',
  'Nightscout unreachable': 'Nightscout no responde',
  'Nightscout 401: check token': 'Error 401: revisa el token',
  'Nightscout 403: check token': 'Error 403: revisa el token',
  'Nightscout 404: check URL': 'Error 404: revisa la URL',
  'Nightscout error': 'Error de Nightscout',
};
STATUS[ZH] = {
  'Set Nightscout URL': '请设置 Nightscout 网址',
  'Allow site in Pebble app': '请在 Pebble 中允许该网站',
  'Bad Nightscout data': 'Nightscout 数据错误',
  'No readings in 2 hours': '2小时内无读数',
  'Nightscout unreachable': '无法连接 Nightscout',
  'Nightscout 401: check token': '错误 401: 检查令牌',
  'Nightscout 403: check token': '错误 403: 检查令牌',
  'Nightscout 404: check URL': '错误 404: 检查网址',
  'Nightscout error': 'Nightscout 错误',
};
STATUS[JA] = {
  'Set Nightscout URL': 'Nightscout の URL を設定',
  'Allow site in Pebble app': 'Pebble でサイトを許可',
  'Bad Nightscout data': 'Nightscout データ異常',
  'No readings in 2 hours': '2時間測定値なし',
  'Nightscout unreachable': 'Nightscout 接続不可',
  'Nightscout 401: check token': 'エラー 401: トークン確認',
  'Nightscout 403: check token': 'エラー 403: トークン確認',
  'Nightscout 404: check URL': 'エラー 404: URL 確認',
  'Nightscout error': 'Nightscout エラー',
};

var PAGE = {};
PAGE[RU] = {
  'Beta on Round 2': 'Бета-версия для Round 2',
  'Not yet tested on a real watch: report problems at github.com/DarynHM/Pebblescout/issues':
    'Ещё не проверено на настоящих часах: сообщайте о проблемах на github.com/DarynHM/Pebblescout/issues',
  'Site URL': 'Адрес сайта',
  'Access token': 'Токен доступа',
  'Leave empty for a public site. Use a read-only token, never your API secret.':
    'Для открытого сайта оставьте пустым. Используйте токен только для чтения, а не API secret.',
  'Glucose': 'Глюкоза',
  'Units': 'Единицы',
  'Same as Nightscout': 'Как в Nightscout',
  'mg/dL': 'мг/дл',
  'mmol/L': 'ммоль/л',
  'Low limit': 'Нижняя граница',
  'High limit': 'Верхняя граница',
  'From Nightscout': 'Из Nightscout',
  'Low colour': 'Цвет ниже нормы',
  'In-range colour': 'Цвет в норме',
  'High colour': 'Цвет выше нормы',
  'Graph': 'График',
  'Show graph': 'Показывать график',
  'Line instead of dots': 'Линия вместо точек',
  'Wrap graph around the edge': 'График по краю экрана',
  'Forecast': 'Прогноз',
  'Boluses': 'Болюсы',
  'Insulin on board bars': 'Столбцы активного инсулина',
  'Also on the main screen': 'Также на главном экране',
  'Clock': 'Часы',
  'IOB, COB and basal': 'IOB, COB и базал',
  'Loop status and profile': 'Состояние цикла и профиль',
  'Reservoir and pump battery': 'Резервуар и батарея помпы',
  'Other screens': 'Другие экраны',
  '1st screen': '1-й экран',
  '2nd screen': '2-й экран',
  '3rd screen': '3-й экран',
  '4th screen': '4-й экран',
  'Information': 'Информация',
  'Insulin': 'Инсулин',
  'Carbs': 'Углеводы',
  'Readings': 'Показания глюкозы',
  'None': 'Нет',
  'One page per screen': 'Одна страница на экран',
  'App': 'Приложение',
  'Language': 'Язык',
  'Automatic': 'Автоматически',
  'Animations': 'Анимация',
  'BACK closes app': 'Кнопка «Назад» закрывает приложение',
  'Save settings': 'Сохранить',
};
PAGE[DE] = {
  'Beta on Round 2': 'Beta auf der Round 2',
  'Not yet tested on a real watch: report problems at github.com/DarynHM/Pebblescout/issues':
    'Noch nicht auf einer echten Uhr getestet: Probleme bitte melden unter github.com/DarynHM/Pebblescout/issues',
  'Site URL': 'Adresse der Seite',
  'Access token': 'Zugangstoken',
  'Leave empty for a public site. Use a read-only token, never your API secret.':
    'Bei einer öffentlichen Seite leer lassen. Nur ein Token mit Leserechten verwenden, nie das API secret.',
  'Glucose': 'Glukose',
  'Units': 'Einheiten',
  'Same as Nightscout': 'Wie in Nightscout',
  'mg/dL': 'mg/dl',
  'mmol/L': 'mmol/l',
  'Low limit': 'Untere Grenze',
  'High limit': 'Obere Grenze',
  'From Nightscout': 'Aus Nightscout',
  'Low colour': 'Farbe bei niedrig',
  'In-range colour': 'Farbe im Zielbereich',
  'High colour': 'Farbe bei hoch',
  'Graph': 'Graph',
  'Show graph': 'Graph anzeigen',
  'Line instead of dots': 'Linie statt Punkte',
  'Wrap graph around the edge': 'Graph um den Rand legen',
  'Forecast': 'Prognose',
  'Boluses': 'Boli',
  'Insulin on board bars': 'Balken für aktives Insulin',
  'Also on the main screen': 'Auch auf dem Hauptbildschirm',
  'Clock': 'Uhrzeit',
  'IOB, COB and basal': 'IOB, COB und Basal',
  'Loop status and profile': 'Loop-Status und Profil',
  'Reservoir and pump battery': 'Reservoir und Pumpenbatterie',
  'Other screens': 'Weitere Bildschirme',
  '1st screen': '1. Bildschirm',
  '2nd screen': '2. Bildschirm',
  '3rd screen': '3. Bildschirm',
  '4th screen': '4. Bildschirm',
  'Information': 'Informationen',
  'Insulin': 'Insulin',
  'Carbs': 'Kohlenhydrate',
  'Readings': 'Messwerte',
  'None': 'Keiner',
  'One page per screen': 'Nur eine Seite pro Bildschirm',
  'App': 'App',
  'Language': 'Sprache',
  'Automatic': 'Automatisch',
  'Animations': 'Animationen',
  'BACK closes app': 'ZURÜCK schließt die App',
  'Save settings': 'Speichern',
};
PAGE[FR] = {
  'Beta on Round 2': 'Bêta sur Round 2',
  'Not yet tested on a real watch: report problems at github.com/DarynHM/Pebblescout/issues':
    'Pas encore testé sur une vraie montre : signalez les problèmes sur github.com/DarynHM/Pebblescout/issues',
  'Site URL': 'Adresse du site',
  'Access token': 'Jeton d\'accès',
  'Leave empty for a public site. Use a read-only token, never your API secret.':
    'Laisser vide pour un site public. Utilisez un jeton en lecture seule, jamais votre API secret.',
  'Glucose': 'Glycémie',
  'Units': 'Unités',
  'Same as Nightscout': 'Comme Nightscout',
  'mg/dL': 'mg/dL',
  'mmol/L': 'mmol/L',
  'Low limit': 'Limite basse',
  'High limit': 'Limite haute',
  'From Nightscout': 'Depuis Nightscout',
  'Low colour': 'Couleur si bas',
  'In-range colour': 'Couleur dans la cible',
  'High colour': 'Couleur si haut',
  'Graph': 'Graphique',
  'Show graph': 'Afficher le graphique',
  'Line instead of dots': 'Ligne au lieu de points',
  'Wrap graph around the edge': 'Graphique autour du bord',
  'Forecast': 'Prévision',
  'Boluses': 'Bolus',
  'Insulin on board bars': 'Barres d\'insuline active',
  'Also on the main screen': 'Aussi sur l\'écran principal',
  'Clock': 'Heure',
  'IOB, COB and basal': 'IOB, COB et basal',
  'Loop status and profile': 'État de la boucle et profil',
  'Reservoir and pump battery': 'Réservoir et batterie de la pompe',
  'Other screens': 'Autres écrans',
  '1st screen': '1er écran',
  '2nd screen': '2e écran',
  '3rd screen': '3e écran',
  '4th screen': '4e écran',
  'Information': 'Informations',
  'Insulin': 'Insuline',
  'Carbs': 'Glucides',
  'Readings': 'Mesures',
  'None': 'Aucun',
  'One page per screen': 'Une seule page par écran',
  'App': 'Application',
  'Language': 'Langue',
  'Automatic': 'Automatique',
  'Animations': 'Animations',
  'BACK closes app': 'RETOUR ferme l\'application',
  'Save settings': 'Enregistrer',
};
PAGE[ES] = {
  'Beta on Round 2': 'Beta en Round 2',
  'Not yet tested on a real watch: report problems at github.com/DarynHM/Pebblescout/issues':
    'Aún sin probar en un reloj real: informa de los problemas en github.com/DarynHM/Pebblescout/issues',
  'Site URL': 'URL del sitio',
  'Access token': 'Token de acceso',
  'Leave empty for a public site. Use a read-only token, never your API secret.':
    'Déjalo vacío si el sitio es público. Usa un token de solo lectura, nunca tu API secret.',
  'Glucose': 'Glucosa',
  'Units': 'Unidades',
  'Same as Nightscout': 'Igual que Nightscout',
  'mg/dL': 'mg/dL',
  'mmol/L': 'mmol/L',
  'Low limit': 'Límite bajo',
  'High limit': 'Límite alto',
  'From Nightscout': 'De Nightscout',
  'Low colour': 'Color si está bajo',
  'In-range colour': 'Color en rango',
  'High colour': 'Color si está alto',
  'Graph': 'Gráfico',
  'Show graph': 'Mostrar gráfico',
  'Line instead of dots': 'Línea en vez de puntos',
  'Wrap graph around the edge': 'Gráfico alrededor del borde',
  'Forecast': 'Previsión',
  'Boluses': 'Bolos',
  'Insulin on board bars': 'Barras de insulina activa',
  'Also on the main screen': 'También en la pantalla principal',
  'Clock': 'Hora',
  'IOB, COB and basal': 'IOB, COB y basal',
  'Loop status and profile': 'Estado del lazo y perfil',
  'Reservoir and pump battery': 'Reservorio y batería de la bomba',
  'Other screens': 'Otras pantallas',
  '1st screen': '1.ª pantalla',
  '2nd screen': '2.ª pantalla',
  '3rd screen': '3.ª pantalla',
  '4th screen': '4.ª pantalla',
  'Information': 'Información',
  'Insulin': 'Insulina',
  'Carbs': 'Carbohidratos',
  'Readings': 'Lecturas',
  'None': 'Ninguna',
  'One page per screen': 'Una sola página por pantalla',
  'App': 'Aplicación',
  'Language': 'Idioma',
  'Automatic': 'Automático',
  'Animations': 'Animaciones',
  'BACK closes app': 'ATRÁS cierra la aplicación',
  'Save settings': 'Guardar',
};
PAGE[ZH] = {
  'Beta on Round 2': 'Round 2 测试版',
  'Not yet tested on a real watch: report problems at github.com/DarynHM/Pebblescout/issues':
    '尚未在真实手表上测试：请在 github.com/DarynHM/Pebblescout/issues 反馈问题',
  'Site URL': '网站地址',
  'Access token': '访问令牌',
  'Leave empty for a public site. Use a read-only token, never your API secret.':
    '公开网站请留空。请使用只读令牌，切勿使用 API secret。',
  'Glucose': '血糖',
  'Units': '单位',
  'Same as Nightscout': '与 Nightscout 相同',
  'mg/dL': 'mg/dL',
  'mmol/L': 'mmol/L',
  'Low limit': '低血糖界限',
  'High limit': '高血糖界限',
  'From Nightscout': '取自 Nightscout',
  'Low colour': '偏低颜色',
  'In-range colour': '正常颜色',
  'High colour': '偏高颜色',
  'Graph': '图表',
  'Show graph': '显示图表',
  'Line instead of dots': '用线代替点',
  'Wrap graph around the edge': '图表环绕屏幕边缘',
  'Forecast': '预测',
  'Boluses': '大剂量',
  'Insulin on board bars': '活性胰岛素柱状图',
  'Also on the main screen': '主屏幕上还显示',
  'Clock': '时间',
  'IOB, COB and basal': 'IOB、COB 和基础率',
  'Loop status and profile': '闭环状态和配置文件',
  'Reservoir and pump battery': '储药器和泵电池',
  'Other screens': '其他屏幕',
  '1st screen': '第1屏',
  '2nd screen': '第2屏',
  '3rd screen': '第3屏',
  '4th screen': '第4屏',
  'Information': '信息',
  'Insulin': '胰岛素',
  'Carbs': '碳水',
  'Readings': '血糖读数',
  'None': '无',
  'One page per screen': '每屏只显示一页',
  'App': '应用',
  'Language': '语言',
  'Automatic': '自动',
  'Animations': '动画',
  'BACK closes app': '返回键关闭应用',
  'Save settings': '保存设置',
};
PAGE[JA] = {
  'Beta on Round 2': 'Round 2 はベータ版',
  'Not yet tested on a real watch: report problems at github.com/DarynHM/Pebblescout/issues':
    '実機では未確認です：問題は github.com/DarynHM/Pebblescout/issues へ',
  'Site URL': 'サイトの URL',
  'Access token': 'アクセストークン',
  'Leave empty for a public site. Use a read-only token, never your API secret.':
    '公開サイトの場合は空欄にしてください。読み取り専用トークンを使い、API secret は入力しないでください。',
  'Glucose': '血糖値',
  'Units': '単位',
  'Same as Nightscout': 'Nightscout と同じ',
  'mg/dL': 'mg/dL',
  'mmol/L': 'mmol/L',
  'Low limit': '下限',
  'High limit': '上限',
  'From Nightscout': 'Nightscout の値',
  'Low colour': '低い時の色',
  'In-range colour': '範囲内の色',
  'High colour': '高い時の色',
  'Graph': 'グラフ',
  'Show graph': 'グラフを表示',
  'Line instead of dots': '点の代わりに線',
  'Wrap graph around the edge': 'グラフを外周に表示',
  'Forecast': '予測',
  'Boluses': 'ボーラス',
  'Insulin on board bars': '残存インスリンの棒グラフ',
  'Also on the main screen': 'メイン画面のその他の表示',
  'Clock': '時計',
  'IOB, COB and basal': 'IOB、COB、基礎',
  'Loop status and profile': 'ループの状態とプロファイル',
  'Reservoir and pump battery': 'リザーバとポンプ電池',
  'Other screens': 'その他の画面',
  '1st screen': '1番目の画面',
  '2nd screen': '2番目の画面',
  '3rd screen': '3番目の画面',
  '4th screen': '4番目の画面',
  'Information': '情報',
  'Insulin': 'インスリン',
  'Carbs': '糖質',
  'Readings': '測定値',
  'None': 'なし',
  'One page per screen': '1画面に1ページだけ',
  'App': 'アプリ',
  'Language': '言語',
  'Automatic': '自動',
  'Animations': 'アニメーション',
  'BACK closes app': '戻るボタンでアプリを終了',
  'Save settings': '設定を保存',
};

// Device language tags, by how they start. Traditional Chinese is not covered: its
// readers get English unless they pick Simplified themselves.
var TAGS = [
  [/^en\b/, EN], [/^ru\b/, RU], [/^de\b/, DE], [/^fr\b/, FR], [/^es\b/, ES], [/^ja\b/, JA],
  [/^zh\b(?!.*(hant|tw|hk|mo))/, ZH],
];

// The language to use: the one picked, else the first of the device's own that there
// is a translation for. tags are like "ru-RU" or "ru_RU", or missing.
function resolve(setting, tags) {
  var picked = parseInt(setting, 10);
  if (picked >= EN && picked <= LAST) return picked;
  for (var i = 0; i < tags.length; i++) {
    var tag = String(tags[i] || '').toLowerCase().replace(/_/g, '-');
    for (var j = 0; j < TAGS.length; j++) {
      if (TAGS[j][0].test(tag)) return TAGS[j][1];
    }
  }
  return EN;
}

function status(language, text) {
  var words = STATUS[language];
  if (!words) return text;
  var error = /^(Nightscout error)( \d+)$/.exec(text);
  if (error) return words[error[1]] + error[2];
  return words[text] || text;
}

// A translated copy of the Clay page.
function page(language, config) {
  var words = PAGE[language];
  if (!words) return config;
  function visit(value, key) {
    if (typeof value === 'string') {
      // Only what is shown; never a key, a type or a stored value.
      var shown = key === 'label' || key === 'description' || key === 'placeholder' || key === 'text';
      return shown && Object.prototype.hasOwnProperty.call(words, value) ? words[value] : value;
    }
    if (!value || typeof value !== 'object') return value;
    if (Object.prototype.toString.call(value) === '[object Array]') {
      return value.map(function (item) { return visit(item); });
    }
    var copy = {};
    for (var name in value) {
      // A heading's, text's or button's words are its defaultValue. An input's is a setting.
      copy[name] = visit(value[name], name === 'defaultValue' && !value.messageKey ? 'text' : name);
    }
    return copy;
  }
  return visit(config);
}

module.exports = {
  EN: EN,
  RU: RU,
  DE: DE,
  FR: FR,
  ES: ES,
  ZH: ZH,
  JA: JA,
  LAST: LAST,
  STATUS: STATUS,
  PAGE: PAGE,
  resolve: resolve,
  status: status,
  page: page,
};
