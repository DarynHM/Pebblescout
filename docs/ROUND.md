# Pebble Round 2 version

A proposal, with a working prototype of the main screen on this branch. The watch is `gabbro` in the
SDK: 260x260, round, colour, touch, 128 KB for an app, the same as the Pebble Time 2 (`emery`).

## One repository, one app

Both versions ship from here, in the same `.pbw` and the same store listing. `targetPlatforms` in
`package.json` lists both watches, the build makes a binary for each, and the store gives each watch its
own. Screenshots are uploaded per watch.

- The UUID stays the same, so people who have the app get an ordinary update.
- [The store serves only the newest release](https://developer.repebble.com/guides/appstore-publishing/preparing-a-submission/),
  so every release must keep both watches in `targetPlatforms`.
- A second repository would mean a second copy of the Nightscout client, settings page, wire protocol,
  plugin and their tests.

## The main screen

![A straight port beside the round design](round/port-vs-round.png)

Left, today's layout on the round screen: the reading itself is cut off. Right, the prototype.

- **The graph runs round the rim.** Time goes clockwise, and higher glucose is further out. At mid-height
  the arc is about 440 px long, against 200 px across the Time 2, so the dots are bigger and further apart.
  It is shallower, though: about 43 px with the insulin ring showing.
- **Insulin on board is a ring inside it**, on the same time scale.
- **The reading is in the middle**, with trend, change and age under it.
- **The rows sit in the opening at the bottom**, longest first, as the circle narrows.
- **With the graph off**, the glucose value fills the width of the circle.
- The graph wipes in by sweeping round like a hand.

The safety rules are unchanged: gaps stay gaps, forecasts are past a divider, an old reading is grey and
says `STALE`, and a failed fetch always says why.

![Low, high, stale, mmol/L, glucose only, widest values, graph off, waiting](round/states.png)

## How it fits the code

`src/c/round_main.h` holds the round layout. `main.c` includes it only for round watches and calls it
from `draw_main`; it uses the same state, formatting, colours, animations, touch and messages. Nothing in
`src/pkjs`, `src/plugin` or the wire protocol changes. The seven demo states on the Time 2 are
pixel-identical below the clock before and after.

## Still to build

![Details and insulin list, not laid out yet](round/still-to-do.png)

**Not fit to publish yet.** The details and list screens still use the rectangular layout, and it is cut off
at the edges in a way that misleads: an eventual glucose of 104 reads as 4.

1. Details: the loop figures as a centred two-column block, and the site ages round the rim. Cannula
   and insulin can fill an arc towards their 72 hours; sensor and pump battery get no such judgement, as now.
2. Lists: a few centred rows, narrower at the top and bottom, with the page shown on the rim.
3. Pull to refresh: the spinner runs round the rim instead of in a small badge.
4. Share the row text between the two layouts, so a wording change is made once.
5. Store screenshots at 260x260, and the README and REFERENCE.
6. A check on a real watch: the emulator has no touch.

## Building and testing

As in [REFERENCE](REFERENCE.md#building), with `--emulator gabbro`. On Ubuntu 24.04 in WSL the emulator also
needs `libsdl2-2.0-0 libglib2.0-0 libpixman-1-0 zlib1g libsndio7.0`; Ubuntu 22.04 is too old for it.
