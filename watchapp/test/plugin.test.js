// Tests for the plugin as it ships: the real bundle, run the way the Pebble app
// runs it - a fresh script for every request, with only what a plugin is given.

var test = require('node:test');
var assert = require('node:assert/strict');
var childProcess = require('child_process');
var fs = require('fs');
var path = require('path');
var vm = require('vm');

var ROOT = path.join(__dirname, '..');
var PACKAGE = JSON.parse(fs.readFileSync(path.join(ROOT, 'package.json'), 'utf8')).pebble;
var FIXTURE = JSON.parse(fs.readFileSync(path.join(__dirname, 'fixtures', 'devicestatus-aaps.json'), 'utf8'));
var T0 = Date.parse('2026-11-22T12:02:00Z');
var HOST = 'ns.secret-host.example';
var TOKEN = 'readable-0123456789abcdef';

(function build() {
  var names = ['python3', 'python'];
  for (var i = 0; i < names.length; i++) {
    var r = childProcess.spawnSync(names[i], ['-I', path.join(ROOT, 'tools', 'bundle_plugin.py')]);
    if (r.status === 0) return;
  }
  throw new Error('could not run tools/bundle_plugin.py');
})();
var BUNDLE = fs.readFileSync(path.join(ROOT, PACKAGE.plugin.script), 'utf8');

// What the Pebble app's Android engine takes away from a plugin, by replacing it
// with a getter that throws (LOCKDOWN_JS in its JsEngine.android.kt): so even
// `typeof setTimeout` throws. fetch and localStorage are then put back.
var LOCKED = ['XMLHttpRequest', 'WebSocket', 'navigator', 'document', 'indexedDB', 'sessionStorage', 'alert', 'open',
              'requestAnimationFrame', 'setTimeout', 'setInterval', 'clearTimeout', 'clearInterval', 'history',
              'location', 'parent', 'top', 'self', 'window'];

function lockDown(context) {
  vm.runInContext(LOCKED.map(function (key) {
    return "Object.defineProperty(globalThis, '" + key + "', { configurable: true, " +
           "get: function () { throw new Error('" + key + " is not available to plugins'); } });";
  }).join(''), context);
}

function response(status, body) {
  return { ok: status >= 200 && status < 300, status: status, json: function () {
    return typeof body === 'string' ? Promise.reject(new Error('not JSON at ' + HOST)) : Promise.resolve(body);
  } };
}

