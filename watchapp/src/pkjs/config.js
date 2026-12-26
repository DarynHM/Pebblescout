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

// The screens after the main one, by position. The values are ScreenId in main.c. A round
// watch has no Information screen, so it has its own keys, and one position fewer.
function screenSelect(key, label, value, round) {
  var options = [
    { label: 'Information', value: '1' },
    { label: 'Insulin', value: '2' },
    { label: 'Carbs', value: '3' },
    { label: 'Readings', value: '4' },
    { label: 'None', value: '0' },
  ];
  return {
    messageKey: key,
    type: 'select',
    label: label,
    defaultValue: value,
    options: round ? options.slice(1) : options,
    capabilities: [round ? 'ROUND' : 'NOT_ROUND'],
  };
}

module.exports = [
  {
    type: 'heading',
    defaultValue: 'Pebblescout (Nightscout standalone app)',
  },

  {
    // Until someone has used it on a real Round 2.
    type: 'section',
    capabilities: ['ROUND'],
    items: [
      { type: 'heading', defaultValue: 'Beta on Round 2' },
      {
        type: 'text',
        defaultValue: 'Not yet tested on a real watch: report problems at github.com/DarynHM/Pebblescout/issues',
      },
    ],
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
      { type: 'heading', defaultValue: 'Glucose' },
      {
        messageKey: 'CFG_UNITS',
        type: 'select',
        label: 'Units',
        defaultValue: '0',
        options: [
          { label: 'Same as Nightscout', value: '0' },
          { label: 'mg/dL', value: '1' },
          { label: 'mmol/L', value: '2' },
        ],
      },
      {
        messageKey: 'CFG_RANGE_LOW',
        type: 'input',
        label: 'Low limit',
        defaultValue: '',
        attributes: { type: 'text', inputmode: 'decimal', placeholder: 'From Nightscout', maxlength: 5 },
      },
      {
        messageKey: 'CFG_RANGE_HIGH',
        type: 'input',
        label: 'High limit',
        defaultValue: '',
        attributes: { type: 'text', inputmode: 'decimal', placeholder: 'From Nightscout', maxlength: 5 },
      },
      { messageKey: 'CFG_COLOR_LOW', type: 'color', label: 'Low colour', sunlight: false, defaultValue: '#FF0000' },
      { messageKey: 'CFG_COLOR_IN_RANGE', type: 'color', label: 'In-range colour', sunlight: false, defaultValue: '#00FF00' },
      { messageKey: 'CFG_COLOR_HIGH', type: 'color', label: 'High colour', sunlight: false, defaultValue: '#FFFF00' },
    ],
  },

  {
    type: 'section',
    items: [
      { type: 'heading', defaultValue: 'Graph' },
      { messageKey: 'CFG_SHOW_GRAPH', type: 'toggle', label: 'Show graph', defaultValue: true },
      // One switch on the page, two keys. A round watch starts with the line and a
      // rectangular one with dots, and the phone keeps one set of saved values for both.
      { messageKey: 'CFG_GRAPH_LINE_ROUND', type: 'toggle', label: 'Line instead of dots', defaultValue: true, capabilities: ['ROUND'] },
      { messageKey: 'CFG_GRAPH_LINE', type: 'toggle', label: 'Line instead of dots', defaultValue: false, capabilities: ['NOT_ROUND'] },
      { messageKey: 'CFG_GRAPH_RIM', type: 'toggle', label: 'Wrap graph around the edge', defaultValue: false, capabilities: ['ROUND'] },
      { messageKey: 'CFG_SHOW_PREDICTIONS', type: 'toggle', label: 'Forecast', defaultValue: true },
      { messageKey: 'CFG_SHOW_BOLUSES', type: 'toggle', label: 'Boluses', defaultValue: true },
      { messageKey: 'CFG_SHOW_INSULIN', type: 'toggle', label: 'Insulin on board bars', defaultValue: true },
    ],
  },

  {
    type: 'section',
    items: [
      { type: 'heading', defaultValue: 'Also on the main screen' },
      { messageKey: 'CFG_SHOW_TIME', type: 'toggle', label: 'Clock', defaultValue: true },
      { messageKey: 'CFG_SHOW_TREATMENT_ROW', type: 'toggle', label: 'IOB, COB and basal', defaultValue: true },
      { messageKey: 'CFG_SHOW_LOOP_ROW', type: 'toggle', label: 'Loop status and profile', defaultValue: true },
      { messageKey: 'CFG_SHOW_PUMP', type: 'toggle', label: 'Reservoir and pump battery', defaultValue: true },
    ],
  },

  {
    type: 'section',
    items: [
      { type: 'heading', defaultValue: 'Other screens' },
      screenSelect('CFG_SCREEN_1', '1st screen', '1', false),
      screenSelect('CFG_SCREEN_2', '2nd screen', '2', false),
      screenSelect('CFG_SCREEN_3', '3rd screen', '3', false),
      screenSelect('CFG_SCREEN_4', '4th screen', '4', false),
      screenSelect('CFG_SCREEN_ROUND_1', '1st screen', '2', true),
      screenSelect('CFG_SCREEN_ROUND_2', '2nd screen', '3', true),
      screenSelect('CFG_SCREEN_ROUND_3', '3rd screen', '4', true),
      { messageKey: 'CFG_ONE_PAGE', type: 'toggle', label: 'One page per screen', defaultValue: false },
    ],
  },

  {
    type: 'section',
    items: [
      { type: 'heading', defaultValue: 'App' },
      {
        // What the watch is sent is the language this works out to: see i18n.js.
        messageKey: 'CFG_LANGUAGE',
        type: 'select',
        label: 'Language',
        defaultValue: '0',
        options: [
          { label: 'Automatic', value: '0' },
          { label: 'English', value: '1' },
          { label: 'Deutsch', value: '3' },
          { label: 'Español', value: '5' },
          { label: 'Français', value: '4' },
          { label: 'Русский', value: '2' },
          { label: '简体中文', value: '6' },
          { label: '日本語', value: '7' },
        ],
      },
      { messageKey: 'CFG_ANIMATIONS', type: 'toggle', label: 'Animations', defaultValue: true },
      { messageKey: 'CFG_BACK_CLOSES', type: 'toggle', label: 'BACK closes app', defaultValue: false },
    ],
  },

  {
    type: 'submit',
    defaultValue: 'Save settings',
  },
];
