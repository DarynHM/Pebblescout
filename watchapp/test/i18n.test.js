// Tests for the translations: that nothing shown lacks one, and that each fits
// where it goes.

var test = require('node:test');
var assert = require('node:assert/strict');
var fs = require('fs');
var path = require('path');
var i18n = require('../src/pkjs/i18n');
var config = require('../src/pkjs/config');

var ROOT = path.join(__dirname, '..');
function read(name) { return fs.readFileSync(path.join(ROOT, name), 'utf8'); }

// Text that is the same in every language: names, and an example address.
var NAMES = ['Pebblescout (Nightscout standalone app)', 'Nightscout', 'https://my-site.example.com',
             'English', 'Deutsch', 'Español', 'Français', 'Русский', '简体中文', '日本語'];

function shownOn(page) {
  var out = [];
  (function visit(items) {
    items.forEach(function (item) {
      if (!item.messageKey && typeof item.defaultValue === 'string') out.push(item.defaultValue);
      if (item.label) out.push(item.label);
      if (item.description) out.push(item.description);
      if (item.attributes && item.attributes.placeholder) out.push(item.attributes.placeholder);
      if (item.options) visit(item.options);
      if (item.items) visit(item.items);
    });
  })(page);
  return out;
}

// Every language but English, as i18n.js numbers them and in the order of a row of text.h.
var LANGUAGES = [];
for (var n = i18n.EN + 1; n <= i18n.LAST; n++) LANGUAGES.push(n);

