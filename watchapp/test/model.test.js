// Tests for src/pkjs/model.js. Run from the repo root with:
//   node --test watchapp/test/
// The fixtures are hand-written to the shape AAPS uploads; no real data.

var test = require('node:test');
var assert = require('node:assert/strict');
var path = require('path');
var fs = require('fs');

var model = require('../src/pkjs/model');
var nightscout = require('../src/pkjs/nightscout');

function fixture(name) {
  return JSON.parse(fs.readFileSync(path.join(__dirname, 'fixtures', name), 'utf8'));
}

function sec(iso) {
  return Math.floor(Date.parse(iso) / 1000);
}

// 12:02:00 puts the newest bucket at 12:00-12:05 (index 23) and the oldest at
// 10:05-10:10 (index 0).
var NOW = sec('2026-11-22T12:02:00Z');

function entry(iso, sgv, direction) {
  return { type: 'sgv', sgv: sgv, date: Date.parse(iso), direction: direction };
}

test('history byte encoding', function () {
  assert.equal(model.encodeHistoryByte(null), 0);
  assert.equal(model.encodeHistoryByte(0), 0);
  assert.equal(model.encodeHistoryByte(1), 1);  // never collides with "no data"
  assert.equal(model.encodeHistoryByte(112), 56);
  assert.equal(model.encodeHistoryByte(900), 255);
});

test('IOB byte encoding keeps 0 for no data and handles negatives', function () {
  assert.equal(model.encodeIobByte(null), 0);
  assert.equal(model.encodeIobByte(0), model.IOB_BYTE_OFFSET);  // 0 U is a reading
  assert.equal(model.encodeIobByte(191), 19 + model.IOB_BYTE_OFFSET);
  assert.equal(model.encodeIobByte(-32), -3 + model.IOB_BYTE_OFFSET);
  assert.equal(model.encodeIobByte(-900), 1);
  assert.equal(model.encodeIobByte(5000), 255);
});

test('insulin byte encoding never rounds a real bolus away', function () {
  assert.equal(model.encodeInsulinByte(0), 0);
  assert.equal(model.encodeInsulinByte(0.04), 1);
  assert.equal(model.encodeInsulinByte(4.5), 45);
  assert.equal(model.encodeInsulinByte(40), 255);
});

test('toBuckets: grid edges and latest-wins', function () {
  var pts = [
    { t: sec('2026-11-22T10:05:00Z'), v: 100 },  // first second of the oldest bucket
    { t: sec('2026-11-22T10:04:59Z'), v: 300 },  // just outside the window
    { t: sec('2026-11-22T11:00:30Z'), v: 120 },
    { t: sec('2026-11-22T11:03:30Z'), v: 140 },  // same bucket, newer: wins
    { t: sec('2026-11-22T12:01:00Z'), v: 200 },
  ];
  var b = model.toBuckets(pts, NOW, model.encodeHistoryByte);
  assert.equal(b.length, model.HISTORY_BUCKETS);
  assert.equal(b[0], 50);
  assert.equal(b[11], 70);
  assert.equal(b[23], 100);
  assert.equal(b.filter(function (x) { return x !== 0; }).length, 3);
});

test('resolveTrend maps directions and falls back to the delta', function () {
  assert.equal(model.resolveTrend('Flat', 0), model.Trend.FLAT);
  assert.equal(model.resolveTrend('DoubleUp', null), model.Trend.DOUBLE_UP);
  assert.equal(model.resolveTrend('NOT COMPUTABLE', -10), model.Trend.SINGLE_DOWN);
  assert.equal(model.resolveTrend('RATE OUT OF RANGE', 20), model.Trend.DOUBLE_UP);
  assert.equal(model.resolveTrend(undefined, 4), model.Trend.FORTY_FIVE_UP);
  assert.equal(model.resolveTrend(undefined, null), model.Trend.NONE);
});

