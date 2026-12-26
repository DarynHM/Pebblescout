// Pebblescout data model: turns Nightscout API responses into the watch's wire
// format.
//
// Pure functions only - no Pebble, XHR or localStorage globals - so the whole
// file runs under plain Node for the tests in watchapp/test/. ES5 throughout:
// PebbleKit JS runtimes are not reliably ES2015+.
//
// Everything numeric on the wire is mg/dL and integral, exactly as in PebblAPS:
// the watch converts for display, and Pebble's snprintf has no floats.

var STEP_SEC = 5 * 60;

// Must stay <= HISTORY_MAX / FUTURE_MAX in main.c.
var HISTORY_BUCKETS = 24;
var FUTURE_BUCKETS = 12;

// Must match IOB_BYTE_OFFSET in main.c. See encodeIobByte.
var IOB_BYTE_OFFSET = 51;

var MGDL_PER_MMOL = 18;

// The careportal event types behind each consumable age, as Nightscout's own
// cage/sage/iage/bage plugins read them. A sensor can be logged either way.
var AGE_EVENTS = {
  cage: ['Site Change'],
  sage: ['Sensor Start', 'Sensor Change'],
  iage: ['Insulin Change'],
  bage: ['Pump Battery Change'],
};

// Entries per list; must match BOLUS_LIST_MAX / CARB_LIST_MAX in main.c.
// SMBs are in the bolus list, so it needs the room.
var BOLUS_LIST_MAX = 24;
var CARB_LIST_MAX = 12;
// Glucose readings for the readings screen: 2 hours of a 5-minute CGM. A
// 1-minute CGM fills it in 24 minutes.
var READING_LIST_MAX = 24;
var LIST_ENTRY_BYTES = 6;
// Set in a bolus entry's value to mark an SMB; the amount is the low 15 bits.
var SMB_FLAG = 0x8000;

// Watch buffer for LOOP_REASON is 32 bytes.
var REASON_MAX = 31;

// The parts of the loop's reason line worth a glance, in the order shown.
var REASON_KEYS = ['ISF', 'CR', 'Dev', 'BGI'];

var Trend = {
  NONE: 0,
  TRIPLE_DOWN: 1,
  DOUBLE_DOWN: 2,
  SINGLE_DOWN: 3,
  FORTY_FIVE_DOWN: 4,
  FLAT: 5,
  FORTY_FIVE_UP: 6,
  SINGLE_UP: 7,
  DOUBLE_UP: 8,
  TRIPLE_UP: 9,
};

// Nightscout direction strings. "NOT COMPUTABLE", "RATE OUT OF RANGE" and
// "NONE" are deliberately absent so they fall through to the delta.
var TREND_BY_DIRECTION = {
  TripleDown: Trend.TRIPLE_DOWN,
  DoubleDown: Trend.DOUBLE_DOWN,
  SingleDown: Trend.SINGLE_DOWN,
  FortyFiveDown: Trend.FORTY_FIVE_DOWN,
  Flat: Trend.FLAT,
  FortyFiveUp: Trend.FORTY_FIVE_UP,
  SingleUp: Trend.SINGLE_UP,
  DoubleUp: Trend.DOUBLE_UP,
  TripleUp: Trend.TRIPLE_UP,
};

function isNum(v) {
  return typeof v === 'number' && isFinite(v);
}

function clamp(v, lo, hi) {
  return v < lo ? lo : (v > hi ? hi : v);
}

// Unix seconds from whatever a Nightscout document uses for time. Entries carry
// `date` (ms); devicestatus and treatments carry `created_at` (ISO) and
// sometimes `mills`. Returns 0 when nothing parses.
function epochSeconds(doc) {
  if (!doc) return 0;
  if (isNum(doc.mills) && doc.mills > 0) return Math.floor(doc.mills / 1000);
  if (isNum(doc.date) && doc.date > 0) return Math.floor(doc.date / 1000);
  var iso = doc.created_at || doc.dateString || doc.timestamp;
  return isoSeconds(iso);
}

function isoSeconds(value) {
  if (isNum(value)) return Math.floor(value > 1e11 ? value / 1000 : value);
  if (typeof value !== 'string') return 0;
  var ms = Date.parse(value);
  return isNum(ms) ? Math.floor(ms / 1000) : 0;
}