// The rows of TEXTS in text.h: { id, words: [English, Russian, ...] }.
var TEXTS = read('src/c/text.h').replace(/\\\n/g, ' ').split(/\bX\((?=T_)/).slice(1).map(function (row) {
  return { id: /^\w+/.exec(row)[0], words: (row.match(/"[^"]*"/g) || []).map(function (w) { return w.slice(1, -1); }) };
});

test('everything on the settings page has every translation, and none is left over', function () {
  var shown = shownOn(config).filter(function (t) { return NAMES.indexOf(t) < 0; });
  LANGUAGES.forEach(function (language) {
    var words = i18n.PAGE[language];
    shown.forEach(function (t) { assert.ok(words[t], language + ': ' + t); });
    Object.keys(words).forEach(function (t) { assert.ok(shown.indexOf(t) >= 0, 'unused: ' + t); });
    var translated = shownOn(i18n.page(language, config));
    assert.deepEqual(translated, shownOn(config).map(function (t) { return words[t] || t; }));
  });
});

test('translating the page changes only its words', function () {
  var before = JSON.stringify(config);
  var page = i18n.page(i18n.RU, config);
  assert.equal(JSON.stringify(config), before);
  function bare(value, key) {
    if (Array.isArray(value)) return value.map(function (v) { return bare(v); });
    if (value && typeof value === 'object') {
      var out = {};
      Object.keys(value).forEach(function (k) {
        if (['label', 'description', 'placeholder'].indexOf(k) >= 0) return;
        if (k === 'defaultValue' && !value.messageKey) return;
        out[k] = bare(value[k], k);
      });
      return out;
    }
    return value;
  }
  assert.deepEqual(bare(page), bare(config));
  assert.equal(i18n.page(i18n.EN, config), config);
});

test('every status the phone sends has every translation, and fits the watch', function () {
  var model = require('../src/pkjs/model');
  var texts = [0, 401, 403, 404, 500, 502].map(model.statusForHttp);
  read('src/pkjs/index.js').replace(/sendStatus\('([^']+)'\)/g, function (all, text) { texts.push(text); });
  assert.ok(texts.length >= 10, String(texts.length));
  var buffer = Number(/s_status_text\[(\d+)\]/.exec(read('src/c/main.c'))[1]);
  texts.forEach(function (text) {
    LANGUAGES.forEach(function (language) {
      var words = i18n.status(language, text);
      assert.notEqual(words, text, language + ': ' + text);
      assert.ok(words.length <= 30, words);
      assert.ok(Buffer.byteLength(words) < buffer, words);
    });
    assert.equal(i18n.status(i18n.EN, text), text);
  });
  assert.equal(i18n.status(i18n.RU, 'Nightscout error 502'), 'Ошибка Nightscout 502');
});

test('automatic takes the first device language there is a translation for', function () {
  assert.equal(i18n.resolve('0', ['ru-RU', 'en_US']), i18n.RU);
  assert.equal(i18n.resolve(undefined, [null, 'ru_RU']), i18n.RU);
  assert.equal(i18n.resolve('0', ['ru', undefined]), i18n.RU);
  assert.equal(i18n.resolve('0', ['en-GB', 'en_US']), i18n.EN);
  assert.equal(i18n.resolve('0', ['run', 'pt-BR']), i18n.EN);
  assert.equal(i18n.resolve('1', ['ru-RU']), i18n.EN);
  assert.equal(i18n.resolve('2', ['en-US']), i18n.RU);
  assert.equal(i18n.resolve('0', ['de-AT']), i18n.DE);
  assert.equal(i18n.resolve('0', ['pt-BR', 'es_ES']), i18n.ES);
  assert.equal(i18n.resolve('0', ['fr']), i18n.FR);
  assert.equal(i18n.resolve('0', ['ja-JP']), i18n.JA);
  ['zh', 'zh-CN', 'zh_CN', 'zh-Hans-CN', 'zh-SG'].forEach(function (tag) { assert.equal(i18n.resolve('0', [tag]), i18n.ZH, tag); });
  // Traditional Chinese has no translation, and is not given the Simplified one unasked.
  ['zh-TW', 'zh_HK', 'zh-Hant-TW'].forEach(function (tag) { assert.equal(i18n.resolve('0', [tag]), i18n.EN, tag); });
  // The phone's English is a choice too: it is not passed over for the watch's language.
  assert.equal(i18n.resolve('0', ['en-US', 'de_DE']), i18n.EN);
  assert.equal(i18n.resolve('99', ['de']), i18n.DE);
});

test('the watch and the phone number the languages alike', function () {
  var header = read('src/c/text.h');
  ['EN', 'RU', 'DE', 'FR', 'ES', 'ZH', 'JA'].forEach(function (name, i) {
    assert.equal(Number(new RegExp('LANG_' + name + ' = (\\d+)').exec(header)[1]), i18n[name]);
    assert.equal(i18n[name], i + 1);  // the order of the columns
  });
  assert.equal(i18n.LAST, 7);
  var select = JSON.stringify(config);
  for (var v = 1; v <= i18n.LAST; v++) assert.ok(select.indexOf('"value":"' + v + '"') > 0);
});

test('watch translations are complete and take the same values', function () {
  assert.ok(TEXTS.length > 40);
  TEXTS.forEach(function (row) {
    assert.equal(row.words.length, LANGUAGES.length + 1, row.id);
    function values(s) { return s.replace(/%%/g, '').match(/%[a-z]/g) || []; }
    row.words.forEach(function (w) {
      assert.ok(w, row.id);
      assert.deepEqual(values(w), values(row.words[0]), row.id + ': ' + w);
    });
  });
});

// The characters a TrueType file has, from its cmap (format 4, which these all have).
function charactersIn(file) {
  var b = fs.readFileSync(path.join(ROOT, 'resources', file));
  var at = 0;
  for (var i = 0; i < b.readUInt16BE(4); i++) {
    if (b.toString('latin1', 12 + i * 16, 16 + i * 16) === 'cmap') at = b.readUInt32BE(20 + i * 16);
  }
  for (var t = 0; t < b.readUInt16BE(at + 2); t++) {
    var table = at + b.readUInt32BE(at + 8 + t * 8);
    if (b.readUInt16BE(table) !== 4) continue;
    var segments = b.readUInt16BE(table + 6) / 2;
    var has = {};
    for (var s = 0; s < segments; s++) {
      var end = b.readUInt16BE(table + 14 + s * 2);
      var start = b.readUInt16BE(table + 16 + segments * 2 + s * 2);
      for (var c = start; c <= end && c < 0xFFFF; c++) has[String.fromCharCode(c)] = true;
    }
    return has;
  }
  throw new Error('no cmap: ' + file);
}

test('the fonts the app brings have every letter of their language', function () {
  var media = JSON.parse(read('package.json')).pebble.resources.media;
  [['TEXT_', i18n.RU], ['ZH_', i18n.ZH], ['JA_', i18n.JA]].forEach(function (pair) {
    var fonts = media.filter(function (font) { return font.name.indexOf(pair[0]) === 0; });
    assert.ok(fonts.length >= 4, pair[0]);
    var text = TEXTS.map(function (row) { return row.words[pair[1] - 1]; }).join('');
    Object.keys(i18n.STATUS[pair[1]]).forEach(function (k) { text += i18n.STATUS[pair[1]][k]; });
    for (var c = 0x20; c < 0x7F; c++) text += String.fromCharCode(c);
    fonts.forEach(function (font) {
      var has = charactersIn(font.file);
      var kept = font.characterRegex ? new RegExp(font.characterRegex) : /./;
      text.split('').forEach(function (ch) { assert.ok(has[ch] && kept.test(ch), font.name + ' lacks ' + ch); });
    });
  });
});

test('languages without a font of their own use only letters the watch has', function () {
  [i18n.DE, i18n.FR, i18n.ES].forEach(function (language) {
    var text = TEXTS.map(function (row) { return row.words[language - 1]; }).join('');
    Object.keys(i18n.STATUS[language]).forEach(function (k) { text += i18n.STATUS[language][k]; });
    assert.match(text, /^[ -~\u00A1-\u00FF]*$/);
  });
});
