// Pebblescout as a Pebble plugin: lets other watchfaces show its readings, whether or
// not the watchapp is open. Runs on the phone, started afresh for each request, so
// nothing is kept in variables between them.
//
// Bundled with model.js, nightscout.js and readings.js into one script by
// tools/bundle_plugin.py; a plugin has no require of its own. It has fetch and the
// app's localStorage, which is where the watchapp's settings page keeps the site
// URL and token. Read-only: it offers no actions.
//
// Never log or return an error object or a URL: the URL carries the token.

var model = require('../pkjs/model');
var nightscout = require('../pkjs/nightscout');
var readings = require('./readings');

var CATEGORY = 'glucose';
// All requests run side by side, so this bounds the whole answer.
var REQUEST_TIMEOUT_MS = 10 * 1000;
var STATUS_REFRESH_MS = 30 * 60 * 1000;
var RETRY_MS = 60 * 1000;
var CACHE_PREFIX = 'plugin-cache-';

// ---------------------------------------------------------------------------
// Settings and cache
// ---------------------------------------------------------------------------

function readJson(key) {
  try {
    return JSON.parse(localStorage.getItem(key));
  } catch (e) {
    return null;
  }
}

function settings() {
  var s = readJson('clay-settings') || {};
  var units = parseInt(s.CFG_UNITS, 10);
  return {
    url: nightscout.normaliseBaseUrl(s.CFG_NS_URL),
    token: s.CFG_NS_TOKEN ? String(s.CFG_NS_TOKEN) : '',
    // UnitsSetting in main.c: 0 follows the site.
    mmolOverride: units === 1 ? false : (units === 2 ? true : null),
  };
}

// Marks which site and token a cached answer came from, without storing either.
function siteMark(cfg) {
  var text = cfg.url + '\n' + cfg.token;
  var h = 0x811c9dc5;
  for (var i = 0; i < text.length; i++) {
    h ^= text.charCodeAt(i);
    h = (h + ((h << 1) + (h << 4) + (h << 7) + (h << 8) + (h << 24))) >>> 0;
  }
  return h.toString(16);
}

// { at, dueAt, value } for this site, or null.
function cached(name, mark) {
  var c = readJson(CACHE_PREFIX + name);
  return c && c.mark === mark && typeof c.at === 'number' ? c : null;
}

function store(name, mark, value, nowMs, dueAt) {
  try {
    localStorage.setItem(CACHE_PREFIX + name,
                         JSON.stringify({ mark: mark, at: nowMs, dueAt: dueAt, value: value }));
  } catch (e) {
    // Only a cache: the next request fetches again.
  }
}

function isDue(entry, nowMs) {
  // A time ahead of the clock means the clock was moved back.
  return !entry || nowMs >= entry.dueAt || entry.at > nowMs;
}

// ---------------------------------------------------------------------------
// Fetching
// ---------------------------------------------------------------------------

// nightscout.Client's transport, over fetch: calls back (err, data) once.
function fetchJson(url, callback) {
  var done = false;
  var timer = null;

  function settle(err, data) {
    if (done) return;
    done = true;
    if (timer !== null) clearTimeout(timer);
    callback(err, data);
  }

  // The host times requests out itself; this only lets a slow one fall back to
  // the cache first, where a plugin has timers. The Pebble app gives it none, and
  // on Android makes them throw when so much as looked at, `typeof` included.
  try {
    timer = setTimeout(function () { settle({ status: 0 }); }, REQUEST_TIMEOUT_MS);
  } catch (e) {
    timer = null;
  }
  try {
    fetch(url, { headers: { Accept: 'application/json' } }).then(function (response) {
      if (!response.ok) {
        settle({ status: response.status });
        return;
      }
      response.json().then(function (data) { settle(null, data); },
                           function () { settle({ status: -1 }); });
    }, function () { settle({ status: 0 }); });
  } catch (e) {
    settle({ status: 0 });
  }
  return function () { done = true; };
}