// ---------------------------------------------------------------------------
// Encodings (mirror PebbleProtocol.kt on the AAPS branch)
// ---------------------------------------------------------------------------

// mg/dL into one history byte; 0 means "no data", which the watch draws as a
// gap. 0 mg/dL is impossible, so it is free to mean that.
function encodeHistoryByte(mgdl) {
  if (!isNum(mgdl) || mgdl <= 0) return 0;
  return clamp(Math.floor(mgdl / 2), 1, 255);
}

// IOB (U x100) into one byte. Unlike glucose, 0 U is an ordinary reading and
// IOB goes negative after a zero temp, so the value is offset to keep 0 free
// for "no data": U x10 = byte - IOB_BYTE_OFFSET, covering -5.0 U to +20.4 U.
function encodeIobByte(iobX100) {
  if (!isNum(iobX100)) return 0;
  var x10 = Math.round(iobX100 / 10);
  return clamp(x10 + IOB_BYTE_OFFSET, 1, 255);
}

// Summed insulin (U) into one byte: U x10, capped at 25.5 U. 0 means no bolus
// in the bucket; any real bolus is at least 1 so a 0.04 U SMB is not lost to
// rounding.
function encodeInsulinByte(units) {
  if (!isNum(units) || units <= 0) return 0;
  return clamp(Math.round(units * 10), 1, 255);
}

// ---------------------------------------------------------------------------
// Grid
// ---------------------------------------------------------------------------

// The fixed 5-minute grid ending in the bucket that contains `nowSec`, oldest
// first. Same arithmetic as HistoryStore.bucket() on the AAPS branch.
function gridStart(nowSec) {
  var newestStart = Math.floor(nowSec / STEP_SEC) * STEP_SEC;
  return newestStart - (HISTORY_BUCKETS - 1) * STEP_SEC;
}

function bucketIndex(epoch, nowSec) {
  var oldestStart = gridStart(nowSec);
  var newestStart = oldestStart + (HISTORY_BUCKETS - 1) * STEP_SEC;
  if (epoch < oldestStart || epoch > newestStart + STEP_SEC) return -1;
  return clamp(Math.floor((epoch - oldestStart) / STEP_SEC), 0, HISTORY_BUCKETS - 1);
}

// Resamples points ({t: epochSec, v: value}) onto the grid, latest point wins
// within a bucket, then encodes each bucket. Fixed buckets keep the x-axis
// honest: a CGM dropout stays a visible gap instead of being compressed.
function toBuckets(points, nowSec, encode) {
  var best = [];
  for (var i = 0; i < points.length; i++) {
    var p = points[i];
    var idx = bucketIndex(p.t, nowSec);
    if (idx < 0) continue;
    if (!best[idx] || p.t >= best[idx].t) best[idx] = p;
  }
  var out = [];
  for (var j = 0; j < HISTORY_BUCKETS; j++) {
    out.push(encode(best[j] ? best[j].v : null));
  }
  return out;
}

// Like toBuckets but summing rather than latest-wins: two boluses five minutes
// apart are both real insulin.
function toSumBuckets(points, nowSec) {
  var sums = [];
  for (var i = 0; i < points.length; i++) {
    var idx = bucketIndex(points[i].t, nowSec);
    if (idx < 0) continue;
    sums[idx] = (sums[idx] || 0) + points[i].v;
  }
  var out = [];
  for (var j = 0; j < HISTORY_BUCKETS; j++) out.push(encodeInsulinByte(sums[j]));
  return out;
}

function hasAny(bytes) {
  for (var i = 0; i < bytes.length; i++) if (bytes[i] !== 0) return true;
  return false;
}

// Resamples a prediction series (5-minute steps from `startSec`) onto the
// forward buckets the watch draws, starting with the bucket after now. Leading
// points that are already history get dropped. An invalid value becomes 0 (a
// gap) in place, never removed, so later points keep their time alignment.
function toFutureBuckets(values, startSec, nowSec) {
  var out = [];
  var i;
  for (i = 0; i < FUTURE_BUCKETS; i++) out.push(0);
  if (!values || !values.length || !(startSec > 0)) return out;

  var firstBucketStart = Math.floor(nowSec / STEP_SEC) * STEP_SEC + STEP_SEC;
  for (i = 0; i < FUTURE_BUCKETS; i++) {
    var bucketStart = firstBucketStart + i * STEP_SEC;
    var index = Math.floor((bucketStart - startSec) / STEP_SEC);
    if (index < 0 || index >= values.length) continue;
    out[i] = encodeHistoryByte(values[index]);
  }
  return out;
}

