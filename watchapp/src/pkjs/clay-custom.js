// Runs inside the Clay settings page, not in PebbleKit JS: Clay sends it there as
// text, so it can use nothing from outside itself.
//
// The options that only affect the graph are disabled while the graph is off. They
// keep their values, for when it is turned back on.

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
  });
};
