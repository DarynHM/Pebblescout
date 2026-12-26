// The phone side's text in other languages: the settings page and the problem
// reports sent to the watch. The watch's own words are in src/c/text.h.
//
// English is the text itself, wherever it is used; a translation is looked up by it.
// i18n.test.js fails if any of it has none. Pure, like model.js.
//
// What the plugin offers other watchfaces stays in English: they draw it in the
// watch's own fonts, which have no Cyrillic.

// As sent to the watch: the Language values in text.h.
var EN = 1;
var RU = 2;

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

// The language to use: the one picked, else the first of the device's own that there
// is a translation for. tags are like "ru-RU" or "ru_RU", or missing.
function resolve(setting, tags) {
  var picked = parseInt(setting, 10);
  if (picked === EN || picked === RU) return picked;
  for (var i = 0; i < tags.length; i++) {
    if (/^ru\b|^ru_/i.test(tags[i] || '')) return RU;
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
  STATUS: STATUS,
  PAGE: PAGE,
  resolve: resolve,
  status: status,
  page: page,
};
