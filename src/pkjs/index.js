// Breadcrumb, phone side: keeps your places, follows your location, asks the OpenStreetMap routing servers
// (FOSSGIS's OSRM at routing.openstreetmap.de — the same map data CoMaps uses) for the way, and tells the watch
// about each turn as you go: which arrow, how far, which street, and when to buzz.
//
// Routing and route-following ideas from pebble-navi by JonnyKreng (GPL-3.0, see ATTRIBUTIONS.md).
var places = require('./places');
var settingsPage = require('./settings-page');

var SETTINGS_KEY = 'breadcrumb-settings';
var MODES = ['walking', 'cycling', 'driving'];
var SERVERS = {
  walking: 'https://routing.openstreetmap.de/routed-foot/route/v1/driving/',
  cycling: 'https://routing.openstreetmap.de/routed-bike/route/v1/driving/',
  driving: 'https://routing.openstreetmap.de/routed-car/route/v1/driving/'
};
// Per mode: off the route after this many metres; buzz this far before a turn, and again just before it
var OFF_ROUTE = [40, 50, 75];
var BUZZ_EARLY = [100, 200, 600];
var BUZZ_NEAR = [25, 40, 120];
var ARRIVED = [25, 35, 50];

// The watch's arrows (see main.c)
var A = {
  STRAIGHT: 0, SLIGHT_L: 1, LEFT: 2, SHARP_L: 3, SLIGHT_R: 4, RIGHT: 5, SHARP_R: 6, UTURN_L: 7, UTURN_R: 8,
  ROUND: 9, ARRIVE: 17, NONE: 255
};
var ST = { IDLE: 0, LOCATING: 1, ROUTING: 2, NAV: 3, REROUTE: 4, ARRIVED: 5, ERROR: 6 };
var CMD = { HELLO: 1, GO_PLACE: 2, STOP: 3, SEARCH: 4, GO_RESULT: 5, MODE: 6, RETRY: 7 };

// ---------------------------------------------------------------------------------------------------------------
// Settings: { metric, mode, buzz, places: [{ name, lat, lon, where }] }
// ---------------------------------------------------------------------------------------------------------------

function loadSettings() {
  var s;
  try { s = JSON.parse(localStorage.getItem(SETTINGS_KEY) || '{}'); } catch (e) { s = {}; }
  return {
    metric: !!s.metric,
    mode: s.mode >= 0 && s.mode <= 2 ? s.mode : 0,
    buzz: s.buzz !== false,
    places: (s.places || []).filter(function (p) { return p && p.name && isFinite(p.lat) && isFinite(p.lon); }).slice(0, 12)
  };
}

function saveSettings(s) { localStorage.setItem(SETTINGS_KEY, JSON.stringify(s)); }

// ---------------------------------------------------------------------------------------------------------------
// Messages to the watch: one at a time; a newer trip update replaces one still waiting
// ---------------------------------------------------------------------------------------------------------------

var queue = [], busy = false;

function send(msg, isNav) {
  if (isNav) {
    for (var i = queue.length - 1; i >= 0; i--) if (queue[i].nav) { queue[i] = { msg: msg, nav: true }; return pump(); }
  }
  queue.push({ msg: msg, nav: !!isNav });
  pump();
}

function pump() {
  if (busy || !queue.length) return;
  busy = true;
  var item = queue.shift();
  Pebble.sendAppMessage(item.msg, function () { busy = false; pump(); },
    function () { busy = false; setTimeout(pump, 400); });
}

// ---------------------------------------------------------------------------------------------------------------
// Little helpers
// ---------------------------------------------------------------------------------------------------------------

function get(url, ok, fail) {
  var xhr = new XMLHttpRequest();
  xhr.open('GET', url, true);
  xhr.timeout = 20000;
  xhr.onload = function () {
    if (xhr.status >= 200 && xhr.status < 300) {
      var j;
      try { j = JSON.parse(xhr.responseText); } catch (e) { return fail('Strange answer from the map'); }
      return ok(j);
    }
    fail(xhr.status === 429 ? 'The map is busy, try again' : 'Map service error ' + xhr.status);
  };
  xhr.onerror = function () { fail('No connection'); };
  xhr.ontimeout = function () { fail('No connection'); };
  xhr.send();
}