// ---------------------------------------------------------------------------
// Trend and delta
// ---------------------------------------------------------------------------

// Direction string to Trend, falling back to the delta when the CGM did not
// report one (common right after a sensor start).
function resolveTrend(direction, deltaMgdl) {
  var mapped = TREND_BY_DIRECTION[direction];
  if (mapped) return mapped;
  if (!isNum(deltaMgdl)) return Trend.NONE;
  if (deltaMgdl >= 15) return Trend.DOUBLE_UP;
  if (deltaMgdl >= 8) return Trend.SINGLE_UP;
  if (deltaMgdl >= 3) return Trend.FORTY_FIVE_UP;
  if (deltaMgdl > -3) return Trend.FLAT;
  if (deltaMgdl > -8) return Trend.FORTY_FIVE_DOWN;
  if (deltaMgdl > -15) return Trend.SINGLE_DOWN;
  return Trend.DOUBLE_DOWN;
}

// Change per ~5 minutes between the newest reading and the one before it.
// Up to 6 minutes apart it is the raw difference; up to 15 it is scaled to a
// 5-minute rate; beyond that there is no honest delta and null is returned,
// which the watch draws as "--".
function computeDelta(newest, previous) {
  if (!newest || !previous) return null;
  var gap = newest.t - previous.t;
  if (gap <= 0) return null;
  var diff = newest.v - previous.v;
  if (gap <= 6 * 60) return diff;
  if (gap <= 15 * 60) return Math.round(diff * STEP_SEC / gap);
  return null;
}

// ---------------------------------------------------------------------------
// Parsers, one per endpoint
// ---------------------------------------------------------------------------

// Nightscout's own rule for thresholds on mmol sites: a value below 40 cannot
// be mg/dL, so it is read as mmol/L.
function normaliseThreshold(value) {
  if (!isNum(value) || value <= 0) return null;
  return Math.round(value < 40 ? value * MGDL_PER_MMOL : value);
}

// The target range when neither the user nor Nightscout gives one: 5.0 to 9.0
// mmol/L. Must match the fallbacks in main.c's init().
var DEFAULT_LOW_MGDL = 90;
var DEFAULT_HIGH_MGDL = 162;

// One end of the range as typed on the settings page, in mg/dL, or null when it
// is blank or not a plausible glucose. Either unit, told apart as above; a comma
// is taken as a decimal point.
function parseRangeValue(text) {
  var s = String(text === undefined || text === null ? '' : text).replace(/\s/g, '').replace(',', '.');
  if (!/^\d+(\.\d*)?$/.test(s)) return null;
  var mgdl = normaliseThreshold(parseFloat(s));
  return mgdl !== null && mgdl >= 40 && mgdl <= 400 ? mgdl : null;
}

// The target range: each end the user's own if given, else Nightscout's, else the
// default. custom is { low, high } from parseRangeValue; status is parseStatus's,
// or null when not known yet, in which case an end nobody has given is not known
// either and neither is returned: half a range could cross the half the watch
// already has. A range the wrong way round is ignored.
function resolveRange(custom, status) {
  var own = custom || {};
  function ordered(low, high) { return isNum(low) && isNum(high) && low < high; }
  function end(value, fallback) { return isNum(value) ? value : fallback; }

  if (ordered(own.low, own.high)) return { low: own.low, high: own.high };
  if (!status) return { low: null, high: null };
  var low = end(status.lowMgdl, DEFAULT_LOW_MGDL);
  var high = end(status.highMgdl, DEFAULT_HIGH_MGDL);
  if (!ordered(low, high)) {
    low = DEFAULT_LOW_MGDL;
    high = DEFAULT_HIGH_MGDL;
  }
  var mixed = { low: end(own.low, low), high: end(own.high, high) };
  return ordered(mixed.low, mixed.high) ? mixed : { low: low, high: high };
}

