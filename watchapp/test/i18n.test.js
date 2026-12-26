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
             'English', 'Русский'];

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

// The rows of TEXTS in text.h: id, English, Russian.
var TEXTS = read('src/c/text.h').split('\n').map(function (line) {
  return /^\s*X\((T_\w+),\s*"([^"]*)",\s*"([^"]*)"\)/.exec(line);
}).filter(Boolean);

test('everything on the settings page has a Russian translation, and none is left over', function () {
  var shown = shownOn(config).filter(function (t) { return NAMES.indexOf(t) < 0; });
  var words = i18n.PAGE[i18n.RU];
  shown.forEach(function (t) { assert.ok(words[t], t); });
  Object.keys(words).forEach(function (t) { assert.ok(shown.indexOf(t) >= 0, 'unused: ' + t); });
  var translated = shownOn(i18n.page(i18n.RU, config)).filter(function (t) { return NAMES.indexOf(t) < 0; });
  assert.deepEqual(translated, shown.map(function (t) { return words[t]; }));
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

test('every status the phone sends has a Russian translation that fits the watch', function () {
  var model = require('../src/pkjs/model');
  var texts = [0, 401, 403, 404, 500, 502].map(model.statusForHttp);
  read('src/pkjs/index.js').replace(/sendStatus\('([^']+)'\)/g, function (all, text) { texts.push(text); });
  assert.ok(texts.length >= 10, String(texts.length));
  var buffer = Number(/s_status_text\[(\d+)\]/.exec(read('src/c/main.c'))[1]);
  texts.forEach(function (text) {
    var ru = i18n.status(i18n.RU, text);
    assert.notEqual(ru, text);
    assert.ok(ru.length <= 30, ru);
    assert.ok(Buffer.byteLength(ru) < buffer, ru);
    assert.equal(i18n.status(i18n.EN, text), text);
  });
  assert.equal(i18n.status(i18n.RU, 'Nightscout error 502'), 'Ошибка Nightscout 502');
});

test('automatic takes the first device language there is a translation for', function () {
  assert.equal(i18n.resolve('0', ['ru-RU', 'en_US']), i18n.RU);
  assert.equal(i18n.resolve(undefined, [null, 'ru_RU']), i18n.RU);
  assert.equal(i18n.resolve('0', ['ru', undefined]), i18n.RU);
  assert.equal(i18n.resolve('0', ['en-GB', 'en_US']), i18n.EN);
  assert.equal(i18n.resolve('0', ['run', 'fr-FR']), i18n.EN);
  assert.equal(i18n.resolve('1', ['ru-RU']), i18n.EN);
  assert.equal(i18n.resolve('2', ['en-US']), i18n.RU);
});

test('the watch and the phone number the languages alike', function () {
  var header = read('src/c/text.h');
  assert.equal(Number(/LANG_EN = (\d+)/.exec(header)[1]), i18n.EN);
  assert.equal(Number(/LANG_RU = (\d+)/.exec(header)[1]), i18n.RU);
});

test('watch translations are complete and take the same values', function () {
  assert.equal(TEXTS.length, read('src/c/text.h').split(/^\s*X\(T_/m).length - 1);
  TEXTS.forEach(function (row) {
    assert.ok(row[3], row[1]);
    function values(s) { return s.replace(/%%/g, '').match(/%[a-z]/g) || []; }
    assert.deepEqual(values(row[3]), values(row[2]), row[1]);
  });
});

test('the font the app brings has every letter of the Russian text', function () {
  var media = JSON.parse(read('package.json')).pebble.resources.media;
  assert.equal(media.length, 5);
  var all = TEXTS.map(function (row) { return row[3]; });
  Object.keys(i18n.STATUS[i18n.RU]).forEach(function (k) { all.push(i18n.STATUS[i18n.RU][k]); });
  media.forEach(function (font) {
    assert.ok(fs.existsSync(path.join(ROOT, 'resources', font.file)), font.file);
    var has = new RegExp('^' + font.characterRegex + '*$');
    all.forEach(function (text) { assert.match(text, has); });
  });
});
