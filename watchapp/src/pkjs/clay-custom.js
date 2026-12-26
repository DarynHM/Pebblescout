// Runs inside the Clay settings page, not in PebbleKit JS: Clay sends it there as
// text, so it can use nothing from outside itself.
//
// The options that only affect the graph are disabled while the graph is off. They
// keep their values, for when it is turned back on.
//
// Picking a screen that is already in another position swaps the two, so that no
// screen is listed twice and none is lost.

module.exports = function () {
  var clayConfig = this;

  clayConfig.on(clayConfig.EVENTS.AFTER_BUILD, function () {
    var graph = clayConfig.getItemByMessageKey('CFG_SHOW_GRAPH');
    var options = ['CFG_SHOW_INSULIN', 'CFG_SHOW_BOLUSES', 'CFG_SHOW_PREDICTIONS', 'CFG_GRAPH_LINE',
      'CFG_GRAPH_LINE_ROUND', 'CFG_GRAPH_RIM'].map(function (key) {
      return clayConfig.getItemByMessageKey(key);
    }).filter(Boolean);  // the page has only its own watch's options

    function update() {
      options.forEach(function (item) {
        if (graph.get()) item.enable(); else item.disable();
      });
    }

    graph.on('change', update);
    update();

    var screens = ['CFG_SCREEN_1', 'CFG_SCREEN_2', 'CFG_SCREEN_3', 'CFG_SCREEN_4',
      'CFG_SCREEN_ROUND_1', 'CFG_SCREEN_ROUND_2', 'CFG_SCREEN_ROUND_3'].map(function (key) {
      return clayConfig.getItemByMessageKey(key);
    }).filter(Boolean);
    var NONE = '0';
    var shown = screens.map(function (item) { return String(item.get()); });

    screens.forEach(function (item, i) {
      item.on('change', function () {
        var before = shown[i];
        var picked = String(item.get());
        if (picked === before) return;
        shown[i] = picked;
        if (picked === NONE) return;
        for (var j = 0; j < screens.length; j++) {
          if (j === i || shown[j] !== picked) continue;
          shown[j] = before;  // first: setting it calls this again, for that position
          screens[j].set(before);
        }
      });
    });
  });
};