test('computeDelta across 5, 10 and 20 minute gaps', function () {
  var t = NOW;
  assert.equal(model.computeDelta({ t: t, v: 120 }, { t: t - 300, v: 112 }), 8);
  assert.equal(model.computeDelta({ t: t, v: 120 }, { t: t - 600, v: 100 }), 10);
  assert.equal(model.computeDelta({ t: t, v: 120 }, { t: t - 1200, v: 100 }), null);
  assert.equal(model.computeDelta({ t: t, v: 120 }, null), null);
});

test('parseEntries: current reading, delta, dedupe of a second uploader', function () {
  var entries = [
    entry('2026-11-22T12:00:00Z', 112, 'Flat'),
    entry('2026-11-22T12:00:00Z', 112, 'Flat'),   // same reading from another uploader
    entry('2026-11-22T11:55:00Z', 115, 'Flat'),
    entry('2026-11-22T11:40:00Z', 130, 'FortyFiveDown'),
    { type: 'mbg', mbg: 140, date: Date.parse('2026-11-22T11:58:00Z') },  // fingerstick, ignored
  ];
  var r = model.parseEntries(entries, NOW);
  assert.equal(r.bgMgdl, 112);
  assert.equal(r.bgEpoch, sec('2026-11-22T12:00:00Z'));
  assert.equal(r.delta, -3);
  assert.equal(r.trend, model.Trend.FLAT);
  assert.equal(r.history[23], 56);
  assert.equal(r.history[22], 57);
  assert.equal(r.history[21], 0);  // gap stays a gap
  assert.equal(r.history[19], 65);
});

test('parseEntries lists readings newest first, one per reading, capped', function () {
  var entries = [
    entry('2026-11-22T12:00:00Z', 112, 'Flat'),
    entry('2026-11-22T12:00:20Z', 112, 'Flat'),   // a second uploader, 20 s off
    entry('2026-11-22T11:55:00Z', 115, 'Flat'),
  ];
  var list = unpack(model.parseEntries(entries, NOW).list);
  assert.deepEqual(list.map(function (e) { return e.v; }), [112, 115]);
  assert.equal(list[0].t, sec('2026-11-22T12:00:20Z'));

  var many = [];
  for (var i = 0; i < 40; i++) many.push(entry(new Date((NOW - 60 - i * 60) * 1000).toISOString(), 100 + i));
  var capped = unpack(model.parseEntries(many, NOW).list);
  assert.equal(capped.length, model.READING_LIST_MAX);
  assert.equal(capped[0].v, 100);
});

// What Pebble's Dictionary takes: a count byte, then per tuple a 4-byte key,
// a type byte and a 2-byte length before the data. PebbleKit JS sends numbers
// as int32.
function dictBytes(msg) {
  var n = 1;
  for (var k in msg) {
    var v = msg[k];
    n += 7 + (typeof v === 'number' ? 4 : typeof v === 'string' ? Buffer.byteLength(v) + 1 : v.length);
  }
  return n;
}

test('a message with every list full still fits the watch inbox', function () {
  var readings = [];
  for (var i = 0; i < 30; i++) readings.push(entry(new Date((NOW - 60 - i * 300) * 1000).toISOString(), 150));
  var docs = [];
  for (var j = 0; j < 40; j++) {
    docs.push({ insulin: 0.4, carbs: 20, created_at: new Date((NOW - 600 - j * 600) * 1000).toISOString() });
  }
  var msg = model.buildMessage({
    status: model.parseStatus(fixture('status-mmol.json')),
    entries: model.parseEntries(readings, NOW),
    deviceStatus: model.parseDeviceStatus(fixture('devicestatus-aaps.json'), NOW),
    treatments: model.parseTreatments(fixture('treatments-aaps.json'), NOW),
    ages: { cage: NOW, sage: NOW, iage: NOW, bage: NOW },
    bolusList: model.parseBolusList(docs, NOW),
    carbList: model.parseCarbList(docs, NOW),
  });
  msg.PROFILE_TEXT = 'x'.repeat(23);   // the longest the watch keeps
  msg.LOOP_REASON = 'x'.repeat(31);
  msg.STATUS_TEXT = 'x'.repeat(31);
  msg.REFRESH_ID = NOW;
  assert.equal(msg.READING_LIST.length, model.READING_LIST_MAX * model.LIST_ENTRY_BYTES);
  assert.ok(dictBytes(msg) <= 1024, 'message is ' + dictBytes(msg) + ' bytes');
  console.log('worst-case message: ' + dictBytes(msg) + ' bytes');
});

