// Tests for src/pkjs/index.js and nightscout.js together: polling, pull to
// refresh, and recovery from anything that fails to answer. Runs the real
// scripts against a fake clock, a fake XHR limited to 6 connections like a
// WebView's, and a fake Pebble. No real data or network.

var test = require('node:test');
var assert = require('node:assert/strict');
var fs = require('fs');
var path = require('path');
var vm = require('vm');

var SRC = path.join(__dirname, '..', 'src', 'pkjs');
var T0 = Date.parse('2026-11-30T12:00:00Z');
var FIVE_MIN = 5 * 60 * 1000;

// A reading that changes every five minutes: 100, 101, ...
function bgNow(w) { return 100 + Math.floor((w.now - T0) / FIVE_MIN); }

function bodyFor(url, w) {
  if (/entries/.test(url)) {
    return [{ type: 'sgv', sgv: bgNow(w), date: T0 + (bgNow(w) - 100) * FIVE_MIN, direction: 'Flat' }];
  }
  if (/Site%20Change/.test(url)) return [{ eventType: 'Site Change', created_at: '2026-11-29T12:00:00Z' }];
  if (/\/status\.json/.test(url)) return { settings: { units: 'mmol' } };
  return [];
}

// opts.reply(url, w) -> { ms, status, body }; opts.ack(w, ok, fail, n) answers
// the nth sendAppMessage; opts.throwOn(url, w) makes send() throw.
function world(opts) {
  opts = opts || {};
  var w = { now: T0, timers: [], nextId: 1, sent: [], urls: [], active: 0, waiting: [], handlers: {}, frozen: false };
  var reply = opts.reply || function (url) { return { ms: 300, body: bodyFor(url, w) }; };
  var ack = opts.ack || function (_w, ok) { w.setTimeout(ok, 100); };

  w.setTimeout = function (fn, ms) {
    var t = { id: w.nextId++, at: w.now + (ms || 0), fn: fn };
    w.timers.push(t);
    return t.id;
  };
  w.clearTimeout = function (id) { w.timers = w.timers.filter(function (t) { return t.id !== id; }); };
  w.run = function (ms) {
    var end = w.now + ms;
    for (;;) {
      w.timers.sort(function (a, b) { return a.at - b.at || a.id - b.id; });
      if (!w.timers.length || w.timers[0].at > end) break;
      var t = w.timers.shift();
      w.now = Math.max(w.now, t.at);
      t.fn();
    }
    w.now = end;
  };

  function FakeDate() { return new (Function.prototype.bind.apply(Date, [null].concat(arguments.length ? [].slice.call(arguments) : [w.now])))(); }
  FakeDate.now = function () { return w.now; };
  FakeDate.parse = Date.parse;
  FakeDate.UTC = Date.UTC;

  function pump() {
    while (w.active < 6 && w.waiting.length) {
      (function (x) {
        if (x.aborted) return;
        w.active++;
        x.live = true;
        var r = reply(x.url, w);
        x.timer = w.setTimeout(function () {
          x.live = false;
          w.active--;
          x.readyState = 4;
          x.status = r.status || 200;
          x.responseText = r.text !== undefined ? r.text : JSON.stringify(r.body);
          pump();
          x.onreadystatechange();
        }, r.ms);
      })(w.waiting.shift());
    }
  }
  function XHR() {}
  XHR.prototype.open = function (method, url) { this.url = url; };
  XHR.prototype.setRequestHeader = function () {};
  XHR.prototype.send = function () {
    w.urls.push(this.url);
    if (opts.throwOn && opts.throwOn(this.url, w)) throw new Error('could not start');
    w.waiting.push(this);
    pump();
  };
  XHR.prototype.abort = function () {
    this.aborted = true;
    if (!this.live) return;
    this.live = false;
    w.active--;
    w.clearTimeout(this.timer);
    pump();
  };

  var ctx = vm.createContext({
    Date: FakeDate, XMLHttpRequest: XHR, setTimeout: w.setTimeout, clearTimeout: w.clearTimeout,
    console: { log: function () {} },
    localStorage: { getItem: function () {
      var s = { CFG_NS_URL: w.url || 'https://ns.example', CFG_RANGE_LOW: w.low, CFG_RANGE_HIGH: w.high };
      Object.keys(w.saved || {}).forEach(function (k) { s[k] = w.saved[k]; });
      return JSON.stringify(s);
    }, setItem: function () {} },
    Pebble: {
      addEventListener: function (name, fn) { w.handlers[name] = fn; },
      openURL: function () {},
      permissions: opts.permissions,
      refreshSources: opts.refreshSources,
      sendAppMessage: function (dict, ok, fail) {
        w.sent.push({ at: w.now - T0, dict: dict, bg: dict.BG_MGDL, status: dict.STATUS_TEXT });
        ack(w, ok, fail, w.sent.length);
      },
    },
  });
  var cache = {};
  function load(name) {
    if (name === '@rebble/clay') return function () { return { getSettings: function () { if (w.onSave) w.onSave(); return {}; } }; };
    if (name === 'message_keys') return { REQUEST: 16, REFRESH_ID: 60, CFG_NS_URL: 39, CFG_NS_TOKEN: 40, CFG_UNITS: 30, CFG_RANGE_LOW: 61, CFG_RANGE_HIGH: 62 };
    if (name === './config') return [];
    var file = path.join(SRC, name + '.js');
    if (!cache[file]) {
      cache[file] = { exports: {} };
      vm.runInContext('(function (module, exports, require) {' + fs.readFileSync(file, 'utf8') + '\n})', ctx)(
        cache[file], cache[file].exports, load);
    }
    return cache[file].exports;
  }
  w.model = load('./model');
  load('./index');
  w.ready = function () { w.handlers.ready(); };
  w.pull = function (id) { w.handlers.appmessage({ payload: { REQUEST: 2, REFRESH_ID: id } }); };
  w.ask = function () { w.handlers.appmessage({ payload: { REQUEST: 1 } }); };
  w.last = function () { return w.sent[w.sent.length - 1]; };
  return w;
}