// A phone: storage and clock that outlive requests, scripts that do not.
function phone(opts) {
  opts = opts || {};
  var p = {
    now: T0, urls: [], logs: [], timers: [], storage: {},
    entries: [{ type: 'sgv', sgv: 112, date: T0 - 120000, direction: 'Flat' },
              { type: 'sgv', sgv: 116, date: T0 - 420000, direction: 'Flat' }],
    devicestatus: FIXTURE, units: 'mmol', status: 200, fail: null,
  };
  p.settings = function (s) { p.storage['clay-settings'] = JSON.stringify(s); };
  p.settings(opts.settings || { CFG_NS_URL: 'https://' + HOST, CFG_NS_TOKEN: TOKEN, CFG_UNITS: '0' });

  function fetch(url) {
    p.urls.push(url);
    if (p.fail === 'throw') throw new Error('refused ' + url);
    if (p.fail === 'reject') return Promise.reject(new Error('failed ' + url));
    if (p.fail === 'hang') return new Promise(function () {});
    if (p.fail === 'badfetch') return undefined;
    if (p.fail === 'html') return Promise.resolve(response(200, '<html>'));
    if (p.status !== 200) return Promise.resolve(response(p.status, {}));
    if (/entries/.test(url)) return Promise.resolve(response(200, p.entries));
    if (/devicestatus/.test(url)) return Promise.resolve(response(200, p.devicestatus));
    return Promise.resolve(response(200, p.units ? { settings: { units: p.units, thresholds: p.thresholds } } : {}));
  }

  function FakeDate(v) { return new Date(arguments.length ? v : p.now); }
  FakeDate.now = function () { return p.now; };
  FakeDate.parse = Date.parse;

  // Resolves to { data } or { error }, the first answer given.
  p.ask = function (item, category, properties, iconPixelSize) {
    return new Promise(function (resolve) {
      var handler = null;
      var globals = {
        fetch: fetch, Date: FakeDate, btoa: btoa,
        console: { log: log, info: log, warn: log, error: log },
        localStorage: {
          getItem: function (k) { return Object.prototype.hasOwnProperty.call(p.storage, k) ? p.storage[k] : null; },
          setItem: function (k, v) {
            if (opts.storageFull) throw new Error('quota');
            p.storage[k] = String(v);
          },
        },
        Pebble: { registerSourceHandler: function (h) { handler = h; } },
      };
      if (opts.timers) {
        globals.setTimeout = function (fn, ms) { p.timers.push({ fn: fn, at: p.now + ms }); return p.timers.length; };
        globals.clearTimeout = function (id) { p.timers[id - 1] = null; };
      }
      function log() { p.logs.push([].slice.call(arguments).join(' ')); }
      var context = vm.createContext(globals);
      if (!opts.timers) lockDown(context);
      vm.runInContext(BUNDLE, context);
      handler({ kind: 'source', category: category || 'glucose', item: item, properties: properties,
                iconPixelSize: iconPixelSize }, {
        data: function (e) { resolve({ data: JSON.parse(JSON.stringify(e)) }); },
        error: function (code, message) { resolve({ error: code, message: message }); },
      });
    });
  };
  p.props = function (item) {
    return p.ask(item).then(function (r) {
      assert.ok(r.data, 'got ' + r.error);
      return r.data.instances[0].properties;
    });
  };
  p.later = function (sec) { p.now += sec * 1000; };
  p.fetched = function (pattern) { return p.urls.filter(function (u) { return pattern.test(u); }).length; };
  return p;
}

test('the bundle asks for nothing a plugin does not have', function () {
  assert.ok(!/\bimport\b\s/.test(BUNDLE));
  vm.runInContext(BUNDLE, vm.createContext({ Pebble: { registerSourceHandler: function () {} } }));
});

test('reading: current glucose in the site\'s unit', function () {
  return phone().props('reading').then(function (p) {
    assert.equal(p.glucose.shortText.text, '6.2');
    assert.equal(p.delta.shortText.text, '-0.2');
    assert.equal(p.trend.shortText.text, 'Flat');
    assert.ok(/^\d\d:\d\d$/.test(p.reading_time.shortText.text));
    assert.equal(p.history.series.numericValue.values.length, 24);
  });
});

test('loop: figures from the newest upload', function () {
  return phone().props('loop').then(function (p) {
    assert.equal(p.iob.shortText.text, '1.91U');
    assert.equal(p.cob.shortText.text, '24g');
    assert.equal(p.eventual.shortText.text, '5.4');
  });
});

test('the units override wins, and with a range of your own needs no status request', function () {
  var ph = phone({ settings: { CFG_NS_URL: HOST, CFG_UNITS: '1', CFG_RANGE_LOW: '5', CFG_RANGE_HIGH: '9' } });
  return ph.props('reading').then(function (p) {
    assert.equal(p.glucose.shortText.text, '112');
    assert.equal(ph.fetched(/\/status\.json/), 0);
    assert.equal(p.glucose.numericValue.min, 90);
    ph.settings({ CFG_NS_URL: HOST, CFG_UNITS: '2' });
    return ph.props('reading');
  }).then(function (p) { assert.equal(p.glucose.shortText.text, '6.2'); });
});

test('an unknown unit withholds glucose instead of assuming mg/dL', function () {
  var ph = phone();
  ph.units = null;
  return ph.props('reading').then(function (p) {
    assert.equal('glucose' in p, false);
    assert.equal('history' in p, false);
    assert.ok(p.reading_time);
  });
});