function rad(d) { return d * Math.PI / 180; }

/** Metres between two points. */
function haversine(lat1, lon1, lat2, lon2) {
  var dLat = rad(lat2 - lat1), dLon = rad(lon2 - lon1);
  var a = Math.sin(dLat / 2) * Math.sin(dLat / 2) +
    Math.cos(rad(lat1)) * Math.cos(rad(lat2)) * Math.sin(dLon / 2) * Math.sin(dLon / 2);
  return 2 * 6371000 * Math.asin(Math.sqrt(a));
}

/** The nearest point to p on the segment a–b (small distances: flat maths, scaled for latitude). */
function nearest(p, a, b) {
  var k = Math.cos(rad(p.lat));
  var ax = a[0] * k, ay = a[1], bx = b[0] * k, by = b[1], px = p.lon * k, py = p.lat;
  var dx = bx - ax, dy = by - ay, len = dx * dx + dy * dy;
  var t = len ? ((px - ax) * dx + (py - ay) * dy) / len : 0;
  t = Math.max(0, Math.min(1, t));
  return { lat: a[1] + t * (b[1] - a[1]), lon: a[0] + t * (b[0] - a[0]), t: t };
}

function short(s, n) { s = String(s || ''); return s.length > n ? s.substr(0, n - 1) + '…' : s; }

/** The watch's fonts have no accents: "Café Ñandú" → "Cafe Nandu". */
function ascii(s) {
  s = String(s || '');
  if (s.normalize) s = s.normalize('NFD').replace(/[\u0300-\u036f]/g, '');
  return s.replace(/[\u2018\u2019]/g, "'").replace(/[\u201c\u201d]/g, '"').replace(/[^\x20-\x7e…·]/g, '');
}

// ---------------------------------------------------------------------------------------------------------------
// Where you are
// ---------------------------------------------------------------------------------------------------------------

var here = null, watchId = null;

function quickFix(done) {
  navigator.geolocation.getCurrentPosition(function (pos) {
    here = { lat: pos.coords.latitude, lon: pos.coords.longitude };
    done(here);
  }, function () { done(here); }, { enableHighAccuracy: false, maximumAge: 300000, timeout: 15000 });
}

// ---------------------------------------------------------------------------------------------------------------
// Places and search
// ---------------------------------------------------------------------------------------------------------------

function sendPlaces() {
  var s = loadSettings();
  send({ PLACE_COUNT: s.places.length, MODE: s.mode, METRIC: s.metric ? 1 : 0 });
  s.places.forEach(function (p, i) {
    var msg = { PLACE_INDEX: i, PLACE_NAME: short(ascii(p.name), 27) };
    if (here) msg.PLACE_DIST = Math.round(haversine(here.lat, here.lon, p.lat, p.lon));
    send(msg);
  });
}

var results = [];

function search(query) {
  quickFix(function (pos) {
    var url = 'https://photon.komoot.io/api/?limit=6&q=' + encodeURIComponent(query) +
      (pos ? '&lat=' + pos.lat + '&lon=' + pos.lon : '');
    get(url, function (j) {
      results = (j.features || []).map(function (f) {
        var p = f.properties || {}, c = f.geometry.coordinates;
        var name = p.name || [p.housenumber, p.street].filter(Boolean).join(' ') || query;
        if (!p.name && p.city) name += ', ' + p.city;
        return { name: name, lat: c[1], lon: c[0] };
      }).slice(0, 6);
      send({ RESULT_COUNT: results.length });
      results.forEach(function (r, i) {
        var msg = { RESULT_INDEX: i, RESULT_NAME: short(ascii(r.name), 27) };
        if (pos) msg.RESULT_DIST = Math.round(haversine(pos.lat, pos.lon, r.lat, r.lon));
        send(msg);
      });
    }, function () { results = []; send({ RESULT_COUNT: 0 }); });
  });
}

