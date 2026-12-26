// Pebblescout PebbleKit JS entry point.
//
// This side is the whole data source: it polls Nightscout while the watchapp
// is open, turns the responses into the watch's wire format (model.js) and
// sends them over AppMessage. There is no companion app.
//
// PebbleKit JS only runs while the watchapp is in the foreground, which is
// exactly when there is something to update. ES5 throughout.

var Clay = require('@rebble/clay');
var clayConfig = require('./config');
var clayCustom = require('./clay-custom');
var messageKeys = require('message_keys');
var i18n = require('./i18n');
var model = require('./model');
var nightscout = require('./nightscout');

// autoHandleEvents is off so the Nightscout URL and token can be kept out of
// the AppMessage: Clay would otherwise send every messageKey to the watch,
// leaving the token in watch flash for no reason.
var clay = new Clay(clayConfig, clayCustom, { autoHandleEvents: false });

var STATUS_REFRESH_MS = 30 * 60 * 1000;
// Consumable ages move when someone logs a site or sensor change, which is
// rare; five extra requests per poll would be waste.
var AGES_REFRESH_MS = 30 * 60 * 1000;
var ERROR_RETRY_MS = 60 * 1000;
// A watch REQUEST this soon after a successful send is answered from the last
// message rather than with a new round of four HTTP requests.
var RESEND_WINDOW_MS = 20 * 1000;
// REQUEST values: 1 is the watch's routine ask, 2 a pull to refresh.
var FORCE_REQUEST = 2;
// Nothing here may wait forever, or the app stops updating until it is
// restarted. A send whose callbacks never come and a fetch that never finishes
// are both given up on - by timer, and by the clock at the next event, since a
// WebView in the background may hold its timers back.
var SEND_TIMEOUT_MS = 8 * 1000;
var FETCH_TIMEOUT_MS = 20 * 1000;  // shorter than PULL_TIMEOUT_MS in main.c
// How long a reading waits for the slower requests before it is sent without
// them. The complete message follows when they finish.
var EARLY_SEND_MS = 8 * 1000;

// ---------------------------------------------------------------------------
// Settings
// ---------------------------------------------------------------------------

// Clay keeps every saved value, by messageKey name, in localStorage on the
// phone. That is the single place the URL and token live.
function readClaySettings() {
  try {
    return JSON.parse(localStorage.getItem('clay-settings')) || {};
  } catch (e) {
    return {};
  }
}

function nsConfig() {
  var s = readClaySettings();
  return {
    url: nightscout.normaliseBaseUrl(s.CFG_NS_URL),
    token: s.CFG_NS_TOKEN ? String(s.CFG_NS_TOKEN) : '',
    range: { low: model.parseRangeValue(s.CFG_RANGE_LOW), high: model.parseRangeValue(s.CFG_RANGE_HIGH) },
  };
}

// The saved settings the watch uses. A list of what to send rather than of what
// to leave out, so the URL and token can never be on it by oversight; the range
// is not either, because the watch is sent the one it works out to.
var WATCH_TOGGLES = ['CFG_SHOW_TIME', 'CFG_SHOW_TREATMENT_ROW', 'CFG_SHOW_LOOP_ROW', 'CFG_SHOW_PUMP',
                     'CFG_SHOW_GRAPH', 'CFG_SHOW_INSULIN', 'CFG_SHOW_BOLUSES', 'CFG_SHOW_PREDICTIONS',
                     'CFG_ANIMATIONS', 'CFG_BACK_CLOSES', 'CFG_GRAPH_LINE', 'CFG_GRAPH_LINE_ROUND', 'CFG_GRAPH_RIM',
                     'CFG_ONE_PAGE'];
// Clay saves a select's value as a string ("0") and a colour as a number.
var WATCH_NUMBERS = ['CFG_UNITS', 'CFG_COLOR_LOW', 'CFG_COLOR_IN_RANGE', 'CFG_COLOR_HIGH',
                     'CFG_SCREEN_1', 'CFG_SCREEN_2', 'CFG_SCREEN_3', 'CFG_SCREEN_4',
                     'CFG_SCREEN_ROUND_1', 'CFG_SCREEN_ROUND_2', 'CFG_SCREEN_ROUND_3'];

function activeWatch() {
  try { return Pebble.getActiveWatchInfo(); } catch (e) { return null; /* not on every runtime */ }
}