test('parseEntries returns null when there is nothing usable', function () {
  assert.equal(model.parseEntries([], NOW), null);
  assert.equal(model.parseEntries([{ type: 'sgv', sgv: 0, date: NOW * 1000 }], NOW), null);
});

test('toFutureBuckets drops past points and keeps index alignment', function () {
  var start = sec('2026-11-22T12:00:00Z');
  var values = [112, 110, 0, 106, 104, 102, 100, 99, 98, 97, 96, 95, 94, 93, 92];
  var f = model.toFutureBuckets(values, start, NOW);
  assert.equal(f.length, model.FUTURE_BUCKETS);
  assert.equal(f[0], 55);   // 12:05 is values[1]
  assert.equal(f[1], 0);    // the invalid 0 stays in place as a gap...
  assert.equal(f[2], 53);   // ...so 12:15 is still values[3]
  assert.equal(f[11], 47);  // 13:00 is values[12]
  assert.deepEqual(model.toFutureBuckets([], start, NOW), new Array(12).fill(0));
});

test('parseDeviceStatus reads an AAPS upload', function () {
  var ds = model.parseDeviceStatus(fixture('devicestatus-aaps.json'), NOW);
  assert.equal(ds.iobX100, 191);
  assert.equal(ds.cobG, 24);
  assert.equal(ds.loopState, 2);
  assert.equal(ds.loopEpoch, sec('2026-11-22T12:00:05Z'));
  assert.equal(ds.pumpBattery, 87);
  assert.equal(ds.reservoirX10, 1430);
  assert.equal(ds.basalX100, 85);
  assert.equal(ds.tbrActive, true);
  assert.equal(ds.profileText, 'Default (90%)');
  // Enacted had no predBGs, so they come from the matching suggestion.
  assert.equal(ds.predIob[0], 55);
  assert.equal(ds.predUam[0], 57);
  assert.equal(ds.iobHistory[23], 19 + model.IOB_BYTE_OFFSET);
  assert.equal(ds.iobHistory[22], 21 + model.IOB_BYTE_OFFSET);
  assert.equal(ds.iobHistory[17], -3 + model.IOB_BYTE_OFFSET);
  assert.equal(ds.iobHistory[0], 0);
});

test('parseDeviceStatus reads the details-screen fields', function () {
  var ds = model.parseDeviceStatus(fixture('devicestatus-aaps.json'), NOW);
  // The enacted result has none of these; they come from the suggestion.
  assert.equal(ds.eventualMgdl, 98);
  assert.equal(ds.targetMgdl, 100);
  assert.equal(ds.sensX100, 110);
  assert.equal(ds.reasonText, 'ISF 50 CR 8 Dev -9 BGI -1.2');
  // Pump clock 12:00:00 plus 28 minutes remaining.
  assert.equal(ds.tbrEndEpoch, sec('2026-11-22T12:28:00Z'));
});

test('compactReason keeps the glanceable parts and fits the watch buffer', function () {
  assert.equal(model.compactReason('COB: 0, Dev: -0.5, BGI: -0.07, ISF: 2.8, CR: 8, Target: 5.6'),
               'ISF 2.8 CR 8 Dev -0.5 BGI -0.07');
  assert.equal(model.compactReason('Eventual BG 98 >= 100'), null);
  assert.equal(model.compactReason(''), null);
  assert.equal(model.compactReason(undefined), null);
  var long = model.compactReason('Dev: -123.45, BGI: -12.345, ISF: 123.45, CR: 12.345');
  assert.ok(long.length <= 31);
});