// /api/v1/status.json -> { mmol, highMgdl, lowMgdl } (fields may be null).
function parseStatus(status) {
  var settings = (status && status.settings) || {};
  var thresholds = settings.thresholds || {};
  var units = String(settings.units || '').toLowerCase();
  return {
    mmol: units.indexOf('mmol') === 0,
    highMgdl: normaliseThreshold(thresholds.bgTargetTop),
    lowMgdl: normaliseThreshold(thresholds.bgTargetBottom),
  };
}

// /api/v1/entries/sgv.json -> current reading, delta, trend and history, or
// null when there is no usable reading at all.
function parseEntries(entries, nowSec) {
  var points = [];
  var directions = {};
  for (var i = 0; i < (entries || []).length; i++) {
    var e = entries[i];
    if (!e || (e.type && e.type !== 'sgv')) continue;
    if (!isNum(e.sgv) || e.sgv <= 0) continue;
    var t = epochSeconds(e);
    if (t <= 0 || t > nowSec + 5 * 60) continue;  // a reading from the future is a clock error
    points.push({ t: t, v: Math.round(e.sgv) });
    directions[t] = e.direction;
  }
  if (!points.length) return null;

  points.sort(function (a, b) { return b.t - a.t; });
  var newest = points[0];
  // Several uploaders can post the same reading; skip exact-time duplicates
  // when looking for the previous one.
  var previous = null;
  for (var j = 1; j < points.length; j++) {
    if (points[j].t < newest.t - 60) { previous = points[j]; break; }
  }
  var delta = computeDelta(newest, previous);

  // The readings screen: newest first, one per reading - a second uploader's
  // copy (within a minute of the one kept) counts once.
  var list = [];
  for (var k = 0; k < points.length && list.length < READING_LIST_MAX; k++) {
    if (list.length && list[list.length - 1].t - points[k].t < 60) continue;
    list.push({ t: points[k].t, v: clamp(points[k].v, 1, 1000) });
  }

  return {
    list: packList(list),
    bgMgdl: newest.v,
    bgEpoch: newest.t,
    delta: delta,
    trend: resolveTrend(directions[newest.t], delta),
    history: toBuckets(points, nowSec, encodeHistoryByte),
    points: points,  // exact values, newest first; the bytes above are halved
  };
}

function readIob(openaps) {
  var iob = openaps && openaps.iob;
  if (iob && typeof iob === 'object' && iob.length) iob = iob[0];  // oref0 uploads an array
  if (!iob || !isNum(iob.iob)) return null;
  return { iob: iob.iob, t: isoSeconds(iob.time || iob.timestamp) };
}

function apsTime(result) {
  if (!result) return 0;
  return isoSeconds(result.timestamp || result.deliverAt || result.mills);
}

// "COB: 0, Dev: -9, BGI: -1.2, ISF: 2.8, CR: 8, Target: 5.6, ...; Eventual BG
// ..." -> "ISF 2.8 CR 8 Dev -9 BGI -1.2". The numbers are copied as text, so
// they stay in whatever unit the loop wrote them in. Null when none of the
// keys are there: the full line is far too long for the watch.
function compactReason(reason) {
  if (typeof reason !== 'string' || !reason) return null;
  var head = reason.split(';')[0];
  var parts = [];
  for (var i = 0; i < REASON_KEYS.length; i++) {
    var m = new RegExp('(?:^|[ ,])' + REASON_KEYS[i] + ': ?(-?[0-9]+(?:\\.[0-9]+)?)').exec(head);
    if (m) parts.push(REASON_KEYS[i] + ' ' + m[1]);
  }
  if (!parts.length) return null;
  var text = parts.join(' ');
  return text.length > REASON_MAX ? text.substring(0, REASON_MAX) : text;
}

function firstNum(a, b, key) {
  if (a && isNum(a[key])) return a[key];
  if (b && isNum(b[key])) return b[key];
  return null;
}

