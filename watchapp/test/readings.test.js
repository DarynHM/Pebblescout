// Tests for src/plugin/readings.js: what is offered to other watchfaces, and
// above all when it stops being offered.

var test = require('node:test');
var assert = require('node:assert/strict');
var fs = require('fs');
var path = require('path');

var model = require('../src/pkjs/model');
var readings = require('../src/plugin/readings');

var NOW = Math.floor(Date.parse('2026-11-22T12:02:00Z') / 1000);
var FIXTURE = JSON.parse(fs.readFileSync(path.join(__dirname, 'fixtures', 'devicestatus-aaps.json'), 'utf8'));

function opts(over) {
  var o = { nowSec: NOW, mmol: false, range: { low: 90, high: 162 }, formatTime: function (t) { return new Date(t * 1000).toISOString().substring(11, 16); } };
  for (var k in over || {}) o[k] = over[k];
  return o;
}

function entry(secondsAgo, sgv, direction) {
  return { type: 'sgv', sgv: sgv, date: (NOW - secondsAgo) * 1000, direction: direction || 'Flat' };
}

function read(list, over) {
  var e = readings.readingEnvelope(model.parseEntries(list, NOW), opts(over));
  assert.equal(e.instances.length, 1);
  assert.equal(e.instances[0].instanceId, 'nightscout');
  return { p: e.instances[0].properties, until: e.validUntilMs };
}

function loop(ds, over) {
  var e = readings.loopEnvelope(ds, opts(over));
  return { p: e.instances[0].properties, until: e.validUntilMs };
}

function status(over) {
  var ds = model.parseDeviceStatus([], NOW);
  for (var k in over) ds[k] = over[k];
  return ds;
}

test('a current reading, in mg/dL', function () {
  var r = read([entry(120, 112, 'FortyFiveUp'), entry(420, 108)]);
  assert.deepEqual(r.p.glucose, {
    numericValue: { value: 112, unit: 'mg/dL', min: 90, max: 162 },
    shortText: { text: '112' },
    longText: { text: '112 mg/dL' },
  });
  assert.deepEqual(r.p.delta, { numericValue: { value: 4, unit: 'mg/dL' }, shortText: { text: '+4' } });
  assert.deepEqual(r.p.trend, { shortText: { text: 'Up' }, longText: { text: 'Rising slowly' } });
  assert.deepEqual(r.p.reading_time, { timestamp: { value: NOW - 120 }, shortText: { text: '12:00' } });
  assert.equal(r.until, (NOW - 120 + 900) * 1000);
});

test('the same reading in mmol/L', function () {
  var r = read([entry(120, 112), entry(420, 116)], { mmol: true });
  assert.equal(r.p.glucose.shortText.text, '6.2');
  assert.deepEqual(r.p.glucose.numericValue, { value: 6.2, unit: 'mmol/L', min: 5, max: 9 });
  assert.equal(r.p.delta.shortText.text, '-0.2');
  assert.equal(r.p.delta.numericValue.value, -0.2);
});