test('newestEventEpoch picks the latest change across event types', function () {
  var start = [{ eventType: 'Sensor Start', created_at: '2026-11-15T09:00:00Z' }];
  var change = [{ eventType: 'Sensor Change', created_at: '2026-11-16T09:00:00Z' }];
  assert.equal(model.newestEventEpoch([start, change], NOW), sec('2026-11-16T09:00:00Z'));
  assert.equal(model.newestEventEpoch([[], []], NOW), null);
  assert.equal(model.newestEventEpoch([], NOW), null);
  // A change logged in the future is a typo, not something to count down to.
  var future = [{ created_at: '2026-11-23T12:00:00Z' }];
  assert.equal(model.newestEventEpoch([future, start], NOW), sec('2026-11-15T09:00:00Z'));
});

function unpack(bytes) {
  var out = [];
  for (var i = 0; i + 6 <= bytes.length; i += 6) {
    out.push({
      t: bytes[i] | (bytes[i + 1] << 8) | (bytes[i + 2] << 16) | (bytes[i + 3] * 16777216),
      v: bytes[i + 4] | (bytes[i + 5] << 8),
    });
  }
  return out;
}

test('parseBolusList lists every insulin entry, SMBs flagged, newest first, deduped', function () {
  var list = unpack(model.parseBolusList([
    { insulin: 4.5, created_at: '2026-11-22T11:20:00Z', eventType: 'Meal Bolus' },
    { insulin: 0.3, created_at: '2026-11-22T11:50:00Z', isSMB: true },
    { insulin: 0.2, created_at: '2026-11-22T11:52:00Z', type: 'SMB' },
    { insulin: 1.25, created_at: '2026-11-22T08:00:00Z', eventType: 'Correction Bolus' },
    { insulin: 1.25, created_at: '2026-11-22T08:00:00Z', eventType: 'Correction Bolus' },
    { insulin: 2, created_at: '2026-11-23T08:00:00Z' },  // future: ignored
    { carbs: 30, created_at: '2026-11-22T11:00:00Z' },
  ], NOW));
  var SMB = model.SMB_FLAG;
  assert.deepEqual(list, [
    { t: sec('2026-11-22T11:52:00Z'), v: 20 | SMB },
    { t: sec('2026-11-22T11:50:00Z'), v: 30 | SMB },
    { t: sec('2026-11-22T11:20:00Z'), v: 450 },
    { t: sec('2026-11-22T08:00:00Z'), v: 125 },
  ]);
});

test('parseCarbList caps at CARB_LIST_MAX and packs epochs exactly', function () {
  var docs = [];
  for (var i = 0; i < 15; i++) {
    docs.push({ carbs: 10 + i, created_at: new Date((NOW - i * 3600) * 1000).toISOString() });
  }
  var bytes = model.parseCarbList(docs, NOW);
  assert.equal(bytes.length, model.CARB_LIST_MAX * model.LIST_ENTRY_BYTES);
  var list = unpack(bytes);
  assert.equal(list[0].t, NOW);
  assert.equal(list[0].v, 10);
  assert.equal(list[11].v, 21);
});

test('parseBolusList caps at BOLUS_LIST_MAX', function () {
  var docs = [];
  for (var i = 0; i < 30; i++) {
    docs.push({ insulin: 0.1, isSMB: true, created_at: new Date((NOW - i * 300) * 1000).toISOString() });
  }
  assert.equal(model.parseBolusList(docs, NOW).length, model.BOLUS_LIST_MAX * model.LIST_ENTRY_BYTES);
});

test('an empty list is one zero byte, not nothing', function () {
  assert.deepEqual(model.parseCarbList([], NOW), [0]);
  assert.deepEqual(model.parseBolusList([{ carbs: 20, created_at: '2026-11-22T11:00:00Z' }], NOW), [0]);
});

test('parseDeviceStatus: oref0 iob array, suggestion only, no pump', function () {
  var ds = model.parseDeviceStatus([{
    created_at: '2026-11-22T12:00:30Z',
    openaps: {
      iob: [{ iob: 0.5, time: '2026-11-22T12:00:00Z' }, { iob: 0.4 }],
      suggested: { timestamp: '2026-11-22T12:00:00Z', COB: 0 },
    },
  }], NOW);
  assert.equal(ds.iobX100, 50);
  assert.equal(ds.loopState, 1);
  assert.equal(ds.cobG, 0);
  assert.equal(ds.basalX100, null);
  assert.equal(ds.predIob, null);
  assert.equal(ds.eventualMgdl, null);
  assert.equal(ds.reasonText, null);
  assert.equal(ds.tbrEndEpoch, null);
});

