// What Pebblescout offers other watchfaces, as plugin source envelopes. Pure: parsed
// Nightscout data in, envelope out.
//
// A face draws these however it likes and will not mark an old value STALE the
// way the watchapp does. So an old value is withdrawn rather than served: its
// property is left out, which a face shows as "--". Nothing here may be text
// that goes stale by itself ("3m ago"); times are given as times.

var arrow = require('./arrow');
var model = require('../pkjs/model');

// Match STALE_AFTER_SECONDS and LOOP_WARN_MINUTES in main.c.
var READING_MAX_AGE_SEC = 15 * 60;
var LOOP_MAX_AGE_SEC = 14 * 60;
// Same allowance for clock differences as model.parseEntries.
var MAX_FUTURE_SEC = 5 * 60;

// How soon a face should ask again when there is nothing current to expire.
var RECHECK_MS = 60 * 1000;

var INSTANCE_ID = 'nightscout';

// By model.Trend. Words, because no watch font has dependable arrows.
var TREND_SHORT = [null, 'Dn fast', 'Dn fast', 'Falling', 'Down', 'Flat', 'Up', 'Rising', 'Up fast', 'Up fast'];
var TREND_LONG = [null, 'Falling very fast', 'Falling fast', 'Falling', 'Falling slowly', 'Steady',
                  'Rising slowly', 'Rising', 'Rising fast', 'Rising very fast'];

function isNum(v) {
  return typeof v === 'number' && isFinite(v);
}

// Whether something timed at `epoch` may still be shown as current.
function isCurrent(epoch, nowSec, maxAgeSec) {
  return isNum(epoch) && epoch > 0 && nowSec - epoch <= maxAgeSec && epoch - nowSec <= MAX_FUTURE_SEC;
}

// mgdl_to_tenths_mmol in main.c, step for step, so a face never shows a value
// the watchapp would round differently.
function tenthsMmol(mgdl) {
  var tenths = Math.floor((Math.floor(Math.abs(mgdl) * 100 / 18) + 5) / 10);
  return mgdl < 0 ? -tenths : tenths;
}

function glucoseNumber(mgdl, mmol) {
  return mmol ? tenthsMmol(mgdl) / 10 : mgdl;
}

function glucoseText(mgdl, mmol) {
  return mmol ? (tenthsMmol(mgdl) / 10).toFixed(1) : String(mgdl);
}

function unitName(mmol) {
  return mmol ? 'mmol/L' : 'mg/dL';
}

// The scale for a graph: wide enough for any reading.
function graphRange(mmol) {
  return mmol ? { min: 2.2, max: 22.2 } : { min: 40, max: 400 };
}

// What a face's gauge runs between: the target range, so that empty is its low end
// and full its high end. None when the range is not known.
function gaugeRange(opts) {
  if (!opts.range || opts.range.low === null) return null;
  return { min: glucoseNumber(opts.range.low, opts.mmol), max: glucoseNumber(opts.range.high, opts.mmol) };
}

function deltaText(mgdl, mmol) {
  return (mgdl < 0 ? '-' : '+') + glucoseText(Math.abs(mgdl), mmol);
}

// A number and its text, which are the same reading in two shapes.
function reading(value, unit, text, range) {
  var numeric = { value: value, unit: unit };
  if (range) {
    numeric.min = range.min;
    numeric.max = range.max;
  }
  return { numericValue: numeric, shortText: { text: text } };
}

function time(epoch, formatTime) {
  return { timestamp: { value: epoch }, shortText: { text: formatTime(epoch) } };
}

// What a face shows beside each reading.
var LABELS = {
  glucose: 'Glucose', delta: 'Delta', trend: 'Trend', reading_time: 'Time', history: 'History',
  iob: 'IOB', cob: 'COB', eventual: 'Eventual', reservoir: 'Reservoir', pump_battery: 'Pump bat',
  last_loop: 'Loop',
};

// The label for a request's `properties`: that of the one reading asked for. With
// several, or none named, there is no one answer, since an instance has a single
// name for all its readings: null, and a face falls back on its own label for each.
function labelFor(requested) {
  var wanted = (requested || []).filter(function (p) { return p !== 'name'; });
  return wanted.length === 1 && Object.prototype.hasOwnProperty.call(LABELS, wanted[0]) ? LABELS[wanted[0]] : null;
}

function envelope(properties, expirySec, opts) {
  var label = labelFor(opts.requested);
  if (label) properties.name = { shortText: { text: label } };
  return {
    validUntilMs: expirySec ? expirySec * 1000 : opts.nowSec * 1000 + RECHECK_MS,
    instances: [{ instanceId: INSTANCE_ID, properties: properties }],
  };
}

// Puts the trend's arrow on p, if the face asked for pictures. A picture cannot be
// withdrawn the way text can - Pebble's own face goes on drawing the last one it was
// sent - so once there is no current trend the face is sent a dash to draw instead.
function addPictures(p, trend, opts) {
  var pictures = arrow.pictures(trend, opts.iconPixelSize);
  if (!pictures) return;
  p.trend = p.trend || {};
  p.trend.icon = pictures.icon;
  p.trend.image = pictures.image;
}

