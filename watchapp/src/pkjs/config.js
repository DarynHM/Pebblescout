// Clay configuration page for Pebblescout.
//
// The "color" component renders Pebble's own 64-colour picker, so the choices
// are guaranteed to be colours the display can actually produce.
//
// Display defaults here must match prv_default_settings() in main.c, otherwise
// the config page would show different values from the ones the watch is using
// before the user has ever saved.
//
// CFG_NS_URL and CFG_NS_TOKEN stay on the phone: index.js strips them before
// the settings go to the watch.

module.exports = [
  {
    type: 'heading',
    defaultValue: 'Pebblescout (Nightscout standalone app)',
  },
  {
    type: 'text',
    defaultValue:
      'Shows your Nightscout data on the watch. Display only: nothing here ' +
      'changes Nightscout, and none of it should be relied on for dosing decisions.',
  },

  {
    type: 'section',
    items: [
      { type: 'heading', defaultValue: 'Nightscout' },
      {
        messageKey: 'CFG_NS_URL',
        type: 'input',
        label: 'Site URL',
        description: 'For example https://my-site.example.com',
        defaultValue: '',
        attributes: {
          type: 'url',
          placeholder: 'https://',
          autocapitalize: 'off',
          autocorrect: 'off',
        },
      },
      {
        messageKey: 'CFG_NS_TOKEN',
        type: 'input',
        label: 'Access token',
        description:
          'Leave empty if your site is publicly readable. Otherwise create a ' +
          'token in Nightscout under Admin Tools with only the "readable" role. ' +
          'Do not use your API secret.',
        defaultValue: '',
        attributes: {
          type: 'password',
          autocapitalize: 'off',
          autocorrect: 'off',
        },
      },
    ],
  },

  {
    type: 'section',
    items: [
      { type: 'heading', defaultValue: 'Layout' },
      {
        type: 'text',
        defaultValue:
          'The glucose value, trend, change and reading age are always shown. ' +
          'Anything turned off here frees its space for the graph.',
      },
      {
        messageKey: 'CFG_SHOW_TIME',
        type: 'toggle',
        label: 'Show time',
        description: 'The current time across the top, in the watch\'s 12/24-hour style.',
        defaultValue: true,
      },
      {
        messageKey: 'CFG_SHOW_TREATMENT_ROW',
        type: 'toggle',
        label: 'Show IOB, COB and basal',
        defaultValue: true,
      },
      {
        messageKey: 'CFG_SHOW_LOOP_ROW',
        type: 'toggle',
        label: 'Show loop and profile',
        defaultValue: true,
      },
      {
        messageKey: 'CFG_SHOW_PUMP',
        type: 'toggle',
        label: 'Show reservoir and pump battery',
        description:
          'The bottom line. A Nightscout problem is still shown there when this is off.',
        defaultValue: true,
      },
      {
        messageKey: 'CFG_SHOW_GRAPH',
        type: 'toggle',
        label: 'Show graph',
        description:
          'Turn off to hide the history and prediction graph and show a much ' +
          'larger glucose value instead. The three options below are for the graph ' +
          'only, so they are not available while it is off.',
        defaultValue: true,
      },
      {
        messageKey: 'CFG_SHOW_INSULIN',
        type: 'toggle',
        label: 'Show insulin',
        description:
          'Adds a strip under the graph showing insulin on board over the same ' +
          'two hours.',
        defaultValue: true,
      },
      {
        messageKey: 'CFG_SHOW_BOLUSES',
        type: 'toggle',
        label: 'Show boluses',
        description: 'Boluses with their amounts on the graph, and SMBs along its bottom.',
        defaultValue: true,
      },
      {
        messageKey: 'CFG_SHOW_PREDICTIONS',
        type: 'toggle',
        label: 'Show predictions',
        description:
          'The loop\'s forecast to the right of the graph. Off gives the history ' +
          'the full width.',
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
          'Follow Nightscout uses your site\'s display units. The other two ' +
          'override it on the watch only.',
        defaultValue: '0',
        options: [
          { label: 'Follow Nightscout', value: '0' },
          { label: 'mg/dL', value: '1' },
          { label: 'mmol/L', value: '2' },
        ],
      },
    ],
  },

  {
    type: 'section',
    items: [
      { type: 'heading', defaultValue: 'Target range' },
      {
        type: 'text',
        defaultValue:
          'Sets the colours, the lines on the graph, and the ends of the bar some ' +
          'watchfaces draw under a glucose complication. In mmol/L or mg/dL. Leave ' +
          'blank to use your Nightscout range, or 5.0 to 9.0 mmol/L if it has none.',
      },
      {
        messageKey: 'CFG_RANGE_LOW',
        type: 'input',
        label: 'Low',
        defaultValue: '',
        attributes: { type: 'text', inputmode: 'decimal', placeholder: 'From Nightscout', maxlength: 5 },
      },
      {
        messageKey: 'CFG_RANGE_HIGH',
        type: 'input',
        label: 'High',
        description: 'Ignored if it is not above the low.',
        defaultValue: '',
        attributes: { type: 'text', inputmode: 'decimal', placeholder: 'From Nightscout', maxlength: 5 },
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
          'Applied to the glucose value and the graph dots, above and below the ' +
          'target range.',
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
    type: 'section',
    items: [
      { type: 'heading', defaultValue: 'Motion' },
      {
        messageKey: 'CFG_ANIMATIONS',
        type: 'toggle',
        label: 'Animations',
        description:
          'The graph wipe-in, the new-reading pulse, sliding screens and lists, and ' +
          'the spinning refresh badge. Off shows every change at once.',
        defaultValue: true,
      },
    ],
  },

  {
    type: 'submit',
    defaultValue: 'Save settings',
  },
];