test('parseDeviceStatus on a CGM-only site is all null', function () {
  var ds = model.parseDeviceStatus([{ created_at: '2026-11-22T12:00:00Z', uploaderBattery: 80 }], NOW);
  assert.equal(ds.iobX100, null);
  assert.equal(ds.loopEpoch, null);
  assert.equal(ds.iobHistory, null);
});

test('parseTreatments splits SMBs from boluses and sums per bucket', function () {
  var tr = model.parseTreatments(fixture('treatments-aaps.json'), NOW);
  assert.equal(tr.smb[21], 5);     // 0.3 + 0.2 U in 11:50-11:55
  assert.equal(tr.bolus[15], 58);  // 4.5 + 1.25 U in 11:20-11:25
  assert.equal(tr.bolus[21], 0);
  assert.equal(tr.smb[15], 0);
  assert.equal(tr.bolus.reduce(function (a, b) { return a + b; }), 58);  // 08:00 is out of window
  assert.equal(tr.profileText, 'Default (90%)');
  assert.equal(tr.tempProfile, true);
});

test('parseTreatments with no insulin leaves bolus fields null', function () {
  var tr = model.parseTreatments([{ eventType: 'Note', created_at: '2026-11-22T12:00:00Z' }], NOW);
  assert.equal(tr.bolus, null);
  assert.equal(tr.smb, null);
  assert.equal(tr.profileText, null);
});

test('thresholds on a mmol site are normalised to mg/dL', function () {
  var s = model.parseStatus(fixture('status-mmol.json'));
  assert.equal(s.mmol, true);
  assert.equal(s.highMgdl, 180);
  assert.equal(s.lowMgdl, 70);
  var mg = model.parseStatus({ settings: { units: 'mg/dl', thresholds: { bgTargetTop: 180, bgTargetBottom: 72 } } });
  assert.equal(mg.mmol, false);
  assert.equal(mg.highMgdl, 180);
  assert.equal(mg.lowMgdl, 72);
});

test('buildMessage leaves out what could not be read', function () {
  var entries = model.parseEntries([entry('2026-11-22T12:00:00Z', 112, 'Flat')], NOW);
  var msg = model.buildMessage({ status: null, entries: entries, deviceStatus: null, treatments: null });
  assert.equal(msg.BG_MGDL, 112);
  assert.equal(msg.HISTORY_STEP_MIN, 5);
  assert.equal('DELTA_MGDL' in msg, false);
  assert.equal('UNITS_MMOL' in msg, false);  // unknown status must not flip units
  assert.equal('IOB_X100' in msg, false);
  assert.equal('BASAL_X100' in msg, false);
  assert.equal('EVENTUAL_MGDL' in msg, false);
  assert.equal('LOOP_REASON' in msg, false);
  assert.equal('CAGE_EPOCH' in msg, false);
  assert.equal('BOLUS_LIST' in msg, false);
  assert.equal('CARB_LIST' in msg, false);
  assert.equal(model.buildMessage({ entries: null }), null);
});