test('polls send each new reading', function () {
  var w = world();
  w.ready();
  w.run(16 * 60 * 1000);
  var seen = w.sent.map(function (s) { return s.bg; }).filter(function (v, i, a) { return a.indexOf(v) === i; });
  assert.deepEqual(seen, [100, 101, 102, 103]);
});

test('a send whose callbacks never come does not stop later readings', function () {
  var w = world({ ack: function (w, ok, fail, n) { if (n !== 3) w.setTimeout(ok, 100); } });
  w.ready();
  w.run(16 * 60 * 1000);
  assert.equal(w.last().bg, 103);
});

test('a lost callback is recovered even when its timer is held back', function () {
  var lost = true;
  var w = world({ ack: function (w, ok) { if (!lost) w.setTimeout(ok, 100); } });
  w.ready();
  w.run(1000);
  assert.equal(w.sent.length, 1);
  w.timers = [];              // the WebView drops its timers
  w.now += 10 * 60 * 1000;
  lost = false;
  w.pull(7);
  w.run(5000);
  assert.equal(w.last().bg, 102);
  assert.equal(w.last().dict.REFRESH_ID, 7);
});

test('a callback that arrives after its timeout is ignored', function () {
  var w = world({ ack: function (w, ok, fail, n) { w.setTimeout(ok, n === 1 ? 8500 : 100); } });
  w.ready();
  w.run(16 * 60 * 1000);
  assert.equal(w.last().bg, 103);
});

test('a message refused three times is dropped, and the next still goes', function () {
  var w = world({ ack: function (w, ok, fail) { w.setTimeout(w.now - T0 < 60000 ? fail : ok, 50); } });
  w.ready();
  w.run(6 * 60 * 1000);
  assert.equal(w.last().bg, 101);
});

