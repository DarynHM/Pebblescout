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
    range: { low: model.parseRangeValue(s.CFG_RANGE_LOW), high: model.parseRangeValue(s.CFG_RANGE_HIGH) },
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

// With no timers, a request Nightscout never answers is ended by the host, as an
// error this script never sees - time and again, while a face goes on showing what
// it last had. So a fetch leaves a mark until it finishes. One found at the start of
// the next request means the last never did, and that request is answered from the
// cache, under the usual age rules, before the one after it tries again.
var TRYING_KEY = CACHE_PREFIX + 'trying';
var TRYING_MAX_MS = 3 * 60 * 1000;  // older, and it says nothing about now

function markTrying(nowMs) {
  try { localStorage.setItem(TRYING_KEY, String(nowMs)); } catch (e) { /* no mark */ }
}

function clearTrying() {
  try { localStorage.setItem(TRYING_KEY, '0'); } catch (e) { /* nothing to clear */ }
}

function lastTryHung(nowMs) {
  var at = readJson(TRYING_KEY);
  return typeof at === 'number' && at > 0 && at <= nowMs && nowMs - at < TRYING_MAX_MS;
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

// The site's display unit and target range, as model.parseStatus, or null if not
// known. Configuration rather than readings, so the last answer stands if this fails.
function siteStatus(client, mark, nowMs, offline, callback) {
  var held = cached('site', mark);
  if (offline || !isDue(held, nowMs)) {
    callback(held ? held.value : null);
    return;
  }
  markTrying(nowMs);
  client.status(function (err, data) {
    var units = !err && data && data.settings && data.settings.units;
    if (typeof units !== 'string' || !units) {
      callback(held ? held.value : null);
      return;
    }
    var status = model.parseStatus(data);
    store('site', mark, status, nowMs, nowMs + STATUS_REFRESH_MS);
    callback(status);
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
function load(name, client, mark, nowMs, offline, callback) {
  var item = ITEMS[name];
  var held = cached(name, mark);
  if (offline || !isDue(held, nowMs)) {
    callback(held !== null, held ? held.value : null);
    return;
  }
  markTrying(nowMs);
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

function options(request, mmol, range) {
  return {
    nowSec: Math.floor(Date.now() / 1000), mmol: mmol, range: range, formatTime: formatTime,
    requested: Array.isArray(request.properties) ? request.properties : null,
    iconPixelSize: request.iconPixelSize,
  };
}

// Nothing to offer. Normally an error; but a face showing the trend as a picture
// would go on showing its last arrow, so it is given the one that says "none".
function unavailable(request, respond) {
  if (request.item === 'reading' && request.iconPixelSize) {
    respond.data(readings.readingEnvelope(null, options(request, null, null)));
    return;
  }
  respond.error('PLUGIN_UNAVAILABLE');
}

function answer(request, respond) {
  var name = request.item;
  if (request.category !== CATEGORY || !Object.prototype.hasOwnProperty.call(ITEMS, name)) {
    respond.error('INVALID_REQUEST');
    return;
  }
  var cfg = settings();
  if (!cfg.url) {
    unavailable(request, respond);
    return;
  }

  var nowMs = Date.now();
  var offline = lastTryHung(nowMs);
  clearTrying();
  var mark = siteMark(cfg);
  var client = new nightscout.Client(cfg.url, cfg.token, fetchJson);
  var status = null;
  var known = false;
  var value = null;
  var pending = 2;

  function ready() {
    if (--pending > 0) return;
    clearTrying();
    if (!known) {
      unavailable(request, respond);
      return;
    }
    // Judged by the clock now, not when the request began.
    var mmol = cfg.mmolOverride !== null ? cfg.mmolOverride : (status ? status.mmol : null);
    respond.data(ITEMS[name].envelope(value, options(request, mmol, model.resolveRange(cfg.range, status))));
  }

  load(name, client, mark, nowMs, offline, guarded(respond, function (ok, loaded) {
    known = ok;
    value = loaded;
    ready();
  }));
  if (cfg.mmolOverride !== null && model.resolveRange(cfg.range, null).low !== null) {
    ready();  // nothing of the site's is needed
  } else {
    siteStatus(client, mark, nowMs, offline, guarded(respond, function (site) {
      status = site;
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