test('every property and shape sent is declared, or the Pebble app would drop it', function () {
  var ph = phone();
  function declared(item) {
    return PACKAGE.plugin.sources.filter(function (s) { return s.category === 'glucose' && s.items.indexOf(item) >= 0; })[0];
  }
  function check(item) {
    return ph.props(item).then(function (p) {
      var source = declared(item);
      assert.deepEqual(Object.keys(p).concat('name').sort(), Object.keys(source.properties).sort(), 'the fixture covers them all');
      for (var name in p) {
        for (var shape in p[name]) {
          var key = shape === 'series' ? 'series.' + Object.keys(p[name].series).filter(function (k) {
            return k !== 'start' && k !== 'stepSec';
          }).join() : shape;
          assert.ok(source.properties[name].indexOf(key) >= 0, name + ' ' + key);
        }
      }
      assert.deepEqual(source.callerPermissions, ['ReadGlucose']);
    });
  }
  return check('reading').then(function () { return check('loop'); });
});

test('a fetch is shared until the next reading is due', function () {
  var ph = phone();
  return ph.ask('reading').then(function () {
    ph.later(60);
    return ph.ask('reading');
  }).then(function () {
    assert.equal(ph.fetched(/entries/), 1);
    assert.equal(ph.fetched(/\/status\.json/), 1);
    ph.later(150);          // 5:30 after the reading
    ph.entries.unshift({ type: 'sgv', sgv: 120, date: T0 + 180000, direction: 'Flat' });
    return ph.props('reading');
  }).then(function (p) {
    assert.equal(ph.fetched(/entries/), 2);
    assert.equal(p.glucose.shortText.text, '6.7');
    assert.equal(ph.fetched(/devicestatus/), 0);   // not asked for, not fetched
  });
});

test('with Nightscout unreachable, the last reading stands until it is 15 minutes old', function () {
  var ph = phone();
  return ph.ask('reading').then(function () {
    ph.fail = 'reject';
    ph.later(15 * 60 - 120);              // exactly 15 minutes after the reading
    return ph.props('reading');
  }).then(function (p) {
    assert.equal(p.glucose.shortText.text, '6.2');
    ph.later(1);
    return ph.props('reading');
  }).then(function (p) {
    assert.equal('glucose' in p, false);
    assert.equal('history' in p, false);
    assert.ok(p.reading_time);
  });
});

test('a cached answer still inside its fetch interval is withdrawn on time too', function () {
  var ph = phone();
  ph.entries = [{ type: 'sgv', sgv: 112, date: T0 - 890000, direction: 'Flat' }];
  return ph.props('reading').then(function (p) {
    assert.ok(p.glucose);
    ph.later(11);                         // not due for a fetch, but now 15:01 old
    return ph.props('reading');
  }).then(function (p) {
    assert.equal(ph.fetched(/entries/), 1);
    assert.equal('glucose' in p, false);
  });
});

test('loop figures go at 14 minutes when uploads stop', function () {
  var ph = phone();
  return ph.ask('loop').then(function () {
    ph.later(13 * 60);                    // 15 minutes after the 12:00 loop run
    return ph.props('loop');
  }).then(function (p) {
    assert.deepEqual(Object.keys(p).sort(), ['last_loop']);
  });
});

test('every way of failing with nothing cached is a plain error', function () {
  var ways = ['throw', 'reject', 'html'];
  return ways.reduce(function (chain, way) {
    return chain.then(function () {
      var ph = phone();
      ph.fail = way;
      return ph.ask('reading').then(function (r) {
        assert.equal(r.error, 'PLUGIN_UNAVAILABLE', way);
        assert.equal(r.message, undefined);
      });
    });
  }, Promise.resolve()).then(function () {
    var ph = phone();
    ph.status = 401;
    return ph.ask('loop').then(function (r) { assert.equal(r.error, 'PLUGIN_UNAVAILABLE'); });
  });
});

test('where there are timers, a request that never answers falls back after 10 s', function () {
  var ph = phone({ timers: true });
  return ph.ask('reading').then(function () {
    ph.later(330);
    ph.fail = 'hang';
    ph.timers = [];
    var asked = ph.props('reading');
    ph.timers.forEach(function (t) { if (t) assert.ok(t.at - ph.now <= 10000); });
    ph.timers.slice().forEach(function (t) { if (t) t.fn(); });
    return asked;
  }).then(function (p) { assert.equal(p.glucose.shortText.text, '6.2'); });
});