test('a request that throws as it starts does not stop polling', function () {
  var thrown = false;
  var w = world({ throwOn: function (url, w) {
    if (thrown || w.now - T0 < 250000 || !/entries/.test(url)) return false;
    thrown = true;
    return true;
  } });
  w.ready();
  w.run(16 * 60 * 1000);
  assert.equal(thrown, true);
  assert.equal(w.last().bg, 103);
});

test('an unreadable reply reports a problem and polling carries on', function () {
  var w = world({ reply: function (url, w) {
    if (/entries/.test(url) && w.now - T0 > 250000 && w.now - T0 < 320000) return { ms: 300, text: '<html>' };
    return { ms: 300, body: bodyFor(url, w) };
  } });
  w.ready();
  w.run(16 * 60 * 1000);
  assert.ok(w.sent.some(function (s) { return s.status; }));
  assert.equal(w.last().bg, 103);
});

test('a throw while building the message does not stop polling', function () {
  var w = world();
  var build = w.model.buildMessage;
  var thrown = false;
  w.model.buildMessage = function (parts) {
    if (!thrown && w.now - T0 > 250000) {
      thrown = true;
      throw new Error('unexpected data');
    }
    return build(parts);
  };
  w.ready();
  // The old code let the throw escape from a timer; that is the failure here,
  // not a reason to stop the clock.
  for (var i = 0; i < 16 * 60; i++) {
    try { w.run(1000); } catch (e) { /* escaped */ }
  }
  assert.equal(thrown, true);
  assert.equal(w.last().bg, 103);
});

test('a pull is answered with its id and a reading fetched after it', function () {
  var w = world();
  w.ready();
  w.run(2 * FIVE_MIN + 100);   // a reading has just appeared, not yet polled
  assert.equal(w.last().bg, 101);
  w.pull(42);
  w.run(2000);
  assert.equal(w.last().bg, 102);
  assert.equal(w.last().dict.REFRESH_ID, 42);
});

test('a pull during a fetch replaces it, so it cannot get the older reading', function () {
  var w = world({ reply: function (url, w) { return { ms: 4000, body: bodyFor(url, w) }; } });
  w.ready();
  w.run(FIVE_MIN - 2000);
  var before = w.sent.length;
  w.ask();                    // starts a fetch that will read 100
  w.run(3000);                // 101 exists from here
  w.pull(5);
  w.run(10000);
  var answers = w.sent.slice(before).filter(function (s) { return s.dict.REFRESH_ID === 5; });
  assert.ok(answers.length >= 1);
  assert.deepEqual(answers.map(function (s) { return s.bg; }).filter(function (b) { return b !== 101; }), []);
});

test('the watch repeating a pull does not start more fetches', function () {
  var w = world({ reply: function (url, w) { return { ms: 2000, body: bodyFor(url, w) }; } });
  w.ready();
  w.run(60000);
  var entries = function () { return w.urls.filter(function (u) { return /entries/.test(u); }).length; };
  var before = entries();
  w.pull(9);
  w.run(1500);
  w.pull(9);                  // still fetching
  w.run(4000);
  w.pull(9);                  // answered, but the watch missed it
  w.run(2000);
  assert.equal(entries() - before, 1);
  assert.equal(w.last().dict.REFRESH_ID, 9);
});

test('slow side requests do not hold the reading back', function () {
  var w = world({ reply: function (url, w) { return { ms: /treatments/.test(url) ? 14000 : 300, body: bodyFor(url, w) }; } });
  w.ready();
  w.run(60000);
  var from = w.sent.length;
  var at = w.now - T0;
  w.pull(3);
  w.run(30000);
  var first = w.sent.slice(from).filter(function (s) { return s.dict.REFRESH_ID === 3; })[0];
  assert.ok(first.at - at <= 9000, 'answered after ' + (first.at - at) + ' ms');
});