// The site's display unit: true for mmol/L, false for mg/dL, null if not known.
// Configuration rather than a reading, so the last answer stands if this fails.
function siteMmol(client, mark, nowMs, callback) {
  var held = cached('status', mark);
  if (!isDue(held, nowMs)) {
    callback(held.value);
    return;
  }
  client.status(function (err, data) {
    var units = !err && data && data.settings && data.settings.units;
    if (typeof units !== 'string' || !units) {
      callback(held ? held.value : null);
      return;
    }
    var mmol = model.parseStatus(data).mmol;
    store('status', mark, mmol, nowMs, nowMs + STATUS_REFRESH_MS);
    callback(mmol);
  });
}

// What each item is fetched with, parsed by, and timed by.
var ITEMS = {
  reading: {
    fetch: function (client, nowSec, callback) { client.entries(nowSec, callback); },
    parse: model.parseEntries,
    epoch: function (entries) { return entries.bgEpoch; },
    envelope: readings.readingEnvelope,
  },
  loop: {
    fetch: function (client, nowSec, callback) { client.deviceStatus(nowSec, callback); },
    parse: model.parseDeviceStatus,
    epoch: function (ds) { return ds.loopEpoch; },
    envelope: readings.loopEnvelope,
  },
};

// Calls back (known, value): known is false only when there is nothing at all to
// go on. A failed fetch falls back to the cache, whose age readings.js judges
// exactly as it would a fresh answer's.
function load(name, client, mark, nowMs, callback) {
  var item = ITEMS[name];
  var held = cached(name, mark);
  if (!isDue(held, nowMs)) {
    callback(true, held.value);
    return;
  }
  var nowSec = Math.floor(nowMs / 1000);
  item.fetch(client, nowSec, function (err, data) {
    if (err) {
      callback(held !== null, held ? held.value : null);
      return;
    }
    var value = item.parse(data, nowSec);
    var epoch = value ? item.epoch(value) : 0;
    store(name, mark, value, nowMs,
          nowMs + (epoch > 0 ? model.nextPollDelayMs(epoch, nowMs) : RETRY_MS));
    callback(true, value);
  });
}

// ---------------------------------------------------------------------------
// Requests
// ---------------------------------------------------------------------------

// 24-hour clock in the phone's time zone; a face wanting another style has the
// timestamp beside it.
function formatTime(epoch) {
  var d = new Date(epoch * 1000);
  function two(n) { return (n < 10 ? '0' : '') + n; }
  return two(d.getHours()) + ':' + two(d.getMinutes());
}

function answer(request, respond) {
  var name = request.item;
  if (request.category !== CATEGORY || !Object.prototype.hasOwnProperty.call(ITEMS, name)) {
    respond.error('INVALID_REQUEST');
    return;
  }
  var cfg = settings();
  if (!cfg.url) {
    respond.error('PLUGIN_UNAVAILABLE');
    return;
  }

  var nowMs = Date.now();
  var mark = siteMark(cfg);
  var client = new nightscout.Client(cfg.url, cfg.token, fetchJson);
  var mmol = cfg.mmolOverride;
  var known = false;
  var value = null;
  var pending = 2;

  function ready() {
    if (--pending > 0) return;
    if (!known) {
      respond.error('PLUGIN_UNAVAILABLE');
      return;
    }
    // Judged by the clock now, not when the request began.
    respond.data(ITEMS[name].envelope(value, {
      nowSec: Math.floor(Date.now() / 1000), mmol: mmol, formatTime: formatTime,
      requested: Array.isArray(request.properties) ? request.properties : null,
    }));
  }

  load(name, client, mark, nowMs, guarded(respond, function (ok, loaded) {
    known = ok;
    value = loaded;
    ready();
  }));
  if (cfg.mmolOverride !== null) {
    ready();
  } else {
    siteMmol(client, mark, nowMs, guarded(respond, function (site) {
      mmol = site;
      ready();
    }));
  }
}

// Anything unexpected becomes a plain error. Only its kind is logged: the message
// could hold a URL.
function guarded(respond, fn) {
  return function () {
    try {
      fn.apply(null, arguments);
    } catch (e) {
      console.log('plugin failed: ' + (e && e.name));
      respond.error('UNKNOWN');
    }
  };
}

Pebble.registerSourceHandler(function (request, respond) {
  guarded(respond, answer)(request, respond);
});