// The language picked in settings, else the phone's, else the watch's.
function language() {
  var watch = activeWatch();
  return i18n.resolve(readClaySettings().CFG_LANGUAGE,
                      [typeof navigator !== 'undefined' && navigator ? navigator.language : null,
                       watch ? watch.language : null]);
}

// The settings message, or null if nothing has been saved yet: the watch then
// keeps its own defaults, which are in English.
function watchSettings() {
  var s = readClaySettings();
  var dict = {};
  var any = false;
  var i, value;
  for (i = 0; i < WATCH_TOGGLES.length; i++) {
    value = s[WATCH_TOGGLES[i]];
    if (value === undefined || value === null) continue;
    dict[WATCH_TOGGLES[i]] = value ? 1 : 0;
    any = true;
  }
  for (i = 0; i < WATCH_NUMBERS.length; i++) {
    value = parseInt(s[WATCH_NUMBERS[i]], 10);
    if (isNaN(value)) continue;
    dict[WATCH_NUMBERS[i]] = value;
    any = true;
  }
  var lang = language();
  if (any || lang !== i18n.EN) {
    dict.CFG_LANGUAGE = lang;
    any = true;
  }
  return any ? dict : null;
}

var s_unsentSettings = null;  // the settings message the watch has yet to acknowledge

// Saving can happen while the watchapp is closed or out of range, when every
// attempt fails. So the settings also go at each start, and again with the
// watch's next request for as long as it has not acknowledged them.
function sendSettings() {
  s_unsentSettings = watchSettings();
  if (s_unsentSettings) enqueue(s_unsentSettings, false);
}

function resendSettings() {
  if (!s_unsentSettings) return;
  for (var i = 0; i < s_queue.length; i++) {
    if (s_queue[i].dict === s_unsentSettings) return;
  }
  enqueue(s_unsentSettings, false);
}

Pebble.addEventListener('showConfiguration', function () {
  // The page leaves out what the watch in use has no use for, going by its shape. With
  // no watch known, Clay would fail on that, so it gets the page of a Time 2.
  var watch = activeWatch();
  clay.meta.activeWatchInfo = watch && watch.platform ? watch : { platform: 'emery', firmware: { major: 4, minor: 0 } };
  clay.config = i18n.page(language(), clayConfig);
  Pebble.openURL(clay.generateUrl());
});

Pebble.addEventListener('webviewclosed', function (e) {
  if (!e || !e.response) return;
  var before = nsConfig();
  var saved = readClaySettings();
  try {
    clay.getSettings(e.response);  // persists to localStorage, which is read below
  } catch (err) {
    console.log('could not read settings: ' + err.message);
    return;
  }
  // Clay stores only what was on the page: keep what another watch's page has saved.
  var now = readClaySettings();
  for (var key in saved) {
    if (!(key in now)) now[key] = saved[key];
  }
  localStorage.setItem('clay-settings', JSON.stringify(now));
  sendSettings();

  var after = nsConfig();
  if (after.url !== before.url || after.token !== before.token) {
    s_status = null;
    s_statusAt = 0;
    s_ages = {};
    s_agesAt = 0;
    s_agesRun++;  // ages still on their way from the old server are discarded
    s_agesBusyAt = 0;
    s_lastMessage = null;
    startFetch();  // replaces a fetch already running against the old server
  } else if (after.range.low !== before.range.low || after.range.high !== before.range.high) {
    startFetch();
  }
  // Faces showing Pebblescout's readings should not wait out their refresh interval
  // for a new site or unit. The plugin's cache needs no clearing: it is marked
  // with the site it came from.
  if (typeof Pebble.refreshSources === 'function') {
    try { Pebble.refreshSources(['glucose/reading', 'glucose/loop']); } catch (err2) { /* optional */ }
  }
});

// ---------------------------------------------------------------------------
// AppMessage send queue - one message in flight at a time
// ---------------------------------------------------------------------------

var s_queue = [];
var s_sending = null;  // the attempt in flight: { item, at, settle }

