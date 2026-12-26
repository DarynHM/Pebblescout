# Pebble Round 2 version

A proposal, with every screen working in the emulator on this branch. The watch is `gabbro` in the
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

![A straight port beside the round layout](round/port-vs-round.png)

Left, the Time 2 layout on the round screen: the reading itself is cut off. Right, the round layout.

- **The graph is the Time 2's**, drawn by the same code, across the middle where the circle is widest: about
  236 px, against 200 on the Time 2.
- **The reading is centred above it**, with the trend and change beside it and the age under it.
- **The rows are centred below it.** A hidden row's height goes to the graph, up to where the circle gets too
  narrow for the rows left.
- **With the graph off**, the glucose value fills the width of the circle.

The safety rules are unchanged: gaps stay gaps, forecasts are past a divider, an old reading is grey and
says `STALE`, and a failed fetch always says why.

![Low, high, stale, mmol/L, glucose only, widest values, rows hidden, graph off](round/states.png)

## Graph options

![Dots, line, rim with dots, rim with a line](round/graph-options.png)

The same made-up data four ways: two missing readings, a fall to 40, then 400 fifteen minutes later, with
boluses of 4.5, 1.2 and 6.0 U.

- **Line instead of dots** (both watches; on by default for round, off for the Time 2) joins neighbouring readings. It stops at a gap.
- **Wrap graph around the edge** (round only, off by default) puts the reading in the middle. Time runs clockwise
  from lower left, and higher glucose is further out.
- Boluses are the blue triangles with their amount; the small ones along the bottom, or inside the rim graph,
  are SMBs.

## The other screens

![Insulin, carbs and readings](round/other-screens.png)

- **There is no details screen on round.** Swiping left from the main screen goes to the insulin list, unless
  settings put another first: round has its own order, of three screens.
- **Lists:** every row is as wide as the circle allows at the first and last row, so none is cut off. A long
  list shows its page as a mark on the rim.

## How it fits the code

`src/c/round_main.h` holds the layout of the round main screen, and `round_rim.h` the rim graph. `main.c` includes it only for round watches
and calls it from `draw_main`; it calls `draw_graph` like the Time 2 does. The lists are the same code on both
watches, with round positions chosen by `PBL_IF_ROUND_ELSE`. Nothing in `src/pkjs`, `src/plugin` or the wire
protocol changes. On the Time 2, every screen was compared before and after: below the clock, only times of
day differ, with the graph options off. One case is deliberately different: a bolus at the very top of the
graph has its amount under the curve, where it used to be printed over it.

## Still to do

1. A check on a real watch: the emulator has no touch, so swipes and pull to refresh are untested on round.
2. Pull to refresh could run round the rim instead of in a small badge.
3. Share the main screen's row text between the two layouts, so a wording change is made once.
4. Store screenshots at 260x260, and the README and REFERENCE.

## Building and testing

As in [REFERENCE](REFERENCE.md#building), with `--emulator gabbro`. On Ubuntu 24.04 in WSL the emulator also
needs `libsdl2-2.0-0 libglib2.0-0 libpixman-1-0 zlib1g libsndio7.0`; Ubuntu 22.04 is too old for it.

## Settings

![The settings page on round, left, and on the Time 2, right](round/settings.png)

Each watch gets only the settings that apply to it. On round the page opens with a beta warning,
to come out once testers have used it on a real Round 2. The other pictures in this file were taken with dots,
before the line became the default on round.