test('Nightscout not answering is reported before the watch gives up at 25 s', function () {
  var dead = false;
  var w = world({ reply: function (url, w) { return { ms: dead ? 1e9 : 300, body: bodyFor(url, w) }; } });
  w.ready();
  w.run(60000);
  dead = true;
  var at = w.now - T0;
  w.pull(8);
  w.run(24000);
  assert.ok(w.last().status);
  assert.equal(w.last().dict.REFRESH_ID, 8);
  assert.ok(w.last().at - at < 24000);
  dead = false;
  w.run(3 * 60 * 1000);
  assert.ok(w.last().bg);     // and it recovers by itself
});

test('ages follow the first reading rather than delaying it', function () {
  var w = world();
  w.ready();
  w.run(5000);
  assert.equal('CAGE_EPOCH' in w.sent[0].dict, false);
  assert.equal(w.last().dict.CAGE_EPOCH, Date.parse('2026-11-29T12:00:00Z') / 1000);
  assert.equal(w.last().bg, 100);
});

test('changing the site mid-fetch discards the old server\'s answer', function () {
  var w = world({ reply: function (url, w) {
    return { ms: 3000, body: /old\.example/.test(url) && /entries/.test(url)
      ? [{ type: 'sgv', sgv: 300, date: T0, direction: 'Flat' }] : bodyFor(url, w) };
  } });
  w.url = 'https://old.example';
  w.ready();
  w.run(1000);
  // Clay saves while the page closes, so the new URL is seen part-way through.
  var get = w.handlers.webviewclosed;
  var first = true;
  Object.defineProperty(w, 'url', { get: function () { var u = first ? 'https://old.example' : 'https://new.example'; first = false; return u; } });
  get({ response: '{}' });
  w.run(20000);
  assert.ok(w.sent.length > 0);
  assert.equal(w.sent.filter(function (s) { return s.bg === 300; }).length, 0);
  assert.equal(w.last().bg, 100);
});

test('an HTTP error is reported as that, with no question of permission', function () {
  var asked = [];
  var w = world({
    reply: function () { return { ms: 100, status: 500, body: {} }; },
    permissions: { query: function (p) {
      asked.push(p);
      return { then: function (ok) { ok('prompt'); } };
    } },
  });
  w.ready();
  w.run(2000);
  assert.equal(w.last().status, 'Nightscout error 500');
  assert.deepEqual(asked, []);     // an HTTP answer means the site was reached
});

test('only a request that never got through asks about permission', function () {
  var asked = [];
  var state = 'prompt';
  var w = world({
    throwOn: function () { return true; },
    permissions: { query: function (p) {
      asked.push(p);
      return { then: function (ok) { ok(state); } };
    } },
  });
  w.ready();
  w.run(2000);
  assert.deepEqual(asked, ['Internet/ns.example']);
  assert.equal(w.last().status, 'Allow site in Pebble app');
  assert.ok(Buffer.byteLength(w.last().status) <= 31);   // the watch's buffer
  state = 'granted';
  w.run(61000);
  assert.equal(w.last().status, 'Nightscout unreachable');
});

test('a permission answer that arrives after data is dropped', function () {
  var answer = null;
  var down = true;
  var w = world({
    throwOn: function () { return down; },
    permissions: { query: function () { return { then: function (ok) { answer = ok; } }; } },
  });
  w.ready();
  w.run(2000);
  down = false;
  w.run(61000);
  assert.ok(w.last().bg);
  var sent = w.sent.length;
  answer('denied');
  w.run(2000);
  assert.equal(w.sent.length, sent);
});