// isData marks a Nightscout snapshot: a newer one replaces a queued, unsent
// older one rather than queueing behind it.
function enqueue(dict, isData) {
  var queued = { dict: dict, isData: isData, tries: 0 };
  var replaced = false;
  if (isData) {
    for (var i = 0; i < s_queue.length && !replaced; i++) {
      if (!s_queue[i].isData || (s_sending && s_sending.item === s_queue[i])) continue;
      s_queue[i] = queued;
      replaced = true;
    }
  }
  if (!replaced) s_queue.push(queued);
  sendNext();
}

function sendNext() {
  if (s_sending) {
    if (Date.now() - s_sending.at >= SEND_TIMEOUT_MS) s_sending.settle(false);
    return;
  }
  if (!s_queue.length) return;

  var item = s_queue[0];
  var attempt = { item: item, at: Date.now(), settle: null };
  var timer = null;

  function drop() {
    var at = s_queue.indexOf(item);
    if (at >= 0) s_queue.splice(at, 1);
  }

  function supersededInQueue() {
    for (var i = 0; i < s_queue.length; i++) {
      if (s_queue[i] !== item && s_queue[i].isData) return true;
    }
    return false;
  }

  // Once per attempt: a callback that turns up after the timeout is ignored.
  attempt.settle = function (ok) {
    if (s_sending !== attempt) return;
    clearTimeout(timer);
    s_sending = null;
    if (ok) {
      if (item.dict === s_unsentSettings) s_unsentSettings = null;
      drop();
      sendNext();
      return;
    }
    item.tries++;
    if (item.tries >= 3 || (item.isData && supersededInQueue())) {
      console.log('AppMessage dropped after ' + item.tries + ' attempts');
      drop();
      sendNext();
    } else {
      if (item.dict === s_unsentSettings) {
        // A reading does not wait behind settings that are not getting through.
        drop();
        s_queue.push(item);
      }
      setTimeout(sendNext, 1000);
    }
  };

  s_sending = attempt;
  timer = setTimeout(function () { attempt.settle(false); }, SEND_TIMEOUT_MS);
  try {
    Pebble.sendAppMessage(item.dict, function () { attempt.settle(true); },
                          function () { attempt.settle(false); });
  } catch (e) {
    attempt.settle(false);
  }
}

function sendStatus(text) {
  var dict = { STATUS_TEXT: i18n.status(language(), text) };
  if (s_refreshId) dict.REFRESH_ID = s_refreshId;
  enqueue(dict, false);
}

// ---------------------------------------------------------------------------
// Fetch cycle
// ---------------------------------------------------------------------------

var s_failures = 0;  // moves on with every fetch outcome, so a late answer is dropped

// Reports a failed fetch. A site the user has not allowed fails exactly like a
// dead network, so where the Pebble app can say which, the watch is told.
function reportFailure(code) {
  var mine = ++s_failures;
  sendStatus(model.statusForHttp(code));
  if (code || !Pebble.permissions) return;
  var permission = nightscout.permissionFor(nsConfig().url);
  if (!permission) return;
  try {
    Pebble.permissions.query(permission).then(function (state) {
      if (state !== 'granted' && mine === s_failures) sendStatus('Allow site in Pebble app');
    }, function () { /* the generic status stands */ });
  } catch (e) { /* likewise */ }
}

var s_status = null;       // parsed status.json, cached
var s_statusAt = 0;
var s_ages = {};           // { cage, sage, iage, bage }: epoch of the last event, cached
var s_agesAt = 0;
var s_agesRun = 0;
var s_agesBusyAt = 0;      // when the ages lookup now running started, or 0
var s_fetch = null;        // the fetch now running, or null
var s_refreshId = 0;       // the watch's latest pull, echoed so it knows its answer
var s_pollTimer = null;
var s_lastMessage = null;
var s_lastSentAt = 0;
var s_loggedExtended = false;

function schedule(delayMs) {
  if (s_pollTimer) clearTimeout(s_pollTimer);
  s_pollTimer = setTimeout(function () {
    s_pollTimer = null;
    fetchNow();
  }, delayMs);
}

function fetchRunning() {
  return s_fetch !== null && Date.now() - s_fetch.startedAt < FETCH_TIMEOUT_MS;
}

// A routine ask: the answer already on its way covers it.
function fetchNow() {
  if (!fetchRunning()) startFetch();
}