// /api/v1/devicestatus.json -> loop, pump and IOB fields. Every field is null
// when it could not be read, so a CGM-only site comes back all-null rather
// than as zeros that would look like real readings.
function parseDeviceStatus(records, nowSec) {
  var out = {
    iobX100: null,
    cobG: null,
    loopEpoch: null,
    loopState: null,
    predIob: null,
    predUam: null,
    pumpBattery: null,
    reservoirX10: null,
    basalX100: null,
    tbrActive: null,
    profileText: null,
    iobHistory: null,
    pumpExtendedKeys: null,
    // Details screen.
    eventualMgdl: null,
    targetMgdl: null,
    sensX100: null,
    reasonText: null,
    tbrEndEpoch: null,
    // When the IOB and the pump figures were current. Either can be older than
    // the loop run: the pump's come from whichever record last carried them.
    iobEpoch: null,
    pumpEpoch: null,
  };
  var list = (records || []).slice();
  list.sort(function (a, b) { return epochSeconds(b) - epochSeconds(a); });

  var iobPoints = [];
  var newestLoop = null;
  var newestPump = null;
  for (var i = 0; i < list.length; i++) {
    var rec = list[i];
    if (!rec) continue;
    if (rec.openaps) {
      var iob = readIob(rec.openaps);
      if (iob) {
        iobPoints.push({ t: iob.t || epochSeconds(rec), v: Math.round(iob.iob * 100) });
      }
      if (!newestLoop && (iob || rec.openaps.suggested || rec.openaps.enacted)) newestLoop = rec;
    }
    if (!newestPump && rec.pump) newestPump = rec;
  }

  if (newestLoop) {
    var aps = newestLoop.openaps;
    var loopIob = readIob(aps);
    if (loopIob) {
      out.iobX100 = Math.round(loopIob.iob * 100);
      out.iobEpoch = loopIob.t || epochSeconds(newestLoop) || null;
    }

    var suggested = aps.suggested || null;
    var enacted = aps.enacted || null;
    var sTime = apsTime(suggested);
    var eTime = apsTime(enacted);
    var enactedCurrent = enacted && (enacted.received || enacted.recieved) && eTime >= sTime - 60;
    var latest = enactedCurrent ? enacted : (suggested || enacted);
    var latestTime = enactedCurrent ? eTime : (sTime || eTime);

    if (latest) {
      if (isNum(latest.COB)) out.cobG = Math.round(latest.COB);
      if (latestTime > 0) out.loopEpoch = latestTime;
      out.loopState = enactedCurrent ? 2 : 1;

      // An enacted result can be a bare rate change; the suggestion that led
      // to it carries the reasoning.
      var eventual = firstNum(latest, suggested, 'eventualBG');
      if (eventual !== null && eventual > 0) out.eventualMgdl = Math.round(eventual);
      var target = firstNum(latest, suggested, 'targetBG');
      if (target !== null && target > 0) out.targetMgdl = Math.round(target);
      var sens = firstNum(latest, suggested, 'sensitivityRatio');
      if (sens !== null && sens > 0) out.sensX100 = Math.round(sens * 100);
      out.reasonText = compactReason(latest.reason) || compactReason(suggested && suggested.reason);
      // Enacted results sometimes omit predBGs; the matching suggestion has them.
      var predSource = (latest.predBGs && latest) || (suggested && suggested.predBGs && suggested);
      if (predSource) {
        var start = apsTime(predSource);
        var predIob = toFutureBuckets(predSource.predBGs.IOB, start, nowSec);
        var predUam = toFutureBuckets(predSource.predBGs.UAM, start, nowSec);
        if (hasAny(predIob)) out.predIob = predIob;
        if (hasAny(predUam)) out.predUam = predUam;
      }
    }
  }

  if (iobPoints.length) {
    var hist = toBuckets(iobPoints, nowSec, encodeIobByte);
    if (hasAny(hist)) out.iobHistory = hist;
  }

  if (newestPump) {
    var pump = newestPump.pump;
    out.pumpEpoch = isoSeconds(pump.clock) || epochSeconds(newestPump) || null;
    if (pump.battery && isNum(pump.battery.percent)) out.pumpBattery = Math.round(pump.battery.percent);
    if (isNum(pump.reservoir)) out.reservoirX10 = Math.round(pump.reservoir * 10);
    var ext = pump.extended;
    if (ext && typeof ext === 'object') {
      out.pumpExtendedKeys = Object.keys(ext);
      if (isNum(ext.TempBasalAbsoluteRate)) {
        out.basalX100 = Math.round(ext.TempBasalAbsoluteRate * 100);
        out.tbrActive = true;
        // Remaining minutes as of the upload, turned into an absolute end so
        // the watch counts down from the truth rather than from fetch time.
        var pumpAt = isoSeconds(pump.clock) || epochSeconds(newestPump);
        if (isNum(ext.TempBasalRemaining) && ext.TempBasalRemaining > 0 && pumpAt > 0) {
          out.tbrEndEpoch = pumpAt + Math.round(ext.TempBasalRemaining * 60);
        }
      } else if (isNum(ext.BaseBasalRate)) {
        out.basalX100 = Math.round(ext.BaseBasalRate * 100);
        out.tbrActive = false;
      }
      if (typeof ext.ActiveProfile === 'string' && ext.ActiveProfile) {
        out.profileText = ext.ActiveProfile;
      }
    }
  }
  return out;
}