/** Looks up an address (for places typed as an address in the settings). */
function geocode(text, done) {
  var url = 'https://photon.komoot.io/api/?limit=1&q=' + encodeURIComponent(text) +
    (here ? '&lat=' + here.lat + '&lon=' + here.lon : '');
  get(url, function (j) {
    var f = (j.features || [])[0];
    if (!f) return done(null);
    done({ lat: f.geometry.coordinates[1], lon: f.geometry.coordinates[0], name: (f.properties || {}).name || '' });
  }, function () { done(null); });
}

// ---------------------------------------------------------------------------------------------------------------
// The trip
// ---------------------------------------------------------------------------------------------------------------

var trip = null;   // { dest, mode, route, seg, offCount, lastRoute, buzzed, lastSent, arrived }

function arrowFor(step) {
  var m = step.maneuver || {}, type = m.type, mod = m.modifier || 'straight';
  if (type === 'arrive') return A.ARRIVE;
  var base = { 'straight': 0, 'slight left': 1, 'left': 2, 'sharp left': 3, 'slight right': 4, 'right': 5,
    'sharp right': 6, 'uturn': 7 }[mod];
  if (base === undefined) base = 0;
  if (type === 'roundabout' || type === 'rotary' || type === 'roundabout turn') {
    return base === 7 ? 16 : A.ROUND + base;   // round arrows: 9 straight … 15 sharp right, 16 all the way round
  }
  if (base === 7 && step.driving_side === 'left') return A.UTURN_R;
  return base;
}

function streetFor(step, destName) {
  var m = step.maneuver || {};
  if (m.type === 'arrive') return 'Arrive at ' + destName;
  var name = step.name || step.ref || '';
  if (!name && step.destinations) name = step.destinations.split(',')[0];
  if (m.type === 'roundabout' || m.type === 'rotary') return name ? 'Exit ' + (m.exit || 1) + ' onto ' + name : 'Take exit ' + (m.exit || 1);
  if (!name) return '';
  return (m.type === 'continue' || m.type === 'new name' ? 'on ' : 'onto ') + name;
}

function stopTrip() {
  if (watchId !== null) navigator.geolocation.clearWatch(watchId);
  watchId = null;
  trip = null;
}

function startTrip(dest) {
  stopTrip();
  var s = loadSettings();
  trip = { dest: dest, mode: s.mode, buzz: s.buzz, route: null, seg: 0, offCount: 0, lastRoute: 0, buzzed: {},
    lastSent: 0, last: null, routing: false };
  sendState(ST.LOCATING);
  watchId = navigator.geolocation.watchPosition(onFix, function (e) {
    if (trip && !trip.route) sendError(e && e.code === 1 ? 'Allow location for the Pebble app' : 'No GPS signal yet');
  }, { enableHighAccuracy: true, maximumAge: 2000, timeout: 30000 });
}

function sendState(state, extra) {
  var msg = { STATE: state, DEST: short(ascii(trip ? trip.dest.name : ''), 27) };
  for (var k in extra) msg[k] = extra[k];
  send(msg, true);
}

function sendError(text) {
  if (trip) trip.error = true;
  sendState(ST.ERROR, { ERR: short(text, 47) });
}

