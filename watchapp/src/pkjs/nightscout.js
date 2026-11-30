// Nightscout REST client for PebblNS.
//
// Read-only, API v1 only: v1 is what every Nightscout version still serves,
// and a read-only access token passed as `?token=` is enough for every
// endpoint used here. ES5 throughout.

var model = require('./model');

var TIMEOUT_MS = 15000;

// History window: the 24 five-minute buckets the watch draws plus one step of
// slack, so the oldest bucket is never empty just because of rounding.
var WINDOW_SEC = model.HISTORY_BUCKETS * model.STEP_SEC + model.STEP_SEC;

// How far back to look for the last careportal event of a type. Explicit,
// because some Nightscout versions apply a short default date window to an
// unfiltered treatments query; long enough for any consumable's lifetime.
var EVENT_LOOKBACK_SEC = 60 * 24 * 3600;

// The bolus and carb lists cover the last day.
var LIST_LOOKBACK_SEC = 24 * 3600;

// Normalises what a user types into the config page: trims it, adds https://
// when no scheme was given, and strips trailing slashes and a pasted /api path.
function normaliseBaseUrl(raw) {
  var url = String(raw || '').replace(/^\s+|\s+$/g, '');
  if (!url) return '';
  if (!/^https?:\/\//i.test(url)) url = 'https://' + url;
  url = url.replace(/\/+$/, '').replace(/\/api(\/v\d)?$/i, '');
  return url;
}

function buildUrl(base, token, path, query) {
  var parts = [];
  for (var key in query) {
    if (Object.prototype.hasOwnProperty.call(query, key)) {
      parts.push(encodeURIComponent(key) + '=' + encodeURIComponent(query[key]));
    }
  }
  if (token) parts.push('token=' + encodeURIComponent(token));
  return base + path + (parts.length ? '?' + parts.join('&') : '');
}

// GETs JSON. Calls back (err, data) exactly once; err is { status } with status
// 0 for a network failure, a timeout or a request that could not be started.
// Returns a function that cancels the request without calling back. Never logs
// the URL, which carries the token.
function getJson(url, callback) {
  var done = false;
  var xhr = null;
  var timer = null;

  function settle(err, data) {
    if (done) return;
    done = true;
    clearTimeout(timer);
    callback(err, data);
  }

  function abort() {
    try { if (xhr) xhr.abort(); } catch (e) { /* already finished */ }
  }

  timer = setTimeout(function () {
    settle({ status: 0 });
    abort();
  }, TIMEOUT_MS);

  try {
    xhr = new XMLHttpRequest();
    xhr.onreadystatechange = function () {
      if (xhr.readyState !== 4 || done) return;
      if (xhr.status < 200 || xhr.status >= 300) {
        settle({ status: xhr.status });
        return;
      }
      var data;
      try {
        data = JSON.parse(xhr.responseText);
      } catch (e) {
        settle({ status: -1 });
        return;
      }
      settle(null, data);
    };
    xhr.open('GET', url, true);
    xhr.setRequestHeader('Accept', 'application/json');
    xhr.send();
  } catch (e) {
    // Reported like any other failure, and not before the caller has finished
    // starting its other requests.
    setTimeout(function () { settle({ status: 0 }); }, 0);
  }

  return function () {
    if (done) return;
    done = true;
    clearTimeout(timer);
    abort();
  };
}

function Client(baseUrl, token) {
  this.base = normaliseBaseUrl(baseUrl);
  this.token = token ? String(token).replace(/^\s+|\s+$/g, '') : '';
}

Client.prototype.get = function (path, query, callback) {
  return getJson(buildUrl(this.base, this.token, path, query), callback);
};

Client.prototype.status = function (callback) {
  return this.get('/api/v1/status.json', {}, callback);
};

Client.prototype.entries = function (nowSec, callback) {
  return this.get('/api/v1/entries/sgv.json', {
    'find[date][$gte]': (nowSec - WINDOW_SEC) * 1000,
    count: 100,
  }, callback);
};

Client.prototype.deviceStatus = function (nowSec, callback) {
  return this.get('/api/v1/devicestatus.json', {
    'find[created_at][$gte]': new Date((nowSec - WINDOW_SEC) * 1000).toISOString(),
    count: 60,
  }, callback);
};

Client.prototype.treatments = function (nowSec, callback) {
  return this.get('/api/v1/treatments.json', {
    'find[created_at][$gte]': new Date((nowSec - WINDOW_SEC) * 1000).toISOString(),
    count: 200,
  }, callback);
};

// The newest treatment of one careportal event type ("Site Change"), as a
// one-element array, or an empty one when there is none in the lookback.
Client.prototype.lastEvent = function (eventType, nowSec, callback) {
  return this.get('/api/v1/treatments.json', {
    'find[eventType]': eventType,
    'find[created_at][$gte]': new Date((nowSec - EVENT_LOOKBACK_SEC) * 1000).toISOString(),
    count: 1,
  }, callback);
};

// Every insulin entry in the last day, SMBs included, newest first (the
// treatments default sort). insulin and carbs are typed numeric in
// Nightscout's query coercion, so $gt compares numbers. The count only needs
// to cover the watch's list plus duplicates from a second uploader.
Client.prototype.recentBoluses = function (nowSec, callback) {
  return this.get('/api/v1/treatments.json', {
    'find[insulin][$gt]': 0,
    'find[created_at][$gte]': new Date((nowSec - LIST_LOOKBACK_SEC) * 1000).toISOString(),
    count: 40,
  }, callback);
};

Client.prototype.recentCarbs = function (nowSec, callback) {
  return this.get('/api/v1/treatments.json', {
    'find[carbs][$gt]': 0,
    'find[created_at][$gte]': new Date((nowSec - LIST_LOOKBACK_SEC) * 1000).toISOString(),
    count: 30,
  }, callback);
};

module.exports = {
  Client: Client,
  normaliseBaseUrl: normaliseBaseUrl,
  buildUrl: buildUrl,
};
