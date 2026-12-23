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
// the settings go to the watch. So do CFG_RANGE_LOW and CFG_RANGE_HIGH.
//
// No more than three sentences on the whole page (index.test.js counts): labels and
// placeholders say the rest, and docs/REFERENCE.md explains.

module.exports = [
  {
    type: 'heading',
    defaultValue: 'Pebblescout (Nightscout standalone app)',
  },
  {
    type: 'text',
    defaultValue: 'Display only: not for dosing decisions.',
  },

  {
    type: 'section',
    items: [
      { type: 'heading', defaultValue: 'Nightscout' },
      {
        messageKey: 'CFG_NS_URL',
        type: 'input',
        label: 'Site URL',
        defaultValue: '',
        attributes: {
          type: 'url',
          placeholder: 'https://my-site.example.com',
          autocapitalize: 'off',
          autocorrect: 'off',
        },
      },
      {
        messageKey: 'CFG_NS_TOKEN',
        type: 'input',
        label: 'Access token',
        description: 'Leave empty for a public site. Use a read-only token, never your API secret.',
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
        messageKey: 'CFG_SHOW_TIME',
        type: 'toggle',
        label: 'Show time',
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
        defaultValue: true,
      },
      {
        messageKey: 'CFG_SHOW_GRAPH',
        type: 'toggle',
        label: 'Show graph',
        defaultValue: true,
      },
      {
        messageKey: 'CFG_SHOW_INSULIN',
        type: 'toggle',
        label: 'Show insulin',
        defaultValue: true,
      },
      {
        messageKey: 'CFG_SHOW_BOLUSES',
        type: 'toggle',
        label: 'Show boluses',
        defaultValue: true,
      },
      {
        messageKey: 'CFG_SHOW_PREDICTIONS',
        type: 'toggle',
        label: 'Show predictions',
        defaultValue: true,
      },
      {
        messageKey: 'CFG_GRAPH_LINE',
        type: 'toggle',
        label: 'Line instead of dots',
        defaultValue: false,
      },
      {
        // Left out of the page on a rectangular watch.
        messageKey: 'CFG_GRAPH_RIM',
        type: 'toggle',
        label: 'Graph around the rim',
        defaultValue: false,
        capabilities: ['ROUND'],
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
        messageKey: 'CFG_RANGE_LOW',
        type: 'input',
        label: 'Low (mmol/L or mg/dL)',
        defaultValue: '',
        attributes: { type: 'text', inputmode: 'decimal', placeholder: 'From Nightscout', maxlength: 5 },
      },
      {
        messageKey: 'CFG_RANGE_HIGH',
        type: 'input',
        label: 'High (mmol/L or mg/dL)',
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
        defaultValue: true,
      },
    ],
  },

  {
    type: 'submit',
    defaultValue: 'Save settings',
  },
];
