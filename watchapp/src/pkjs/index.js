// PebblAPS PebbleKit JS entry point.
//
// This side does nothing but configuration. All glucose data arrives from the
// Android companion app over PebbleKit Android 2, not from here.

var Clay = require('@rebble/clay');
var clayConfig = require('./config');

// autoHandleEvents stays on: Clay wires up showConfiguration and webviewclosed
// and sends the settings to the watch itself.
var clay = new Clay(clayConfig);