// opts: nowSec; mmol, or null when the display unit is not known, in which case
// no glucose is given rather than a number that might be in the other unit; range,
// from model.resolveRange;
// formatTime(epochSec) for the phone's own time zone and clock style; requested,
// the properties asked for, if any were named; iconPixelSize, if pictures were.
//
// glucose/reading, from model.parseEntries (or null).
function readingEnvelope(entries, opts) {
  var p = {};
  if (!entries) {
    addPictures(p, null, opts);
    return envelope(p, 0, opts);
  }
  // True whatever its age: it says when, and is how a face can show it is old.
  if (entries.bgEpoch - opts.nowSec <= MAX_FUTURE_SEC) p.reading_time = time(entries.bgEpoch, opts.formatTime);
  if (!isCurrent(entries.bgEpoch, opts.nowSec, READING_MAX_AGE_SEC)) {
    addPictures(p, null, opts);
    return envelope(p, 0, opts);
  }

  if (TREND_SHORT[entries.trend]) {
    p.trend = { shortText: { text: TREND_SHORT[entries.trend] }, longText: { text: TREND_LONG[entries.trend] } };
  }
  addPictures(p, entries.trend, opts);
  if (opts.mmol === true || opts.mmol === false) {
    var mmol = opts.mmol;
    var unit = unitName(mmol);
    var text = glucoseText(entries.bgMgdl, mmol);
    p.glucose = reading(glucoseNumber(entries.bgMgdl, mmol), unit, text, gaugeRange(opts));
    p.glucose.longText = { text: text + ' ' + unit };
    if (isNum(entries.delta)) {
      p.delta = reading(glucoseNumber(entries.delta, mmol), unit, deltaText(entries.delta, mmol));
    }
    var values = model.toBuckets(entries.points, opts.nowSec, function (mgdl) {
      return mgdl === null ? null : glucoseNumber(mgdl, mmol);
    });
    var range = graphRange(mmol);
    p.history = { series: {
      start: model.gridStart(opts.nowSec),
      stepSec: model.STEP_SEC,
      numericValue: { values: values, unit: unit, min: range.min, max: range.max },
    } };
  }
  return envelope(p, entries.bgEpoch + READING_MAX_AGE_SEC, opts);
}

// glucose/loop, from model.parseDeviceStatus (or null). Each figure is judged by
// its own time: the pump's can come from an older record than the loop run.
function loopEnvelope(ds, opts) {
  var p = {};
  if (!ds) return envelope(p, 0, opts);
  var expiry = 0;

  function current(epoch) {
    if (!isCurrent(epoch, opts.nowSec, LOOP_MAX_AGE_SEC)) return false;
    var end = epoch + LOOP_MAX_AGE_SEC;
    if (!expiry || end < expiry) expiry = end;
    return true;
  }

  if (isNum(ds.loopEpoch) && ds.loopEpoch > 0 && ds.loopEpoch - opts.nowSec <= MAX_FUTURE_SEC) {
    p.last_loop = time(ds.loopEpoch, opts.formatTime);
  }
  // 0 U and negative IOB are ordinary readings.
  if (isNum(ds.iobX100) && current(ds.iobEpoch)) {
    p.iob = reading(ds.iobX100 / 100, 'U', (ds.iobX100 / 100).toFixed(2) + 'U');
  }
  if (isNum(ds.cobG) && current(ds.loopEpoch)) p.cob = reading(ds.cobG, 'g', ds.cobG + 'g');
  if (isNum(ds.eventualMgdl) && (opts.mmol === true || opts.mmol === false) && current(ds.loopEpoch)) {
    p.eventual = reading(glucoseNumber(ds.eventualMgdl, opts.mmol), unitName(opts.mmol),
                         glucoseText(ds.eventualMgdl, opts.mmol), gaugeRange(opts));
  }
  if (isNum(ds.reservoirX10) && current(ds.pumpEpoch)) {
    // Rounded down, so it never reads as more insulin than is left.
    p.reservoir = reading(ds.reservoirX10 / 10, 'U', Math.floor(ds.reservoirX10 / 10) + 'U');
  }
  if (isNum(ds.pumpBattery) && current(ds.pumpEpoch)) {
    p.pump_battery = reading(ds.pumpBattery, '%', ds.pumpBattery + '%', { min: 0, max: 100 });
  }
  return envelope(p, expiry, opts);
}

module.exports = {
  READING_MAX_AGE_SEC: READING_MAX_AGE_SEC,
  LOOP_MAX_AGE_SEC: LOOP_MAX_AGE_SEC,
  isCurrent: isCurrent,
  tenthsMmol: tenthsMmol,
  readingEnvelope: readingEnvelope,
  loopEnvelope: loopEnvelope,
  labelFor: labelFor,
  LABELS: LABELS,
};
