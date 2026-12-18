// Turning what you paste into a place: CoMaps share links (comaps.at/…, and Organic Maps' omaps.app/… and older
// ge0.me/… short links), cm:// and om:// links, geo: links, OpenStreetMap and Google Maps links, or plain
// "latitude, longitude". Anything else is looked up as an address (in index.js).
//
// These functions are also copied into the settings page (settings-page.js), so they use plain ES5 and nothing
// from outside themselves.

/** Decodes a ge0 short code (CoMaps / Organic Maps / MAPS.ME share links) to { lat, lon }, or null. */
function decodeGe0(code) {
  var ALPHABET = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_';
  var MAX_BYTES = 10, MAX_BITS = MAX_BYTES * 3;
  if (!code || code.length < 2 || code.length > 11) return null;
  if (ALPHABET.indexOf(code.charAt(0)) < 0) return null;
  var latLon = code.substr(1), lat = 0, lon = 0;
  for (var i = 0, shift = MAX_BITS - 3; i < latLon.length; i++, shift -= 3) {
    var a = ALPHABET.indexOf(latLon.charAt(i));
    if (a < 0) return null;
    var lat1 = (((a >> 5) & 1) << 2) | (((a >> 3) & 1) << 1) | ((a >> 1) & 1);
    var lon1 = (((a >> 4) & 1) << 2) | (((a >> 2) & 1) << 1) | (a & 1);
    lat |= lat1 << shift;
    lon |= lon1 << shift;
  }
  var middle = 1 << (3 * (MAX_BYTES - latLon.length) - 1);
  lat += middle;
  lon += middle;
  lat = (lat / ((1 << MAX_BITS) - 1)) * 180 - 90;
  lon = (lon / (1 << MAX_BITS)) * 360 - 180;
  lat = Math.round(lat * 1e5) / 1e5;
  lon = Math.round(lon * 1e5) / 1e5;
  if (!(lat > -90 && lat < 90 && lon > -180 && lon < 180)) return null;
  return { lat: lat, lon: lon };
}

/**
 * What a pasted line points at: { lat, lon, name } (name may be empty), or null when it isn't a link or coordinates
 * (then it's treated as an address).
 */
function parseWhere(text) {
  function nice(s) {
    if (!s) return '';
    s = s.replace(/\+|_/g, ' ');
    try { s = decodeURIComponent(s); } catch (e) { /* keep as it is */ }
    return s.replace(/^\s+|\s+$/g, '');
  }
  function ok(lat, lon, name) {
    lat = parseFloat(lat); lon = parseFloat(lon);
    if (isNaN(lat) || isNaN(lon) || lat <= -90 || lat >= 90 || lon <= -180 || lon >= 180) return null;
    return { lat: Math.round(lat * 1e6) / 1e6, lon: Math.round(lon * 1e6) / 1e6, name: name || '' };
  }
  if (!text) return null;
  var t = String(text).replace(/^\s+|\s+$/g, ''), m;
  // CoMaps shares a message like "Coffee on Main https://comaps.at/B4srhdHVVt/Coffee_on_Main": use the link in it
  m = /(?:https?:\/\/)?(?:www\.)?(?:comaps\.(?:at|app)|omaps\.app|ge0\.me)\/([^\s?#]+)/i.exec(t);
  if (m) {
    var parts = m[1].split('/');
    var clear = /^(-?\d+\.\d+)[,;](-?\d+\.\d+)/.exec(parts[0]);
    if (clear) return ok(clear[1], clear[2], nice(parts[1]));
    var ll = decodeGe0(parts[0]);
    if (ll) return ok(ll.lat, ll.lon, nice(parts[1]));
  }
  // cm://map?ll=lat,lon&n=Name (CoMaps), om://… (Organic Maps), mapsme://…
  m = /(?:cm|om|mapsme|mwm):\/\/[^\s]*?[?&]ll=(-?\d+(?:\.\d+)?),(-?\d+(?:\.\d+)?)/i.exec(t);
  if (m) {
    var n = /[?&]n=([^&\s]*)/.exec(t);
    return ok(m[1], m[2], n ? nice(n[1]) : '');
  }
  // geo:lat,lon or geo:0,0?q=lat,lon(Name)
  m = /geo:(-?\d+(?:\.\d+)?),(-?\d+(?:\.\d+)?)(?:[^?\s]*\?q=(-?\d+(?:\.\d+)?),(-?\d+(?:\.\d+)?)(?:\(([^)]*)\))?)?/i.exec(t);
  if (m) {
    if (m[3] && m[4]) return ok(m[3], m[4], nice(m[5]));
    if (+m[1] !== 0 || +m[2] !== 0) return ok(m[1], m[2], '');
  }
  // openstreetmap.org: ?mlat=…&mlon=… or #map=zoom/lat/lon
  m = /[?&]mlat=(-?\d+(?:\.\d+)?)[^\s]*?[?&]mlon=(-?\d+(?:\.\d+)?)/.exec(t);
  if (m) return ok(m[1], m[2], '');
  m = /#map=\d+\/(-?\d+(?:\.\d+)?)\/(-?\d+(?:\.\d+)?)/.exec(t);
  if (m) return ok(m[1], m[2], '');
  // Google Maps: …/@lat,lon,… or ?q=lat,lon
  m = /@(-?\d+\.\d+),(-?\d+\.\d+)/.exec(t);
  if (m) return ok(m[1], m[2], '');
  m = /[?&](?:q|query|ll|daddr)=(-?\d+\.\d+),\s*(-?\d+\.\d+)/.exec(t);
  if (m) return ok(m[1], m[2], '');
  // Plain coordinates: "39.0997, -94.5786" (also with N/S/E/W)
  m = /^(-?\d{1,2}(?:\.\d+)?)\s*°?\s*([NS])?\s*[, ]\s*(-?\d{1,3}(?:\.\d+)?)\s*°?\s*([EW])?$/i.exec(t);
  if (m) {
    var la = parseFloat(m[1]), lo = parseFloat(m[3]);
    if (m[2] && /s/i.test(m[2])) la = -Math.abs(la);
    if (m[4] && /w/i.test(m[4])) lo = -Math.abs(lo);
    return ok(la, lo, '');
  }
  return null;
}

module.exports = { decodeGe0: decodeGe0, parseWhere: parseWhere };