test('buildMessage with everything present', function () {
  var msg = model.buildMessage({
    status: model.parseStatus(fixture('status-mmol.json')),
    entries: model.parseEntries([
      entry('2026-11-22T12:00:00Z', 112, 'Flat'),
      entry('2026-11-22T11:55:00Z', 115, 'Flat'),
    ], NOW),
    deviceStatus: model.parseDeviceStatus(fixture('devicestatus-aaps.json'), NOW),
    treatments: model.parseTreatments(fixture('treatments-aaps.json'), NOW),
    ages: { cage: sec('2026-11-20T08:00:00Z'), sage: sec('2026-11-16T09:00:00Z'), iage: null },
  });
  assert.equal(msg.EVENTUAL_MGDL, 98);
  assert.equal(msg.TARGET_MGDL, 100);
  assert.equal(msg.SENS_X100, 110);
  assert.equal(msg.LOOP_REASON, 'ISF 50 CR 8 Dev -9 BGI -1.2');
  assert.equal(msg.TBR_END_EPOCH, sec('2026-11-22T12:28:00Z'));
  assert.equal(msg.CAGE_EPOCH, sec('2026-11-20T08:00:00Z'));
  assert.equal(msg.SAGE_EPOCH, sec('2026-11-16T09:00:00Z'));
  assert.equal('IAGE_EPOCH' in msg, false);  // none on record
  assert.equal('BAGE_EPOCH' in msg, false);  // not fetched
  assert.equal(msg.UNITS_MMOL, 1);
  assert.equal(msg.LOW_MGDL, 70);
  assert.equal(msg.DELTA_MGDL, -3);
  assert.equal(msg.TBR_ACTIVE, 1);
  assert.equal(msg.TEMP_PROFILE, 1);
  assert.equal(msg.BOLUS_HISTORY.length, 24);
  assert.equal(msg.SMB_HISTORY.length, 24);
  assert.ok(msg.PROFILE_TEXT.length <= 23);
});

test('statusForHttp messages fit the watch buffer', function () {
  [0, 401, 403, 404, 500, -1].forEach(function (code) {
    assert.ok(model.statusForHttp(code).length < 32, String(code));
  });
});

test('nextPollDelayMs aims just past the next reading, within limits', function () {
  var bg = NOW;
  assert.equal(model.nextPollDelayMs(bg, bg * 1000 + 60 * 1000), 260 * 1000);
  assert.equal(model.nextPollDelayMs(bg, bg * 1000 + 310 * 1000), 30 * 1000);
  // Overdue: every 30 s at first, easing off to every 2 min.
  assert.equal(model.nextPollDelayMs(bg, bg * 1000 + 350 * 1000), 30 * 1000);
  assert.equal(model.nextPollDelayMs(bg, bg * 1000 + 500 * 1000), 90 * 1000);
  assert.equal(model.nextPollDelayMs(bg, bg * 1000 + 20 * 60 * 1000), 120 * 1000);
  assert.equal(model.nextPollDelayMs(0, 0), 60 * 1000);
});

test('normaliseBaseUrl tidies what people paste', function () {
  assert.equal(nightscout.normaliseBaseUrl(' my.site.example/ '), 'https://my.site.example');
  assert.equal(nightscout.normaliseBaseUrl('https://my.site.example/api/v1/'), 'https://my.site.example');
  assert.equal(nightscout.normaliseBaseUrl('http://10.0.0.2:1337'), 'http://10.0.0.2:1337');
  assert.equal(nightscout.normaliseBaseUrl(''), '');
});

test('buildUrl encodes the find query and appends the token', function () {
  var url = nightscout.buildUrl('https://s.example', 'ro-abc', '/api/v1/entries/sgv.json',
                                { 'find[date][$gte]': 1, count: 2 });
  assert.equal(url, 'https://s.example/api/v1/entries/sgv.json?find%5Bdate%5D%5B%24gte%5D=1&count=2&token=ro-abc');
});

test('a typed range end: either unit, forgiving about format, strict about sense', function () {
  var ok = { '5': 90, '5.0': 90, '5,5': 99, ' 9 ': 162, '9.': 162, '90': 90, '162': 162, '39.9': null, '40': 40, '400': 400,
             '22.2': 400, '2.2': 40 };
  for (var k in ok) assert.equal(model.parseRangeValue(k), ok[k], k);
  ['', ' ', null, undefined, 'abc', '-5', '5.0.0', '1e2', '2', '401', '0', 'NaN', '5 - 9', {}].forEach(function (v) {
    assert.equal(model.parseRangeValue(v), null, String(v));
  });
  assert.equal(model.parseRangeValue(7), 126);
});