function plan(from) {
  if (!trip || trip.routing) return;
  trip.routing = true;
  trip.lastRoute = Date.now();
  var t = trip;
  var url = SERVERS[MODES[t.mode]] + from.lon + ',' + from.lat + ';' + t.dest.lon + ',' + t.dest.lat +
    '?overview=full&geometries=geojson&steps=true&alternatives=false';
  get(url, function (j) {
    if (trip !== t) return;
    t.routing = false;
    if (j.code !== 'Ok' || !j.routes || !j.routes.length) {
      return sendError(j.code === 'NoRoute' ? 'No way there by ' + MODES[t.mode] : 'Couldn\'t find a way there');
    }
    var r = j.routes[0], coords = r.geometry.coordinates, cum = [0];
    for (var i = 1; i < coords.length; i++) {
      cum.push(cum[i - 1] + haversine(coords[i - 1][1], coords[i - 1][0], coords[i][1], coords[i][0]));
    }
    // Where along the route each step's turn is
    var steps = [], along = 0;
    (r.legs[0].steps || []).forEach(function (st) {
      steps.push({ arrow: arrowFor(st), exit: st.maneuver.exit || 0, street: streetFor(st, t.dest.name), at: along,
        type: st.maneuver.type });
      along += st.distance;
    });
    var scale = along > 0 ? cum[cum.length - 1] / along : 1;   // keep step positions on the drawn line's scale
    steps.forEach(function (st) { st.at *= scale; });
    t.route = { coords: coords, cum: cum, total: cum[cum.length - 1], duration: r.duration, steps: steps };
    t.seg = 0;
    t.offCount = 0;
    t.buzzed = {};
    t.lastSent = 0;
    t.error = false;
    if (t.last) follow(t.last);
  }, function (err) {
    if (trip !== t) return;
    t.routing = false;
    sendError(err);
  });
}

function onFix(pos) {
  if (!trip) return;
  var p = { lat: pos.coords.latitude, lon: pos.coords.longitude, acc: pos.coords.accuracy || 50 };
  here = p;
  trip.last = p;
  if (!trip.route) {
    if (!trip.routing && !trip.error) { sendState(ST.ROUTING); plan(p); }
    return;
  }
  follow(p);
}

/** Where you are on the route: the nearest point, looking near where you were last first. */
function progress(route, p, fromSeg) {
  var best = Infinity, bestSeg = 0, bestPt = null;
  var c = route.coords, lo = Math.max(0, fromSeg - 5), hi = Math.min(c.length - 1, fromSeg + 60);
  function scan(a, b) {
    for (var i = a; i < b; i++) {
      var q = nearest(p, c[i], c[i + 1]), d = haversine(p.lat, p.lon, q.lat, q.lon);
      if (d < best) { best = d; bestSeg = i; bestPt = q; }
    }
  }
  scan(lo, hi);
  if (best > 60) scan(0, c.length - 1);   // jumped ahead or wandered: look along the whole way
  if (!bestPt) return { off: Infinity, seg: fromSeg, along: route.cum[fromSeg] || 0 };
  var segLen = route.cum[bestSeg + 1] - route.cum[bestSeg];
  return { off: best, seg: bestSeg, along: route.cum[bestSeg] + bestPt.t * segLen };
}

function follow(p) {
  var t = trip, r = t.route;
  var at = progress(r, p, t.seg);
  var mode = t.mode;
  // Off the trail: two fixes in a row well away from the route (allowing for a fuzzy GPS)
  if (at.off > OFF_ROUTE[mode] + Math.min(p.acc, 50)) {
    t.offCount++;
    if (t.offCount >= 2 && !t.routing && Date.now() - t.lastRoute > 10000) {
      sendState(ST.REROUTE, { VIBE: 1 });
      t.route = null;
      plan(p);
      return;
    }
  } else {
    t.offCount = 0;
    t.seg = at.seg;
  }
  var leftM = Math.max(0, r.total - at.along);
  var toEnd = haversine(p.lat, p.lon, t.dest.lat, t.dest.lon);
  if (leftM < ARRIVED[mode] || toEnd < ARRIVED[mode]) {
    sendState(ST.ARRIVED, { ARROW: A.ARRIVE });
    stopTrip();
    return;
  }
  // The next turn: the first step still ahead of you (the start doesn't count)
  var steps = r.steps, i = 0;
  while (i < steps.length && (steps[i].type === 'depart' || steps[i].at <= at.along + 3)) i++;
  if (i >= steps.length) i = steps.length - 1;
  var step = steps[i], next = steps[i + 1];
  var dist = Math.max(0, Math.round(step.at - at.along));
  var msg = {
    ARROW: step.arrow, EXIT: step.exit, STREET: short(ascii(step.street), 47),
    THEN_ARROW: next ? next.arrow : A.NONE, DIST: dist, LEFT_M: Math.round(leftM),
    LEFT_S: Math.round(r.duration * (r.total > 0 ? leftM / r.total : 0))
  };
  // Buzz: once a little way before the turn, twice just before it
  if (t.buzz && step.arrow !== A.STRAIGHT) {
    var key = i + ':' + step.at;
    if (dist <= BUZZ_NEAR[mode] && !t.buzzed[key + 'n']) { t.buzzed[key + 'n'] = t.buzzed[key + 'e'] = true; msg.VIBE = 2; }
    else if (dist <= BUZZ_EARLY[mode] && !t.buzzed[key + 'e']) { t.buzzed[key + 'e'] = true; msg.VIBE = 1; }
  }
  // Only send what's changed: a new turn, a buzz, the distance moving on, or every 10 s for the arrival time
  var sig = step.arrow + '|' + step.street + '|' + bucket(dist);
  if (msg.VIBE || sig !== t.lastSig || Date.now() - t.lastSent > 10000) {
    t.lastSig = sig;
    t.lastSent = Date.now();
    sendState(ST.NAV, msg);
  }
}

