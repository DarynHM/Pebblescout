// Trend arrows as pictures for other watchfaces: the watchapp's own arrows
// (draw_trend_arrow in main.c), at whatever size a face asks for.
//
// Pebble's plugin bitmap: 4 bits a pixel, even x in the high nibble, rows padded to
// a whole byte, index 0 transparent; palette in GColor8 bytes. As the built-in
// weather plugin does it, `icon` is the shape alone in black, for a face to
// recolour, and `image` is the shape in white on a coloured disc.

// By model.Trend, as TREND_ANGLE_EIGHTHS and TREND_SHAFTS in main.c.
var ANGLE_EIGHTHS = [-1, 4, 4, 4, 3, 2, 1, 0, 0, 0];
var SHAFTS = [0, 3, 2, 1, 1, 1, 1, 1, 2, 3];

// The watch's arrow, in its own pixels.
var HALF_LENGTH = 10;
var HEAD_LENGTH = 7;
var SPACING = 7;
var STROKE = 3;
// How far from its centre that reaches, by number of shafts (none is the dash).
var REACH = [11.5, 11.5, 12.5, 14.5];

var CLEAR = 0x00;
var BLACK = 0xC0;
var WHITE = 0xFF;
// One colour whatever the glucose: the disc is not a range warning.
var DISC = 0xCB;
// The dash's, so that "no trend" does not look like a trend.
var DISC_NONE = 0xD5;

var MIN_SIZE = 8;
var MAX_SIZE = 260;  // the Pebble app's own limit

function polar(p, radius, angle) {
  return { x: p.x + Math.sin(angle) * radius, y: p.y - Math.cos(angle) * radius };
}

// The strokes of a trend's arrow, or of a dash when there is none to show, about
// the origin in the watch's pixels.
function strokes(trend) {
  if (!(ANGLE_EIGHTHS[trend] >= 0)) return [[{ x: -7, y: 0 }, { x: 7, y: 0 }]];
  var angle = ANGLE_EIGHTHS[trend] * Math.PI / 4;
  var out = [];
  for (var i = 0; i < SHAFTS[trend]; i++) {
    var offset = (2 * i - (SHAFTS[trend] - 1)) * SPACING / 2;
    var centre = polar({ x: 0, y: 0 }, offset, angle + Math.PI / 2);
    var tip = polar(centre, HALF_LENGTH, angle);
    out.push([polar(centre, -HALF_LENGTH, angle), tip]);
    out.push([tip, polar(tip, HEAD_LENGTH, angle + 5 * Math.PI / 4)]);
    out.push([tip, polar(tip, HEAD_LENGTH, angle + 3 * Math.PI / 4)]);
  }
  return out;
}

function distance(x, y, a, b) {
  var dx = b.x - a.x;
  var dy = b.y - a.y;
  var t = ((x - a.x) * dx + (y - a.y) * dy) / (dx * dx + dy * dy);
  t = t < 0 ? 0 : (t > 1 ? 1 : t);
  return Math.sqrt(Math.pow(x - a.x - t * dx, 2) + Math.pow(y - a.y - t * dy, 2));
}

function bitmap(trend, size, mono) {
  var lines = strokes(trend);
  var shafts = ANGLE_EIGHTHS[trend] >= 0 ? SHAFTS[trend] : 0;
  var scale = size * (mono ? 0.48 : 0.36) / REACH[shafts];
  var half = Math.max(0.8, STROKE * scale / 2);  // never thinner than a pixel
  var ink = mono ? 1 : 2;
  var centre = size / 2;

  function pixel(x, y) {
    if (x >= size) return 0;
    var px = x + 0.5 - centre;
    var py = y + 0.5 - centre;
    for (var i = 0; i < lines.length; i++) {
      if (distance(px / scale, py / scale, lines[i][0], lines[i][1]) * scale <= half) return ink;
    }
    return !mono && px * px + py * py <= centre * centre ? 1 : 0;
  }

  var packed = '';
  for (var y = 0; y < size; y++) {
    for (var x = 0; x < size; x += 2) packed += String.fromCharCode((pixel(x, y) << 4) | pixel(x + 1, y));
  }
  var palette = mono ? [CLEAR, BLACK] : [CLEAR, shafts ? DISC : DISC_NONE, WHITE];
  return {
    pixels: btoa(packed),
    palette: btoa(String.fromCharCode.apply(null, palette)),
    width: size,
    height: size,
  };
}

// { icon, image } for a trend, or for "no trend" when it is null or unknown; null
// when no usable size was asked for.
function pictures(trend, iconPixelSize) {
  var size = iconPixelSize ? Math.floor(Math.min(iconPixelSize.w, iconPixelSize.h, MAX_SIZE)) : 0;
  if (!(size >= MIN_SIZE)) return null;
  return { icon: bitmap(trend, size, true), image: bitmap(trend, size, false) };
}

module.exports = {
  ANGLE_EIGHTHS: ANGLE_EIGHTHS,
  SHAFTS: SHAFTS,
  pictures: pictures,
};