function isSmb(t) {
  return t.isSMB === true || t.type === 'SMB' || t.eventType === 'SMB';
}

// /api/v1/treatments.json -> bolus and SMB buckets plus the profile-switch
// fallback for the profile line.
function parseTreatments(treatments, nowSec) {
  var bolusPoints = [];
  var smbPoints = [];
  var newestSwitch = null;
  var newestSwitchTime = 0;

  for (var i = 0; i < (treatments || []).length; i++) {
    var t = treatments[i];
    if (!t) continue;
    var at = epochSeconds(t);
    if (at <= 0) continue;
    if (isNum(t.insulin) && t.insulin > 0) {
      (isSmb(t) ? smbPoints : bolusPoints).push({ t: at, v: t.insulin });
    }
    if (t.eventType === 'Profile Switch' && at <= nowSec && at > newestSwitchTime) {
      newestSwitch = t;
      newestSwitchTime = at;
    }
  }

  var out = { bolus: null, smb: null, profileText: null, tempProfile: null };
  var bolus = toSumBuckets(bolusPoints, nowSec);
  var smb = toSumBuckets(smbPoints, nowSec);
  if (hasAny(bolus)) out.bolus = bolus;
  if (hasAny(smb)) out.smb = smb;

  if (newestSwitch) {
    var name = newestSwitch.profile || newestSwitch.profileJson && newestSwitch.profileJson.name || '';
    var pct = isNum(newestSwitch.percentage) ? newestSwitch.percentage : 100;
    var duration = isNum(newestSwitch.duration) ? newestSwitch.duration : 0;
    var running = duration > 0 && newestSwitchTime + duration * 60 > nowSec;
    if (name) out.profileText = pct !== 100 ? name + ' (' + pct + '%)' : name;
    out.tempProfile = running || pct !== 100;
  }
  return out;
}

// The newest event across one age's lists of treatments (one list per event
// type, as lastEvent returns them). A record dated in the future is a typo,
// not a change that has not happened yet, and is ignored.
function newestEventEpoch(lists, nowSec) {
  var best = 0;
  for (var i = 0; i < (lists || []).length; i++) {
    var docs = lists[i] || [];
    for (var j = 0; j < docs.length; j++) {
      var at = epochSeconds(docs[j]);
      if (at > 0 && at <= nowSec + 300 && at > best) best = at;
    }
  }
  return best || null;
}

// Packs list entries ({t: epochSec, v: value}, newest first) for the watch:
// 6 bytes each, uint32 epoch then uint16 value, little-endian. An empty list
// is a single 0 byte, so "none in the last day" stays distinct from a list
// that could not be fetched (key absent).
function packList(items) {
  if (!items.length) return [0];
  var out = [];
  for (var i = 0; i < items.length; i++) {
    var t = items[i].t;
    var v = clamp(items[i].v, 0, 65535);
    out.push(t & 255, (t >>> 8) & 255, (t >>> 16) & 255, (t >>> 24) & 255, v & 255, (v >>> 8) & 255);
  }
  return out;
}

// Newest `max` entries of one field (insulin or carbs), newest first.
// Several uploaders can post the same treatment, so an exact repeat of time
// and value counts once. A treatment dated in the future is ignored. `flag`
// returns bits to OR into an entry's value.
function toList(treatments, nowSec, field, scale, max, flag) {
  var items = [];
  var seen = {};
  for (var i = 0; i < (treatments || []).length; i++) {
    var t = treatments[i];
    if (!t || !isNum(t[field]) || t[field] <= 0) continue;
    var at = epochSeconds(t);
    if (at <= 0 || at > nowSec + 300) continue;
    var v = clamp(Math.round(t[field] * scale), 0, 0x7fff) | (flag ? flag(t) : 0);
    var key = at + ':' + v;
    if (seen[key]) continue;
    seen[key] = true;
    items.push({ t: at, v: v });
  }
  items.sort(function (a, b) { return b.t - a.t; });
  return packList(items.slice(0, max));
}