/** Distances shown on the watch move in steps; only send when the shown number could change. */
function bucket(m) {
  return m < 160 ? Math.round(m / 5) : m < 1000 ? Math.round(m / 15) : Math.round(m / 80);
}

// ---------------------------------------------------------------------------------------------------------------
// Pebble events
// ---------------------------------------------------------------------------------------------------------------

Pebble.addEventListener('ready', function () {
  sendPlaces();
  quickFix(function (pos) { if (pos) sendPlaces(); });
});

Pebble.addEventListener('appmessage', function (e) {
  var d = e.payload || {}, s = loadSettings();
  if (d.MODE !== undefined && d.MODE !== s.mode && d.CMD !== CMD.HELLO) { s.mode = d.MODE; saveSettings(s); }
  switch (d.CMD) {
    case CMD.HELLO:
      sendPlaces();
      break;
    case CMD.GO_PLACE:
      var p = s.places[d.PLACE_INDEX];
      if (p) startTrip({ name: p.name, lat: p.lat, lon: p.lon });
      break;
    case CMD.GO_RESULT:
      var r = results[d.RESULT_INDEX];
      if (r) startTrip(r);
      break;
    case CMD.SEARCH:
      search(d.QUERY || '');
      break;
    case CMD.RETRY:
      if (trip) startTrip(trip.dest);
      break;
    case CMD.STOP:
      stopTrip();
      break;
  }
});

Pebble.addEventListener('showConfiguration', function () {
  Pebble.openURL(settingsPage.pageUrl(loadSettings(), 'pebblejs://close#'));
});

Pebble.addEventListener('webviewclosed', function (e) {
  if (!e || !e.response) return;
  var got;
  try { got = JSON.parse(decodeURIComponent(e.response)); } catch (err) { return; }
  var s = loadSettings();
  s.metric = !!got.metric;
  s.mode = got.mode >= 0 && got.mode <= 2 ? got.mode : s.mode;
  s.buzz = got.buzz !== false;
  // Places: links and coordinates are read here; addresses are looked up one by one
  var list = (got.places || []).slice(0, 12), out = [], i = 0;
  function next() {
    if (i >= list.length) {
      s.places = out;
      saveSettings(s);
      return sendPlaces();
    }
    var item = list[i++], name = String(item.name || '').trim(), where = String(item.where || '').trim();
    var ll = places.parseWhere(where);
    if (ll) { out.push({ name: name || ll.name || 'Place', lat: ll.lat, lon: ll.lon, where: where }); return next(); }
    // Already found before (an address looked up last time, unchanged since)
    if (item.lat != null && isFinite(item.lat)) { out.push({ name: name || 'Place', lat: +item.lat, lon: +item.lon, where: where }); return next(); }
    if (!where) return next();
    geocode(where, function (g) {
      if (g) out.push({ name: name || g.name || where, lat: g.lat, lon: g.lon, where: where });
      next();
    });
  }
  next();
});