// Starts a fetch, replacing any that is still running.
function startFetch() {
  if (s_fetch) s_fetch.cancel();
  var cfg = nsConfig();
  if (!cfg.url) {
    sendStatus('Set Nightscout URL');
    return;  // nothing to poll until settings are saved
  }

  // Whatever happens to this fetch, there is a next one.
  schedule(ERROR_RETRY_MS);

  var client = new nightscout.Client(cfg.url, cfg.token);
  var nowSec = Math.floor(Date.now() / 1000);
  var needStatus = !s_status || Date.now() - s_statusAt > STATUS_REFRESH_MS;
  var pending = needStatus ? 6 : 5;
  var refreshId = s_refreshId;
  var results = {};
  var errors = {};
  var cancels = [];
  var early = false;      // EARLY_SEND_MS has passed
  var sentEarly = false;
  var fetch = { startedAt: Date.now(), cancel: null };

  var earlyTimer = setTimeout(function () {
    early = true;
    sendEarly();
  }, EARLY_SEND_MS);
  var deadline = setTimeout(function () {
    if (s_fetch === fetch) finish();
  }, FETCH_TIMEOUT_MS);

  // Drops whatever is still outstanding and stops being the current fetch.
  fetch.cancel = function () {
    clearTimeout(earlyTimer);
    clearTimeout(deadline);
    for (var i = 0; i < cancels.length; i++) cancels[i]();
    if (s_fetch === fetch) s_fetch = null;
  };
  s_fetch = fetch;

  function collect(name) {
    return function (err, data) {
      if (s_fetch !== fetch) return;
      if (err) errors[name] = err; else results[name] = data;
      if (--pending === 0) finish(); else sendEarly();
    };
  }

  // The message from what has arrived so far, or null with no usable reading.
  // Built only from this fetch's responses: nothing missing is filled in from
  // an earlier one, so an old figure never passes for a current one.
  function build(entries) {
    if (!entries) return null;
    var ds = results.devicestatus ? model.parseDeviceStatus(results.devicestatus, nowSec) : null;
    if (ds && ds.pumpExtendedKeys && !s_loggedExtended) {
      // Field names AAPS uploads under pump.extended have changed between
      // versions; this makes a mismatch visible in `pebble logs`.
      console.log('pump.extended keys: ' + ds.pumpExtendedKeys.join(','));
      s_loggedExtended = true;
    }
    var msg = model.buildMessage({
      status: s_status,
      customRange: cfg.range,
      entries: entries,
      deviceStatus: ds,
      treatments: results.treatments ? model.parseTreatments(results.treatments, nowSec) : null,
      ages: s_ages,
      bolusList: results.boluses ? model.parseBolusList(results.boluses, nowSec) : null,
      carbList: results.carbs ? model.parseCarbList(results.carbs, nowSec) : null,
    });
    if (refreshId) msg.REFRESH_ID = refreshId;
    return msg;
  }

  function send(msg) {
    s_failures++;
    s_lastMessage = msg;
    s_lastSentAt = Date.now();
    enqueue(msg, true);
  }

  function takeStatus() {
    if (!results.status) return;
    s_status = model.parseStatus(results.status);
    s_statusAt = Date.now();
  }

  // One slow request must not hold back a reading that has already arrived.
  function sendEarly() {
    if (!early || sentEarly || !results.entries) return;
    sentEarly = true;
    try {
      takeStatus();
      var msg = build(model.parseEntries(results.entries, nowSec));
      if (msg) send(msg);
    } catch (e) {
      console.log('early send failed: ' + e.message);
    }
  }

  function finish() {
    fetch.cancel();
    try {
      deliver();
    } catch (e) {
      // The retry scheduled at the start still stands.
      console.log('fetch failed: ' + e.message);
      sendStatus('Bad Nightscout data');
    }
  }

  function deliver() {
    takeStatus();
    if (!results.entries) {
      var code = errors.entries ? errors.entries.status : 0;
      console.log('entries failed: ' + code);
      reportFailure(code);
      return;
    }

    var entries = model.parseEntries(results.entries, nowSec);
    var msg = build(entries);
    if (!msg) {
      sendStatus('No readings in 2 hours');
      return;
    }
    send(msg);

    console.log('sent bg=' + entries.bgMgdl + ' age=' + (nowSec - entries.bgEpoch) + 's' +
                (errors.devicestatus ? ' devicestatus=' + errors.devicestatus.status : '') +
                (errors.treatments ? ' treatments=' + errors.treatments.status : ''));
    schedule(model.nextPollDelayMs(entries.bgEpoch, Date.now()));

    // Only now, so the ages never compete with the reading for connections.
    // They go out with the same responses, unless a newer message already has.
    refreshAges(client, function () {
      if (s_lastMessage === msg) send(build(entries));
    });
  }

  if (needStatus) cancels.push(client.status(collect('status')));
  cancels.push(client.entries(nowSec, collect('entries')));
  cancels.push(client.deviceStatus(nowSec, collect('devicestatus')));
  cancels.push(client.treatments(nowSec, collect('treatments')));
  cancels.push(client.recentBoluses(nowSec, collect('boluses')));
  cancels.push(client.recentCarbs(nowSec, collect('carbs')));
}