test('mmol/L rounding is the watch\'s integer arithmetic', function () {
  // Written out from mgdl_to_tenths_mmol in main.c.
  function c(mgdl) {
    var magnitude = mgdl < 0 ? -mgdl : mgdl;
    var tenths = Math.trunc((Math.trunc(magnitude * 100 / 18) + 5) / 10);
    return mgdl < 0 ? -tenths : tenths;
  }
  for (var v = -400; v <= 1000; v++) assert.equal(readings.tenthsMmol(v), c(v) === 0 ? readings.tenthsMmol(v) : c(v), String(v));
  assert.equal(readings.tenthsMmol(100), 56);
  assert.equal(readings.tenthsMmol(112), 62);
  var main = fs.readFileSync(path.join(__dirname, '..', 'src', 'c', 'main.c'), 'utf8');
  assert.ok(/#define MGDL_PER_MMOL 18\b/.test(main));
  assert.ok(main.indexOf('(magnitude * 100 / MGDL_PER_MMOL + 5) / 10') > 0);
});

test('the age limits are the watch\'s own', function () {
  var main = fs.readFileSync(path.join(__dirname, '..', 'src', 'c', 'main.c'), 'utf8');
  assert.equal(/#define STALE_AFTER_SECONDS \((\d+) \* 60\)/.exec(main)[1] * 60, readings.READING_MAX_AGE_SEC);
  assert.equal(/#define LOOP_WARN_MINUTES (\d+)/.exec(main)[1] * 60, readings.LOOP_MAX_AGE_SEC);
});

test('glucose is withdrawn after 15 minutes, leaving only when it was taken', function () {
  assert.ok(read([entry(900, 112)]).p.glucose);
  var old = read([entry(901, 112), entry(1200, 108)]);
  assert.deepEqual(Object.keys(old.p).sort(), ['reading_time']);
  assert.equal(old.p.reading_time.timestamp.value, NOW - 901);
  assert.ok(old.until > NOW * 1000);   // worth asking again soon
});

test('a reading from the future beyond a clock error is never offered', function () {
  assert.ok(read([entry(-299, 112)]).p.glucose);
  assert.deepEqual(Object.keys(read([entry(-301, 112)]).p), []);
  var forged = { bgMgdl: 112, bgEpoch: NOW + 3600, delta: 0, trend: 5, points: [] };
  assert.deepEqual(Object.keys(readings.readingEnvelope(forged, opts()).instances[0].properties), []);
});

test('no readings at all still gives a well-formed answer', function () {
  assert.deepEqual(Object.keys(read([]).p), []);
  assert.deepEqual(Object.keys(loop(null).p), []);
});

test('an unknown display unit gives no glucose rather than a guess', function () {
  var r = read([entry(120, 112), entry(420, 108)], { mmol: null });
  assert.deepEqual(Object.keys(r.p).sort(), ['reading_time', 'trend']);
  var l = loop(status({ eventualMgdl: 98, cobG: 24, loopEpoch: NOW - 60 }), { mmol: null });
  assert.equal('eventual' in l.p, false);
  assert.equal(l.p.cob.shortText.text, '24g');
});

test('a delta across too long a gap is left out, as on the watch', function () {
  assert.equal('delta' in read([entry(60, 112), entry(60 + 901, 100)]).p, false);
});

test('an unknown trend is left out', function () {
  assert.equal('trend' in read([entry(60, 112, 'NOT COMPUTABLE')]).p, false);
});

test('history keeps exact values at their real times, with gaps', function () {
  var h = read([entry(120, 113), entry(420, 115), entry(1320, 131)]).p.history.series;
  assert.equal(h.stepSec, 300);
  assert.equal(h.numericValue.values.length, 24);
  assert.equal(h.start % 300, 0);
  function at(ago) { return h.numericValue.values[Math.floor((NOW - ago - h.start) / 300)]; }
  assert.equal(at(120), 113);          // not halved like the watch's bytes
  assert.equal(at(420), 115);
  assert.equal(at(720), null);         // never interpolated
  assert.equal(at(1320), 131);
  assert.ok(h.start + 24 * 300 > NOW && h.start + 23 * 300 <= NOW);
});

test('loop figures from a real-shaped upload', function () {
  var l = loop(model.parseDeviceStatus(FIXTURE, NOW));
  assert.equal(l.p.iob.shortText.text, '1.91U');
  assert.equal(l.p.iob.numericValue.value, 1.91);
  assert.equal(l.p.cob.shortText.text, '24g');
  assert.equal(l.p.eventual.shortText.text, '98');
  assert.equal(l.p.reservoir.shortText.text, '143U');
  assert.deepEqual(l.p.pump_battery.numericValue, { value: 87, unit: '%', min: 0, max: 100 });
  assert.equal(l.p.last_loop.shortText.text, '12:00');
});

test('zero and negative IOB and zero COB are readings, not absences', function () {
  assert.equal(loop(status({ iobX100: 0, iobEpoch: NOW })).p.iob.shortText.text, '0.00U');
  assert.equal(loop(status({ iobX100: -32, iobEpoch: NOW })).p.iob.shortText.text, '-0.32U');
  assert.equal(loop(status({ cobG: 0, loopEpoch: NOW })).p.cob.shortText.text, '0g');
});

test('loop figures are withdrawn after 14 minutes, each by its own time', function () {
  var base = { iobX100: 100, cobG: 10, eventualMgdl: 98, reservoirX10: 500, pumpBattery: 50 };
  function at(loopAge, iobAge, pumpAge) {
    var over = { loopEpoch: NOW - loopAge, iobEpoch: NOW - iobAge, pumpEpoch: NOW - pumpAge };
    for (var k in base) over[k] = base[k];
    return Object.keys(loop(status(over)).p).sort();
  }
  assert.deepEqual(at(840, 840, 840), ['cob', 'eventual', 'iob', 'last_loop', 'pump_battery', 'reservoir']);
  assert.deepEqual(at(841, 841, 841), ['last_loop']);
  // A pump record older than a fresh loop run is not made current by it.
  assert.deepEqual(at(60, 60, 3600), ['cob', 'eventual', 'iob', 'last_loop']);
  assert.deepEqual(at(60, 3600, 60), ['cob', 'eventual', 'last_loop', 'pump_battery', 'reservoir']);
});

test('a figure with no time is withheld', function () {
  var l = loop(status({ iobX100: 100, cobG: 10, eventualMgdl: 98, reservoirX10: 500, pumpBattery: 50 }));
  assert.deepEqual(Object.keys(l.p), []);
});

test('the answer expires with whichever figure goes stale first', function () {
  var l = loop(status({ iobX100: 100, iobEpoch: NOW - 600, pumpBattery: 50, pumpEpoch: NOW - 60 }));
  assert.equal(l.until, (NOW - 600 + 840) * 1000);
});

test('short text is short enough for a small slot', function () {
  var all = [
    read([entry(60, 400, 'TripleUp'), entry(360, 40)], { mmol: true }).p,
    read([entry(60, 40, 'TripleDown'), entry(360, 400)]).p,
    loop(status({ iobX100: -1234, iobEpoch: NOW, cobG: 250, loopEpoch: NOW, eventualMgdl: 400, reservoirX10: 3150,
                  pumpEpoch: NOW, pumpBattery: 100 })).p,
  ];
  all.forEach(function (p) {
    for (var k in p) {
      if (p[k].shortText) assert.ok(p[k].shortText.text.length <= 7, k + ': ' + p[k].shortText.text);
    }
  });
});

test('each reading is labelled as itself, even once withdrawn', function () {
  var expected = { glucose: 'Glucose', delta: 'Delta', trend: 'Trend', reading_time: 'Time', history: 'History' };
  for (var k in expected) {
    assert.equal(read([entry(120, 112), entry(420, 108)], { requested: ['name', k] }).p.name.shortText.text, expected[k]);
    assert.equal(read([entry(120, 112)], { requested: [k] }).p.name.shortText.text, expected[k]);
    assert.equal(read([entry(2000, 112)], { requested: ['name', k] }).p.name.shortText.text, expected[k]);
  }
  var ds = model.parseDeviceStatus(FIXTURE, NOW);
  var loops = { iob: 'IOB', cob: 'COB', eventual: 'Eventual', reservoir: 'Reservoir', pump_battery: 'Pump bat', last_loop: 'Loop' };
  for (var l in loops) assert.equal(loop(ds, { requested: ['name', l] }).p.name.shortText.text, loops[l]);
});

test('with several readings asked for, or none named, no label is put on them all', function () {
  [null, undefined, [], ['name'], ['glucose', 'trend'], ['name', 'glucose', 'trend'], ['constructor']].forEach(function (r) {
    assert.equal('name' in read([entry(120, 112)], { requested: r }).p, false, JSON.stringify(r));
  });
});

test('every reading offered has a label', function () {
  var sources = JSON.parse(fs.readFileSync(path.join(__dirname, '..', 'package.json'), 'utf8')).pebble.plugin.sources;
  sources.forEach(function (s) {
    Object.keys(s.properties).forEach(function (p) {
      if (p !== 'name') assert.ok(readings.labelFor(['name', p]), p);
    });
  });
});

test('arrows only for a face that asks for pictures, and beside the words', function () {
  assert.equal('icon' in read([entry(120, 112)]).p.trend, false);
  var t = read([entry(120, 112, 'SingleUp')], { iconPixelSize: { w: 40, h: 40 } }).p.trend;
  assert.equal(t.shortText.text, 'Rising');
  assert.equal(t.icon.width, 40);
  assert.equal(t.image.height, 40);
});

test('with no current trend, pictures become the dash rather than nothing', function () {
  var size = { w: 40, h: 40 };
  var none = require('../src/plugin/arrow').pictures(null, size);
  function trend(list) { return read(list, { iconPixelSize: size }).p.trend; }
  assert.deepEqual(trend([entry(901, 112, 'SingleUp')]), none);                 // stale
  assert.deepEqual(trend([entry(-301, 112, 'SingleUp')]), none);                // impossible
  assert.deepEqual(trend([]), none);                                            // nothing
  assert.deepEqual(trend([entry(60, 112, 'NOT COMPUTABLE')]), none);            // not known
  assert.notDeepEqual(trend([entry(900, 112, 'SingleUp')]).icon, none.icon);    // still current
});

test('a gauge runs over the target range, and there is none without one', function () {
  var ds = status({ eventualMgdl: 98, loopEpoch: NOW });
  var range = { low: 81, high: 135 };
  assert.equal(read([entry(60, 112)], { range: range }).p.glucose.numericValue.min, 81);
  assert.equal(loop(ds, { range: range, mmol: true }).p.eventual.numericValue.max, 7.5);
  [null, { low: null, high: null }].forEach(function (r) {
    assert.deepEqual(read([entry(60, 112)], { range: r }).p.glucose.numericValue, { value: 112, unit: 'mg/dL' });
    assert.deepEqual(loop(ds, { range: r }).p.eventual.numericValue, { value: 98, unit: 'mg/dL' });
  });
  // The graph's scale is not the gauge's: readings outside the range still fit on it.
  assert.equal(read([entry(60, 112)], { range: range }).p.history.series.numericValue.max, 400);
});
