# Breadcrumb

Simple, hand-drawn turn-by-turn directions for Pebble — made to go with **CoMaps**, on the same OpenStreetMap data.

Crumb, a small slice of bread, keeps you company: a big drawn arrow for the next turn, how far it is, the street, and a
buzz on your wrist as you get close. Designed for the **Pebble Steel**; works on every Pebble (aplite, basalt, chalk,
diorite, emery, flint, gabbro).

## Using it

1. In the Pebble phone app, open Breadcrumb's **Settings** and add your places. In CoMaps, tap a place → **Share** →
   copy the link and paste it in (`https://comaps.at/…`). geo: links, `cm://` links, OpenStreetMap or Google Maps links,
   plain coordinates and addresses work too.
2. On the watch, pick a place (or **Speak a place** on watches with a microphone), and go.
3. **UP / DOWN**: switch between the turn and the trip (distance left, arrival time). **BACK**: stop.
4. **Travel by** on the first screen switches between walking, cycling and driving.

Distances are in miles and feet by default (kilometres and metres in the settings); arrival times follow the watch's
12/24-hour setting.

## How it works

- `src/c/main.c` — the watch app. Every drawing (Crumb, the arrows, the crumbs) is drawn with the watch's own graphics:
  ink first, then colour slightly off the lines, like a quick sketch.
- `src/pkjs/index.js` — the phone side: follows your location, asks OSRM (routing.openstreetmap.de) for the route,
  works out the next turn and reroutes when you wander off.
- `src/pkjs/places.js` — turns CoMaps share links (ge0 short codes) and other links into coordinates.
- `src/pkjs/settings-page.js` — the settings page.

## Build

```sh
pebble build                       # every watch
BREADCRUMB_DEMO=1 pebble build     # a made-up walk that tours the screens, for screenshots
```

Every push to `main` builds Breadcrumb for all watches and puts emulator screenshots on the `screens` branch.

## Licence

GPL-3.0-or-later. See [ATTRIBUTIONS.md](ATTRIBUTIONS.md).