test('the range: your own, else Nightscout\'s, else 5.0 to 9.0', function () {
  var ns = { lowMgdl: 81, highMgdl: 135 };
  var none = { lowMgdl: null, highMgdl: null };
  function r(low, high, status) { return model.resolveRange({ low: low, high: high }, status); }
  assert.deepEqual(r(null, null, ns), { low: 81, high: 135 });
  assert.deepEqual(r(99, 153, ns), { low: 99, high: 153 });
  assert.deepEqual(r(99, null, ns), { low: 99, high: 135 });
  assert.deepEqual(r(null, 153, ns), { low: 81, high: 153 });
  assert.deepEqual(r(null, null, none), { low: 90, high: 162 });
  assert.deepEqual(r(null, null, { lowMgdl: 70, highMgdl: null }), { low: 70, high: 162 });
  assert.deepEqual(r(99, null, none), { low: 99, high: 162 });
  assert.deepEqual(model.resolveRange(undefined, ns), { low: 81, high: 135 });
});

test('a range the wrong way round is ignored, wherever it comes from', function () {
  var ns = { lowMgdl: 81, highMgdl: 135 };
  assert.deepEqual(model.resolveRange({ low: 162, high: 90 }, ns), { low: 81, high: 135 });
  assert.deepEqual(model.resolveRange({ low: 90, high: 90 }, ns), { low: 81, high: 135 });
  assert.deepEqual(model.resolveRange({ low: 180, high: null }, ns), { low: 81, high: 135 });
  assert.deepEqual(model.resolveRange({ low: null, high: 70 }, ns), { low: 81, high: 135 });
  assert.deepEqual(model.resolveRange(null, { lowMgdl: 180, highMgdl: 72 }), { low: 90, high: 162 });
  assert.deepEqual(model.resolveRange(null, { lowMgdl: 200, highMgdl: null }), { low: 90, high: 162 });
});

test('before Nightscout has answered, only a whole range of your own is known', function () {
  assert.deepEqual(model.resolveRange({ low: 99, high: 153 }, null), { low: 99, high: 153 });
  [{ low: 99, high: null }, { low: null, high: null }, { low: 162, high: 90 }, null].forEach(function (c) {
    assert.deepEqual(model.resolveRange(c, null), { low: null, high: null });
  });
});

test('the watch is sent both ends of the range or neither', function () {
  var entries = model.parseEntries([entry('2026-11-22T12:00:00Z', 112, 'Flat')], NOW);
  function ends(range, status) {
    var m = model.buildMessage({ entries: entries, customRange: range, status: status });
    return [m.LOW_MGDL, m.HIGH_MGDL];
  }
  var ns = model.parseStatus(fixture('status-mmol.json'));
  assert.deepEqual(ends({ low: 90, high: 144 }, ns), [90, 144]);
  assert.deepEqual(ends(null, ns), [70, 180]);
  assert.deepEqual(ends(null, model.parseStatus({ settings: { units: 'mmol' } })), [90, 162]);
  assert.deepEqual(ends({ low: 90, high: null }, null), [undefined, undefined]);
});

test('the fallback range is the same on the watch', function () {
  var main = fs.readFileSync(path.join(__dirname, '..', 'src', 'c', 'main.c'), 'utf8');
  var init = main.substring(main.indexOf('static void init(void)'));
  assert.equal(Number(/s_snap\.low_mgdl = (\d+);/.exec(init)[1]), model.DEFAULT_LOW_MGDL);
  assert.equal(Number(/s_snap\.high_mgdl = (\d+);/.exec(init)[1]), model.DEFAULT_HIGH_MGDL);
});

test('a long profile name is cut to the watch buffer between letters, not inside one', function () {
  var at = Date.now();
  function profile(name) {
    return model.buildMessage({
      status: null, entries: { bgMgdl: 100, bgEpoch: Math.floor(at / 1000) }, treatments: { profileText: name },
    }).PROFILE_TEXT;
  }
  assert.equal(profile('Повседневный (90%)'), 'Повседневны');
  assert.equal(profile('Профиль (90%)'), 'Профиль (90%)');
  assert.equal(profile('x'.repeat(30)), 'x'.repeat(23));
});
