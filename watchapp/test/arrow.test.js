// Tests for src/plugin/arrow.js: that the Pebble app will accept the pictures, and
// that they point the right way.

var test = require('node:test');
var assert = require('node:assert/strict');
var fs = require('fs');
var path = require('path');

var arrow = require('../src/plugin/arrow');
var Trend = require('../src/pkjs/model').Trend;

function square(n) { return { w: n, h: n }; }

// Rows of palette indexes.
function decode(b) {
  var bytes = Buffer.from(b.pixels, 'base64');
  var stride = Math.ceil(b.width / 2);
  var rows = [];
  for (var y = 0; y < b.height; y++) {
    var row = [];
    for (var x = 0; x < b.width; x++) {
      var byte = bytes[y * stride + (x >> 1)];
      row.push(x % 2 === 0 ? byte >> 4 : byte & 15);
    }
    rows.push(row);
  }
  return rows;
}

// The Pebble app's own checks (bitmapProblem in ShapeValidation.kt).
function accepted(b, size) {
  var pixels = Buffer.from(b.pixels, 'base64');
  var palette = Buffer.from(b.palette, 'base64');
  return b.width > 0 && b.height > 0 && b.width <= size.w && b.height <= size.h &&
    pixels.length === Math.floor((b.width + 1) / 2) * b.height && palette.length >= 1 && palette.length <= 16 &&
    decode(b).every(function (r) { return r.every(function (i) { return i < palette.length; }); });
}

function ink(b, index) {
  var out = [];
  decode(b).forEach(function (row, y) { row.forEach(function (i, x) { if (i === index) out.push([x, y]); }); });
  return out;
}

test('every picture is one the Pebble app accepts, at any size', function () {
  [8, 9, 15, 16, 25, 32, 40, 41, 64, 101].forEach(function (n) {
    for (var t = -1; t <= 9; t++) {
      var p = arrow.pictures(t, square(n));
      assert.ok(accepted(p.icon, square(n)) && accepted(p.image, square(n)), t + ' at ' + n);
      assert.ok(ink(p.icon, 1).length >= 5 && ink(p.image, 2).length >= 3, t + ' at ' + n + ' is drawn');
    }
  });
});

test('pictures fit whatever was asked for', function () {
  assert.equal(arrow.pictures(5, { w: 60, h: 24 }).icon.width, 24);
  assert.equal(arrow.pictures(5, { w: 20.9, h: 30 }).icon.width, 20);
  assert.equal(arrow.pictures(5, square(5000)).icon.width, 260);
  [null, undefined, {}, { w: 0, h: 40 }, { w: -4, h: 40 }, { w: 'x', h: 40 }, square(7), square(NaN)].forEach(function (s) {
    assert.equal(arrow.pictures(5, s), null, JSON.stringify(s));
  });
});

test('the arrows are the watch\'s: its directions and number of shafts', function () {
  var main = fs.readFileSync(path.join(__dirname, '..', 'src', 'c', 'main.c'), 'utf8');
  var angles = /TREND_ANGLE_EIGHTHS\[10\] = \{([\s\S]*?)\};/.exec(main)[1].replace(/\/\/.*/g, '').match(/-?\d+/g).map(Number);
  var shafts = /TREND_SHAFTS\[10\] = \{([^}]*)\}/.exec(main)[1].match(/\d+/g).map(Number);
  assert.deepEqual(arrow.ANGLE_EIGHTHS, angles);
  assert.deepEqual(arrow.SHAFTS, shafts);
});

// Where the head is: the side of centre the ink leans to.
function lean(trend) {
  var points = ink(arrow.pictures(trend, square(40)).icon, 1);
  var x = 0, y = 0;
  points.forEach(function (p) { x += p[0] + 0.5 - 20; y += p[1] + 0.5 - 20; });
  return { x: x / points.length, y: y / points.length };
}

test('they point the right way', function () {
  function near(v) { return Math.abs(v) < 0.3; }
  [Trend.SINGLE_UP, Trend.DOUBLE_UP, Trend.TRIPLE_UP].forEach(function (t) { assert.ok(lean(t).y < -1 && near(lean(t).x), t); });
  [Trend.SINGLE_DOWN, Trend.DOUBLE_DOWN, Trend.TRIPLE_DOWN].forEach(function (t) { assert.ok(lean(t).y > 1 && near(lean(t).x), t); });
  assert.ok(lean(Trend.FLAT).x > 1 && near(lean(Trend.FLAT).y));
  assert.ok(lean(Trend.FORTY_FIVE_UP).x > 1 && lean(Trend.FORTY_FIVE_UP).y < -1);
  assert.ok(lean(Trend.FORTY_FIVE_DOWN).x > 1 && lean(Trend.FORTY_FIVE_DOWN).y > 1);
});

test('up is down upside down', function () {
  var pairs = [[1, 9], [2, 8], [3, 7], [4, 6]];
  pairs.forEach(function (p) {
    var down = decode(arrow.pictures(p[0], square(40)).icon);
    var up = decode(arrow.pictures(p[1], square(40)).icon).reverse();
    var differ = 0;
    down.forEach(function (r, y) { r.forEach(function (v, x) { if (v !== up[y][x]) differ++; }); });
    assert.ok(differ <= 24, p + ': ' + differ);   // rounding at the edges only
  });
});

test('no arrow is cut off, and all are told apart', function () {
  var seen = {};
  for (var t = 0; t <= 9; t++) {
    var p = arrow.pictures(t, square(40));
    ink(p.icon, 1).forEach(function (q) { assert.ok(q[0] >= 0 && q[0] <= 39 && q[1] >= 0 && q[1] <= 39); });
    // On the disc, the arrow stays inside it.
    ink(p.image, 2).forEach(function (q) {
      var dx = q[0] + 0.5 - 20, dy = q[1] + 0.5 - 20;
      assert.ok(dx * dx + dy * dy <= 18.5 * 18.5, t + ' at ' + q);
    });
    assert.equal(seen[p.icon.pixels], undefined, t + ' looks like ' + seen[p.icon.pixels]);
    seen[p.icon.pixels] = t;
  }
});

test('no trend is a dash, on a different disc', function () {
  var none = arrow.pictures(null, square(40));
  [0, -1, 10, undefined, 'x'].forEach(function (t) { assert.deepEqual(arrow.pictures(t, square(40)), none); });
  var rows = {};
  ink(none.icon, 1).forEach(function (p) { rows[p[1]] = true; });
  assert.ok(Object.keys(rows).length <= 8, 'flat');
  assert.notEqual(none.image.palette, arrow.pictures(5, square(40)).image.palette);
});