// Looks up the consumable ages when they are due, and calls back only if one
// changed. An age is replaced only when every event type behind it answered; a
// failed lookup keeps the last known epoch, which is still the right one to
// count from, and leaves the cache due so the next poll tries again.
function refreshAges(client, onChanged) {
  if (Date.now() - s_agesAt <= AGES_REFRESH_MS) return;
  if (s_agesBusyAt && Date.now() - s_agesBusyAt < FETCH_TIMEOUT_MS) return;
  s_agesBusyAt = Date.now();
  var run = ++s_agesRun;
  var nowSec = Math.floor(Date.now() / 1000);
  var types = [];
  for (var name in model.AGE_EVENTS) {
    if (Object.prototype.hasOwnProperty.call(model.AGE_EVENTS, name)) {
      types = types.concat(model.AGE_EVENTS[name]);
    }
  }
  var pending = types.length;
  var lists = {};

  function finish() {
    s_agesBusyAt = 0;
    var allOk = true;
    var changed = false;
    for (var age in model.AGE_EVENTS) {
      if (!Object.prototype.hasOwnProperty.call(model.AGE_EVENTS, age)) continue;
      var found = [];
      var ok = true;
      for (var i = 0; i < model.AGE_EVENTS[age].length; i++) {
        var list = lists[model.AGE_EVENTS[age][i]];
        if (list) found.push(list); else ok = false;
      }
      if (!ok) {
        allOk = false;
        continue;
      }
      var epoch = model.newestEventEpoch(found, nowSec);
      if (epoch !== s_ages[age]) changed = true;
      s_ages[age] = epoch;
    }
    if (allOk) s_agesAt = Date.now();
    if (changed) onChanged();
  }

  function lookUp(type) {
    client.lastEvent(type, nowSec, function (err, data) {
      if (run !== s_agesRun) return;
      if (!err) lists[type] = data;
      if (--pending === 0) finish();
    });
  }
  for (var t = 0; t < types.length; t++) lookUp(types[t]);
}

Pebble.addEventListener('ready', function () {
  sendSettings();  // first, so the first reading is drawn the way it was asked for
  fetchNow();
});

Pebble.addEventListener('appmessage', function (e) {
  var payload = (e && e.payload) || {};
  var request = payload.REQUEST !== undefined ? payload.REQUEST : payload[messageKeys.REQUEST];
  if (request === undefined) return;
  resendSettings();

  // A pull to refresh is someone asking for fresh numbers, so it always goes to
  // Nightscout - replacing a fetch begun before it, whose reading may already
  // be old - and re-checks the consumable ages too (a site change just logged
  // should show). The watch repeats the ask, with the same id, until it sees
  // the answer.
  if (request === FORCE_REQUEST) {
    var id = payload.REFRESH_ID !== undefined ? payload.REFRESH_ID : payload[messageKeys.REFRESH_ID];
    if (id && id === s_refreshId) {
      if (fetchRunning()) return;
      if (s_lastMessage && s_lastMessage.REFRESH_ID === id &&
          Date.now() - s_lastSentAt < RESEND_WINDOW_MS) {
        enqueue(s_lastMessage, true);
        return;
      }
    }
    s_refreshId = id || 0;
    s_agesAt = 0;
    startFetch();
    return;
  }

  // The watch retries its request on a backoff until data lands, so most of
  // these arrive while a fetch is already running or just after one.
  if (fetchRunning()) return;
  if (s_lastMessage && Date.now() - s_lastSentAt < RESEND_WINDOW_MS) {
    enqueue(s_lastMessage, true);
    return;
  }
  startFetch();
});