test('works whether a plugin\'s timers throw when touched, or work', function () {
  return phone().props('reading').then(function (p) {
    assert.ok(p.glucose);
    return phone({ timers: true }).props('loop');
  }).then(function (p) { assert.ok(p.iob); });
});

test('an unexpected failure is named in the log, without its message', function () {
  var ph = phone();
  Object.defineProperty(ph, 'now', { get: function () { throw new TypeError('secret ' + TOKEN); } });
  return ph.ask('reading').then(function (r) {
    assert.equal(r.error, 'UNKNOWN');
    assert.equal(r.message, undefined);
    assert.deepEqual(ph.logs, ['plugin failed: TypeError']);
  });
});

test('a fetch that returns nothing at all is just a failed fetch', function () {
  var ph = phone();
  ph.fail = 'badfetch';
  return ph.ask('reading').then(function (r) { assert.equal(r.error, 'PLUGIN_UNAVAILABLE'); });
});

test('works when nothing can be stored', function () {
  return phone({ storageFull: true }).props('reading').then(function (p) { assert.ok(p.glucose); });
});

test('a new site or token never sees the old one\'s answers', function () {
  var ph = phone();
  return ph.ask('reading').then(function () {
    ph.fail = 'reject';
    ph.settings({ CFG_NS_URL: 'https://other.example', CFG_NS_TOKEN: TOKEN });
    return ph.ask('reading');
  }).then(function (r) {
    assert.equal(r.error, 'PLUGIN_UNAVAILABLE');
    ph.settings({ CFG_NS_URL: 'https://' + HOST, CFG_NS_TOKEN: 'another' });
    return ph.ask('reading');
  }).then(function (r) { assert.equal(r.error, 'PLUGIN_UNAVAILABLE'); });
});

test('a damaged cache, or a clock moved back, just means fetching again', function () {
  var ph = phone();
  return ph.ask('reading').then(function () {
    ph.storage['plugin-cache-reading'] = '{"mark":';
    return ph.props('reading');
  }).then(function (p) {
    assert.ok(p.glucose);
    assert.equal(ph.fetched(/entries/), 2);
    ph.now -= 60000;
    return ph.ask('reading');
  }).then(function () { assert.equal(ph.fetched(/entries/), 3); });
});

test('no site set, or a request for something else', function () {
  return phone({ settings: {} }).ask('reading').then(function (r) {
    assert.equal(r.error, 'PLUGIN_UNAVAILABLE');
    return phone().ask('reading', 'weather');
  }).then(function (r) {
    assert.equal(r.error, 'INVALID_REQUEST');
    return phone().ask('constructor');
  }).then(function (r) { assert.equal(r.error, 'INVALID_REQUEST'); });
});

test('neither the token nor the site reaches a log, an answer or the cache', function () {
  var ph = phone();
  var answers = [];
  function ask(item) { return ph.ask(item).then(function (r) { answers.push(JSON.stringify(r)); }); }
  return ask('reading').then(function () { return ask('loop'); }).then(function () {
    ph.later(400);
    ph.fail = 'throw';
    return ask('reading');
  }).then(function () {
    ph.fail = 'reject';
    return ask('loop');
  }).then(function () {
    ph.fail = 'html';
    return ask('reading');
  }).then(function () {
    assert.ok(ph.urls.some(function (u) { return u.indexOf(TOKEN) > 0; }));   // it is in the requests
    var cache = Object.keys(ph.storage).filter(function (k) { return k !== 'clay-settings'; })
      .map(function (k) { return ph.storage[k]; });
    var seen = ph.logs.concat(answers, cache).join('\n');
    assert.equal(seen.indexOf(TOKEN), -1);
    assert.equal(seen.indexOf(HOST), -1);
  });
});

test('the plugin only ever reads', function () {
  assert.equal(PACKAGE.plugin.actions, undefined);
  var own = fs.readFileSync(path.join(ROOT, 'src', 'plugin', 'plugin.js'), 'utf8');
  assert.ok(!/method\s*:|registerActionHandler/.test(own));
});

