// Clay configuration page for PebblAPS.
//
// The "color" component renders Pebble's own 64-colour picker, so the choices
// are guaranteed to be colours the display can actually produce.
//
// Defaults here must match prv_default_settings() in main.c, otherwise the
// config page would show different values from the ones the watch is using
// before the user has ever saved.

module.exports = [
  {
    type: 'heading',
    defaultValue: 'PebblAPS',
  },
  {
    type: 'text',
    defaultValue:
      'Display settings only. Nothing here changes AndroidAPS, and none of it ' +
      'should be relied on for dosing decisions.',
  },

  {
    type: 'section',
    items: [
      { type: 'heading', defaultValue: 'Layout' },
      {
        messageKey: 'CFG_SHOW_GRAPH',
        type: 'toggle',
        label: 'Show graph',
        description:
          'Turn off to hide the history and prediction graph and show a much ' +
          'larger glucose value instead.',
        defaultValue: true,
      },
      {
        messageKey: 'CFG_SHOW_INSULIN',
        type: 'toggle',
        label: 'Show insulin',
        description:
          'Adds a strip under the graph showing insulin on board over the same ' +
          'two hours. Individual boluses are not available to this app yet.',
        defaultValue: true,
      },
    ],
  },

  {
    type: 'section',
    items: [
      { type: 'heading', defaultValue: 'Units' },
      {
        messageKey: 'CFG_UNITS',
        type: 'select',
        label: 'Glucose units',
        description:
          'Follow AndroidAPS uses whatever unit AAPS is set to. The other two ' +
          'override it on the watch only.',
        defaultValue: '0',
        options: [
          { label: 'Follow AndroidAPS', value: '0' },
          { label: 'mg/dL', value: '1' },
          { label: 'mmol/L', value: '2' },
        ],
      },
    ],
  },

  {
    type: 'section',
    items: [
      { type: 'heading', defaultValue: 'Glucose colours' },
      {
        type: 'text',
        defaultValue:
          'Applied to the glucose value and the graph dots. The thresholds ' +
          'themselves come from your AndroidAPS range settings.',
      },
      {
        messageKey: 'CFG_COLOR_LOW',
        type: 'color',
        label: 'Below range',
        sunlight: false,
        defaultValue: '#FF0000',
      },
      {
        messageKey: 'CFG_COLOR_IN_RANGE',
        type: 'color',
        label: 'In range',
        sunlight: false,
        defaultValue: '#00FF00',
      },
      {
        messageKey: 'CFG_COLOR_HIGH',
        type: 'color',
        label: 'Above range',
        sunlight: false,
        defaultValue: '#FFFF00',
      },
    ],
  },

  {
    type: 'submit',
    defaultValue: 'Save settings',
  },
];