test('which permission a site needs', function () {
  var f = require('../src/pkjs/nightscout').permissionFor;
  assert.equal(f('https://My-Site.example.com:8443/path'), 'Internet/my-site.example.com');
  assert.equal(f('https://user:pw@ns.example'), 'Internet/ns.example');
  ['http://192.168.1.5:1337', 'http://10.0.0.2', 'http://172.16.0.1', 'http://172.31.9.9', 'http://nas.local',
   'http://localhost', 'http://100.64.0.1'].forEach(function (u) { assert.equal(f(u), 'LocalNetwork', u); });
  ['http://172.32.0.1', 'http://11.0.0.1', 'https://10.example.com', 'https://local.example'].forEach(function (u) {
    assert.ok(/^Internet\//.test(f(u)), u);
  });
  assert.equal(f(''), null);
});

test('a new range reaches the watch at once, as its ends and never as typed', function () {
  var w = world();
  w.ready();
  w.run(5000);
  assert.deepEqual([w.last().dict.LOW_MGDL, w.last().dict.HIGH_MGDL], [90, 162]);   // the site has none
  var from = w.sent.length;
  w.onSave = function () { w.low = '4.5'; w.saved = { CFG_UNITS: '2', CFG_NS_TOKEN: 'secret' }; };
  w.handlers.webviewclosed({ response: '{}' });
  w.run(5000);
  var settings = w.sent[from].dict;
  assert.deepEqual(plain(settings), { CFG_UNITS: 2, CFG_LANGUAGE: 1 });
  assert.deepEqual([w.last().dict.LOW_MGDL, w.last().dict.HIGH_MGDL], [81, 162]);
});

// Without the prototype of the context it was made in, which deepEqual minds.
function plain(o) { return JSON.parse(JSON.stringify(o)); }

function settingsSent(w) {
  return w.sent.filter(function (s) { return 'CFG_SHOW_PUMP' in s.dict; });
}

test('saved settings go to the watch at every start, ahead of the reading', function () {
  var w = world();
  w.saved = { CFG_SHOW_PUMP: false, CFG_SHOW_TIME: true, CFG_UNITS: '1', CFG_COLOR_LOW: 0xFF0000, CFG_NS_TOKEN: 'secret' };
  w.ready();
  w.run(5000);
  assert.deepEqual(plain(w.sent[0].dict), { CFG_SHOW_PUMP: 0, CFG_SHOW_TIME: 1, CFG_UNITS: 1, CFG_COLOR_LOW: 0xFF0000, CFG_LANGUAGE: 1 });
  assert.equal(w.last().bg, 100);
  w.ask();
  w.run(5000);
  assert.equal(settingsSent(w).length, 1);   // acknowledged, so not repeated
});

test('nothing is sent as settings before any are saved', function () {
  var w = world();
  w.ready();
  w.run(5000);
  assert.ok(w.sent.every(function (s) { return s.bg || s.status; }));
});

test('settings saved while the watchapp is closed arrive when it next asks', function () {
  var open = true;
  var w = world({ ack: function (w, ok, fail) { w.setTimeout(open ? ok : fail, 50); } });
  w.ready();
  w.run(5000);
  open = false;
  w.onSave = function () { w.saved = { CFG_SHOW_PUMP: false }; };
  w.handlers.webviewclosed({ response: '{}' });
  w.run(30000);
  var tried = settingsSent(w).length;
  assert.equal(tried, 3);
  open = true;
  w.ask();
  w.run(5000);
  assert.equal(settingsSent(w).length, tried + 1);
  w.ask();
  w.run(5000);
  assert.equal(settingsSent(w).length, tried + 1);
});

test('settings that do not get through do not hold the reading back', function () {
  var w = world({ ack: function (w, ok) { if (!('CFG_SHOW_PUMP' in w.last().dict)) w.setTimeout(ok, 100); } });
  w.saved = { CFG_SHOW_PUMP: false };
  w.ready();
  w.run(12000);
  assert.ok(w.sent.some(function (s) { return s.bg === 100 && s.at < 10000; }));
});

test('every display setting on the page is one the watch is sent', function () {
  var phoneOnly = ['CFG_NS_URL', 'CFG_NS_TOKEN', 'CFG_RANGE_LOW', 'CFG_RANGE_HIGH'];
  var keys = [];
  (function collect(items) {
    items.forEach(function (item) {
      if (item.messageKey) keys.push(item.messageKey);
      if (item.items) collect(item.items);
    });
  })(require('../src/pkjs/config'));
  var w = world();
  w.saved = {};
  keys.forEach(function (k) { w.saved[k] = phoneOnly.indexOf(k) >= 0 ? 'https://ns.example' : 1; });
  w.ready();
  w.run(1000);
  assert.deepEqual(Object.keys(w.sent[0].dict).sort(),
                   keys.filter(function (k) { return phoneOnly.indexOf(k) < 0; }).sort());
});

// The settings page's own script, given Clay's interface.
function settingsPage(values) {
  var built = null;
  var items = {};
  Object.keys(values).forEach(function (key) {
    var listeners = [];
    items[key] = {
      disabled: false,
      get: function () { return values[key]; },
      set: function (v) { values[key] = v; listeners.forEach(function (f) { f(); }); },
      on: function (event, f) { assert.equal(event, 'change'); listeners.push(f); },
      enable: function () { this.disabled = false; },
      disable: function () { this.disabled = true; },
    };
  });
  // As Clay does it: the function crosses as text, with nothing around it.
  var fn = vm.runInNewContext('(' + require('../src/pkjs/clay-custom').toString() + ')');
  fn.call({
    EVENTS: { AFTER_BUILD: 'AFTER_BUILD' },
    on: function (event, f) { assert.equal(event, 'AFTER_BUILD'); built = f; },
    getItemByMessageKey: function (key) { return items[key]; },
  });
  built();
  return items;
}

test('graph options are disabled while the graph is off, and keep their values', function () {
  var keys = ['CFG_SHOW_INSULIN', 'CFG_SHOW_BOLUSES', 'CFG_SHOW_PREDICTIONS', 'CFG_GRAPH_LINE', 'CFG_GRAPH_RIM'];
  var values = { CFG_SHOW_GRAPH: false, CFG_SHOW_INSULIN: true, CFG_SHOW_BOLUSES: false, CFG_SHOW_PREDICTIONS: true, CFG_GRAPH_LINE: true, CFG_GRAPH_RIM: false, CFG_SHOW_TIME: true };
  var items = settingsPage(values);
  function disabled() { return keys.map(function (k) { return items[k].disabled; }); }
  assert.deepEqual(disabled(), [true, true, true, true, true]);
  items.CFG_SHOW_GRAPH.set(true);
  assert.deepEqual(disabled(), [false, false, false, false, false]);
  items.CFG_SHOW_GRAPH.set(false);
  assert.deepEqual(disabled(), [true, true, true, true, true]);
  assert.equal(items.CFG_SHOW_TIME.disabled, false);
  assert.deepEqual(values, { CFG_SHOW_GRAPH: false, CFG_SHOW_INSULIN: true, CFG_SHOW_BOLUSES: false, CFG_SHOW_PREDICTIONS: true, CFG_GRAPH_LINE: true, CFG_GRAPH_RIM: false, CFG_SHOW_TIME: true });
  var config = fs.readFileSync(path.join(SRC, 'config.js'), 'utf8');
  keys.concat('CFG_SHOW_GRAPH').forEach(function (k) { assert.ok(config.indexOf("'" + k + "'") > 0, k); });
});

test('the settings page works on a rectangular watch, which has no rim option', function () {
  var items = settingsPage({ CFG_SHOW_GRAPH: false, CFG_SHOW_INSULIN: true, CFG_SHOW_BOLUSES: true, CFG_SHOW_PREDICTIONS: true, CFG_GRAPH_LINE: false });
  assert.equal(items.CFG_GRAPH_LINE.disabled, true);
  items.CFG_SHOW_GRAPH.set(true);
  assert.equal(items.CFG_GRAPH_LINE.disabled, false);
});

test('a screen picked twice on the settings page swaps places, and None hides one', function () {
  var values = { CFG_SHOW_GRAPH: true, CFG_SCREEN_1: '1', CFG_SCREEN_2: '2', CFG_SCREEN_3: '3', CFG_SCREEN_4: '4' };
  var items = settingsPage(values);
  function order() { return [1, 2, 3, 4].map(function (n) { return values['CFG_SCREEN_' + n]; }).join(''); }
  items.CFG_SCREEN_1.set('4');
  assert.equal(order(), '4231');
  items.CFG_SCREEN_3.set('0');
  items.CFG_SCREEN_2.set('0');
  assert.equal(order(), '4001', 'two positions may both be empty');
  items.CFG_SCREEN_2.set('4');
  assert.equal(order(), '0401', 'moved into an empty position, it leaves the old one empty');
  items.CFG_SCREEN_1.set('3');
  assert.equal(order(), '3401', 'a hidden screen can be brought back');
});

test('the screens offered are the ones the watch knows, by the same numbers', function () {
  var c = fs.readFileSync(path.join(SRC, '..', 'c', 'main.c'), 'utf8');
  assert.ok(c.indexOf('SCREEN_NONE = 0, SCREEN_DETAILS, SCREEN_BOLUS, SCREEN_CARBS, SCREEN_READINGS, SCREEN_IDS') > 0);
  require('../src/pkjs/config').forEach(function (section) {
    (section.items || []).forEach(function (item) {
      if (!/^CFG_SCREEN_/.test(item.messageKey || '')) return;
      var offered = item.options.map(function (o) { return o.label + o.value; });
      var lists = ['Insulin2', 'Carbs3', 'Readings4', 'None0'];
      assert.deepEqual(offered, /ROUND/.test(item.messageKey) ? lists : ['Information1'].concat(lists));
    });
  });
});

test('the screen order reaches the watch as numbers, hidden positions included', function () {
  var w = world();
  w.saved = { CFG_SCREEN_1: '4', CFG_SCREEN_2: '0', CFG_ONE_PAGE: true };
  w.ready();
  w.run(1000);
  assert.deepEqual(Object.assign({}, w.sent[0].dict), { CFG_SCREEN_1: 4, CFG_SCREEN_2: 0, CFG_ONE_PAGE: 1, CFG_LANGUAGE: 1 });
});

// The page as the phone opens it: the real Clay, given what index.js gives it.
function openedPage(watch, stored) {
  var handlers = {};
  var page = {};
  var store = { 'clay-settings': JSON.stringify(stored || {}) };
  function FakeClay(config) {
    this.meta = { activeWatchInfo: null };
    this.config = config;
    this.generateUrl = function () { page.config = this.config; page.watch = this.meta.activeWatchInfo; return ''; };
    this.getSettings = function (response) { store['clay-settings'] = response; return {}; };
  }
  var ctx = vm.createContext({
    Date: Date, setTimeout: function () { return 0; }, clearTimeout: function () {}, console: { log: function () {} },
    localStorage: { getItem: function (k) { return store[k]; }, setItem: function (k, v) { store[k] = v; } },
    Pebble: {
      addEventListener: function (name, fn) { handlers[name] = fn; },
      openURL: function () {}, sendAppMessage: function () {},
      getActiveWatchInfo: function () { return watch; },
    },
  });
  function load(name) {
    if (name === '@rebble/clay') return FakeClay;
    if (name === 'message_keys') return {};
    if (name === './config') return require('../src/pkjs/config');
    var m = { exports: {} };
    vm.runInContext('(function (module, exports, require) {' + fs.readFileSync(path.join(SRC, name + '.js'), 'utf8') + '\n})', ctx)(m, m.exports, load);
    return m.exports;
  }
  load('./index');
  handlers.showConfiguration();
  var round = page.watch.platform === 'gabbro';
  page.defaults = {};
  (function collect(items) {
    items.forEach(function (item) {
      if (item.items) return collect(item.items);
      var c = item.capabilities;
      assert.ok(!c || c[0] === 'ROUND' || c[0] === 'NOT_ROUND', String(c));
      if (item.messageKey && (!c || (c[0] === 'ROUND') === round)) page.defaults[item.messageKey] = item.defaultValue;
    });
  })(page.config);
  page.save = function (values) {
    handlers.webviewclosed({ response: JSON.stringify(values) });
    return JSON.parse(store['clay-settings']);
  };
  return page;
}

test('each watch gets the settings that apply to it, with the line on by default only on round', function () {
  var round = openedPage({ platform: 'gabbro', firmware: { major: 4, minor: 0 } }).defaults;
  var time2 = openedPage({ platform: 'emery', firmware: { major: 4, minor: 0 } }).defaults;
  assert.equal(round.CFG_GRAPH_LINE_ROUND, true);
  assert.equal(round.CFG_GRAPH_RIM, false);
  assert.ok(!('CFG_GRAPH_LINE' in round));
  assert.equal(time2.CFG_GRAPH_LINE, false);
  assert.ok(!('CFG_GRAPH_RIM' in time2) && !('CFG_GRAPH_LINE_ROUND' in time2));
  // The Information screen, and so a fourth position, is the Time 2's alone.
  assert.deepEqual([time2.CFG_SCREEN_1, time2.CFG_SCREEN_2, time2.CFG_SCREEN_3, time2.CFG_SCREEN_4], ['1', '2', '3', '4']);
  assert.deepEqual([round.CFG_SCREEN_ROUND_1, round.CFG_SCREEN_ROUND_2, round.CFG_SCREEN_ROUND_3], ['2', '3', '4']);
  assert.ok(!('CFG_SCREEN_1' in round) && !('CFG_SCREEN_ROUND_1' in time2));
  // Everything else is on both pages, and with no watch known the page still opens.
  assert.equal(Object.keys(round).length, Object.keys(time2).length);
  assert.deepEqual(openedPage(null).defaults, time2);
});

test('the beta warning is on the page of a round watch only', function () {
  var warnings = require('../src/pkjs/config').filter(function (item) {
    return item.items && item.items[0].defaultValue === 'Beta on Round 2';
  });
  assert.equal(warnings.length, 1);
  assert.deepEqual(warnings[0].capabilities, ['ROUND']);
});

test('saving on one watch keeps what was saved for the other', function () {
  var page = openedPage({ platform: 'emery', firmware: { major: 4, minor: 0 } }, { CFG_GRAPH_LINE_ROUND: false, CFG_GRAPH_RIM: true, CFG_GRAPH_LINE: false });
  assert.deepEqual(page.save({ CFG_GRAPH_LINE: true }), { CFG_GRAPH_LINE: true, CFG_GRAPH_LINE_ROUND: false, CFG_GRAPH_RIM: true });
});

test('the settings page has no more than three sentences on it, in any language', function () {
  var i18n = require('../src/pkjs/i18n');
  [1, 2, 3, 4, 5, 6, 7].forEach(function (language) {
  var text = [];
  (function collect(items) {
    items.forEach(function (item) {
      if (item.type === 'text') text.push(item.defaultValue);
      if (item.description) text.push(item.description);
      if (item.items) collect(item.items);
    });
  })(i18n.page(language, require('../src/pkjs/config')));
  var sentences = text.join(' ').split(/[.!?](?:\s|$)|。/).filter(function (x) { return x.trim(); });
  assert.ok(sentences.length <= 3, sentences.length + ': ' + sentences.join(' | '));
  });
});

test('on a Russian phone the page, the watch and its problem reports are in Russian', function () {
  var ru = { platform: 'emery', firmware: { major: 4, minor: 0 }, language: 'ru_RU' };
  assert.match(JSON.stringify(openedPage(ru).config), /Сохранить/);
  assert.match(JSON.stringify(openedPage(ru, { CFG_LANGUAGE: '1' }).config), /Save settings/);
  var w = world({ reply: function () { return { ms: 300, status: 401, body: {} }; } });
  w.saved = { CFG_LANGUAGE: '2' };
  w.ready();
  w.run(5000);
  assert.equal(w.sent[0].dict.CFG_LANGUAGE, 2);
  assert.equal(w.last().status, 'Ошибка 401: проверьте токен');
});