test('two slots sharing one fetch are each labelled for their own reading', function () {
  var ph = phone();
  function name(properties) {
    return ph.ask('reading', null, properties).then(function (r) { return r.data.instances[0].properties.name.shortText.text; });
  }
  return name(['name', 'glucose']).then(function (n) {
    assert.equal(n, 'Glucose');
    return name(['name', 'trend']);
  }).then(function (n) {
    assert.equal(n, 'Trend');
    assert.equal(ph.fetched(/entries/), 1);
  });
});

test('a face showing the arrow as a picture is always given one to replace it with', function () {
  var size = { w: 32, h: 32 };
  var none = JSON.parse(JSON.stringify(require('../src/plugin/arrow').pictures(null, size)));
  function trend(ph) {
    return ph.ask('reading', null, ['name', 'trend'], size).then(function (r) {
      assert.ok(r.data, 'got ' + r.error);
      assert.equal(r.data.instances[0].properties.name.shortText.text, 'Trend');
      return r.data.instances[0].properties.trend;
    });
  }
  var ph = phone();
  return trend(ph).then(function (t) {
    assert.notDeepEqual(t.icon, none.icon);
    ph.fail = 'reject';
    ph.later(15 * 60);
    return trend(ph);                                    // gone stale
  }).then(function (t) {
    assert.deepEqual(t, none);
    var blocked = phone();
    blocked.fail = 'reject';
    return trend(blocked);                               // never had anything
  }).then(function (t) {
    assert.deepEqual(t, none);
    return trend(phone({ settings: {} }));               // no site
  }).then(function (t) {
    assert.deepEqual(t, none);
    return phone({ settings: {} }).ask('reading');       // no picture wanted: an error, as before
  }).then(function (r) { assert.equal(r.error, 'PLUGIN_UNAVAILABLE'); });
});

test('after a request Nightscout never answered, the next is answered from the cache', function () {
  var ph = phone();
  return ph.ask('reading').then(function () {
    ph.later(330);
    ph.fail = 'hang';
    ph.ask('reading');                                   // ended by the host, with no answer
    ph.later(60);
    return ph.props('reading');
  }).then(function (p) {
    assert.equal(p.glucose.shortText.text, '6.2');       // 8.5 minutes old: still current
    var before = ph.fetched(/entries/);
    ph.fail = null;
    ph.later(60);
    return ph.props('reading').then(function () {
      assert.equal(ph.fetched(/entries/), before + 1);   // and then it tries again
      ph.later(330);
      ph.fail = 'hang';
      ph.ask('reading');
      ph.later(11 * 60);                                 // a mark this old says nothing
      ph.fail = null;
      return ph.props('reading');
    });
  }).then(function (p) {
    assert.equal('glucose' in p, false);                 // fetched, and found stale
  });
});

test('a hung Nightscout cannot keep an old reading on a face', function () {
  var ph = phone();
  return ph.ask('reading').then(function () {
    ph.later(15 * 60);
    ph.fail = 'hang';
    ph.ask('reading');
    ph.later(60);
    return ph.props('reading');
  }).then(function (p) { assert.equal('glucose' in p, false); });
});

test('the gauge follows your range, else the site\'s, else the default', function () {
  function gauge(settings, thresholds) {
    var ph = phone({ settings: Object.assign({ CFG_NS_URL: HOST, CFG_UNITS: '0' }, settings) });
    ph.thresholds = thresholds;
    return ph.props('reading').then(function (p) {
      return [p.glucose.numericValue.min, p.glucose.numericValue.max];
    });
  }
  return gauge({}, { bgTargetBottom: 81, bgTargetTop: 135 }).then(function (g) {
    assert.deepEqual(g, [4.5, 7.5]);
    return gauge({ CFG_RANGE_LOW: '4,0' }, { bgTargetBottom: 81, bgTargetTop: 135 });
  }).then(function (g) {
    assert.deepEqual(g, [4, 7.5]);
    return gauge({ CFG_RANGE_LOW: '', CFG_RANGE_HIGH: '' }, undefined);
  }).then(function (g) {
    assert.deepEqual(g, [5, 9]);
    return gauge({ CFG_RANGE_LOW: '9', CFG_RANGE_HIGH: '5' }, undefined);
  }).then(function (g) { assert.deepEqual(g, [5, 9]); });
});