// Every insulin entry (U x100), SMBs marked with SMB_FLAG.
function parseBolusList(treatments, nowSec) {
  return toList(treatments, nowSec, 'insulin', 100, BOLUS_LIST_MAX,
                function (t) { return isSmb(t) ? SMB_FLAG : 0; });
}

// Carbs in grams.
function parseCarbList(treatments, nowSec) {
  return toList(treatments, nowSec, 'carbs', 1, CARB_LIST_MAX, null);
}

// ---------------------------------------------------------------------------
// Message assembly
// ---------------------------------------------------------------------------

// Cut to what fits the watch, which counts bytes, without splitting a letter: half of
// one could keep the whole text from being drawn.
function truncateUtf8(text, maxBytes) {
  var bytes = 0;
  for (var i = 0; i < text.length; i++) {
    var c = text.charCodeAt(i);
    var pair = c >= 0xD800 && c < 0xDC00 && i + 1 < text.length;
    bytes += c < 0x80 ? 1 : (c < 0x800 ? 2 : (pair ? 4 : 3));
    if (bytes > maxBytes) return text.substring(0, i);
    if (pair) i++;
  }
  return text;
}

// Builds the AppMessage dictionary (keyed by messageKey name) from the parsed
// sections. Any section may be null when its fetch failed. Fields that could
// not be read are simply left out: the watch treats every data message as a
// complete snapshot and draws an absent field as unknown.
function buildMessage(parts) {
  var bg = parts.entries;
  if (!bg) return null;
  var status = parts.status || {};
  var ds = parts.deviceStatus || {};
  var tr = parts.treatments || {};
  var ages = parts.ages || {};

  var msg = {
    BG_MGDL: bg.bgMgdl,
    BG_EPOCH: bg.bgEpoch,
    TREND: bg.trend,
    BG_HISTORY: bg.history,
    HISTORY_STEP_MIN: STEP_SEC / 60,
  };
  // Units and thresholds are server configuration, not readings, so the watch
  // keeps its last values when these are absent - which is what an unknown
  // status must produce, rather than flipping a mmol/L user to mg/dL.
  if (parts.status) msg.UNITS_MMOL = status.mmol ? 1 : 0;
  if (isNum(bg.delta)) msg.DELTA_MGDL = bg.delta;
  var range = resolveRange(parts.customRange, parts.status);
  if (range.low !== null) {
    msg.HIGH_MGDL = range.high;
    msg.LOW_MGDL = range.low;
  }

  if (isNum(ds.iobX100)) msg.IOB_X100 = ds.iobX100;
  if (isNum(ds.cobG)) msg.COB_G = ds.cobG;
  if (isNum(ds.loopEpoch)) msg.LOOP_EPOCH = ds.loopEpoch;
  if (isNum(ds.loopState)) msg.LOOP_STATE = ds.loopState;
  if (ds.predIob) msg.PRED_IOB = ds.predIob;
  if (ds.predUam) msg.PRED_UAM = ds.predUam;
  if (isNum(ds.pumpBattery)) msg.PUMP_BATTERY = ds.pumpBattery;
  if (isNum(ds.reservoirX10)) msg.RESERVOIR_X10 = ds.reservoirX10;
  if (isNum(ds.basalX100)) {
    msg.BASAL_X100 = ds.basalX100;
    msg.TBR_ACTIVE = ds.tbrActive ? 1 : 0;
  }
  if (ds.iobHistory) msg.IOB_HISTORY = ds.iobHistory;

  var profile = ds.profileText || tr.profileText;
  if (profile) msg.PROFILE_TEXT = truncateUtf8(profile, 23);  // watch buffer is 24
  if (tr.tempProfile !== null && tr.tempProfile !== undefined) {
    msg.TEMP_PROFILE = tr.tempProfile ? 1 : 0;
  } else if (ds.profileText) {
    // AAPS names a modified profile like "Default (90%)".
    msg.TEMP_PROFILE = /\(/.test(ds.profileText) ? 1 : 0;
  }
  if (tr.bolus) msg.BOLUS_HISTORY = tr.bolus;
  if (tr.smb) msg.SMB_HISTORY = tr.smb;

  // Details screen.
  if (isNum(ds.eventualMgdl)) msg.EVENTUAL_MGDL = ds.eventualMgdl;
  if (isNum(ds.targetMgdl)) msg.TARGET_MGDL = ds.targetMgdl;
  if (isNum(ds.sensX100)) msg.SENS_X100 = ds.sensX100;
  if (ds.reasonText) msg.LOOP_REASON = ds.reasonText;
  if (ds.tbrActive && isNum(ds.tbrEndEpoch)) msg.TBR_END_EPOCH = ds.tbrEndEpoch;
  if (isNum(ages.cage)) msg.CAGE_EPOCH = ages.cage;
  if (isNum(ages.sage)) msg.SAGE_EPOCH = ages.sage;
  if (isNum(ages.iage)) msg.IAGE_EPOCH = ages.iage;
  if (isNum(ages.bage)) msg.BAGE_EPOCH = ages.bage;
  if (parts.bolusList) msg.BOLUS_LIST = parts.bolusList;
  if (parts.carbList) msg.CARB_LIST = parts.carbList;
  if (bg.list) msg.READING_LIST = bg.list;
  return msg;
}

// Short, watch-sized description of a failed request. i18n.js translates it, so its
// words are needed there too.
function statusForHttp(code) {
  if (code === 401 || code === 403) return 'Nightscout ' + code + ': check token';
  if (code === 404) return 'Nightscout 404: check URL';
  if (!code) return 'Nightscout unreachable';
  return 'Nightscout error ' + code;
}

// When to poll next: just after the next CGM reading is due, within limits. An
// overdue one is asked for every 30 s at first, then less and less often, up to
// every 2 min: a sensor can be silent for hours, and every poll costs the phone
// five requests and the watch a full message.
function nextPollDelayMs(bgEpoch, nowMs) {
  if (!(bgEpoch > 0)) return 60 * 1000;
  var due = bgEpoch * 1000 + (5 * 60 + 20) * 1000 - nowMs;
  if (due < 0) return clamp(-due / 2, 30 * 1000, 2 * 60 * 1000);
  return clamp(due, 30 * 1000, 5 * 60 * 1000);
}

module.exports = {
  STEP_SEC: STEP_SEC,
  HISTORY_BUCKETS: HISTORY_BUCKETS,
  FUTURE_BUCKETS: FUTURE_BUCKETS,
  IOB_BYTE_OFFSET: IOB_BYTE_OFFSET,
  AGE_EVENTS: AGE_EVENTS,
  BOLUS_LIST_MAX: BOLUS_LIST_MAX,
  CARB_LIST_MAX: CARB_LIST_MAX,
  READING_LIST_MAX: READING_LIST_MAX,
  LIST_ENTRY_BYTES: LIST_ENTRY_BYTES,
  SMB_FLAG: SMB_FLAG,
  Trend: Trend,
  encodeHistoryByte: encodeHistoryByte,
  encodeIobByte: encodeIobByte,
  encodeInsulinByte: encodeInsulinByte,
  gridStart: gridStart,
  toBuckets: toBuckets,
  toSumBuckets: toSumBuckets,
  toFutureBuckets: toFutureBuckets,
  resolveTrend: resolveTrend,
  computeDelta: computeDelta,
  normaliseThreshold: normaliseThreshold,
  parseRangeValue: parseRangeValue,
  resolveRange: resolveRange,
  DEFAULT_LOW_MGDL: DEFAULT_LOW_MGDL,
  DEFAULT_HIGH_MGDL: DEFAULT_HIGH_MGDL,
  parseStatus: parseStatus,
  parseEntries: parseEntries,
  parseDeviceStatus: parseDeviceStatus,
  parseTreatments: parseTreatments,
  compactReason: compactReason,
  newestEventEpoch: newestEventEpoch,
  packList: packList,
  parseBolusList: parseBolusList,
  parseCarbList: parseCarbList,
  buildMessage: buildMessage,
  statusForHttp: statusForHttp,
  nextPollDelayMs: nextPollDelayMs,
};
