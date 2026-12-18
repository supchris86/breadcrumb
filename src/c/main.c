/*
 * Breadcrumb — simple, hand-drawn turn-by-turn directions for Pebble, on OpenStreetMap (the map data CoMaps uses).
 *
 *   Where to?    your saved places (added in the Pebble app's settings, CoMaps share links welcome), or speak a
 *                place, and how you're travelling (walking, cycling or driving)
 *   The turn     a big hand-drawn arrow, how far to it, and the street — with a buzz as you get close
 *   The trip     UP / DOWN: how far is left and when you'll get there
 *   Crumb        the little slice of bread who keeps you company: finding you, plotting the way, recalculating
 *                when you wander off, and cheering when you arrive
 *
 * The phone (src/pkjs/index.js) follows your location, asks the OpenStreetMap routing servers for the way and
 * works out each turn; the watch draws everything itself, no images. Designed for the Pebble Steel, works on all.
 *
 * Copyright (C) 2026 supchris86. GPL-3.0-or-later (see LICENSE). Routing ideas from pebble-navi by JonnyKreng
 * (GPL-3.0, see ATTRIBUTIONS.md).
 */
#include <pebble.h>

// Watch → phone
enum { CMD_HELLO = 1, CMD_GO_PLACE = 2, CMD_STOP = 3, CMD_SEARCH = 4, CMD_GO_RESULT = 5, CMD_MODE = 6, CMD_RETRY = 7 };
// How the trip is going
enum { ST_IDLE, ST_LOCATING, ST_ROUTING, ST_NAV, ST_REROUTE, ST_ARRIVED, ST_ERROR };
// The arrows (the phone turns each OpenStreetMap step into one of these)
enum {
  A_STRAIGHT, A_SLIGHT_L, A_LEFT, A_SHARP_L, A_SLIGHT_R, A_RIGHT, A_SHARP_R, A_UTURN_L, A_UTURN_R,
  A_ROUND_STRAIGHT, A_ROUND_SLIGHT_L, A_ROUND_L, A_ROUND_SHARP_L, A_ROUND_SLIGHT_R, A_ROUND_R, A_ROUND_SHARP_R,
  A_ROUND_UTURN, A_ARRIVE, A_NONE = 255
};
enum { MODE_WALK, MODE_BIKE, MODE_CAR };

#define MAX_PLACES 12
#define MAX_RESULTS 6
#define NAME_LEN 28

// ---------------------------------------------------------------------------------------------------------------
// State
// ---------------------------------------------------------------------------------------------------------------

typedef struct {
  uint8_t state, arrow, exit, then_arrow;
  int32_t dist;          // metres to the next turn
  int32_t left_m, left_s; // metres and seconds to the end
  char street[48];
  char dest[NAME_LEN];
  char err[48];
} Nav;

static Nav s_nav;
static uint8_t s_mode = MODE_WALK;
static bool s_metric;
static char s_places[MAX_PLACES][NAME_LEN];
static int32_t s_place_dist[MAX_PLACES];
static int s_place_count;
static char s_results[MAX_RESULTS][NAME_LEN];
static int32_t s_result_dist[MAX_RESULTS];
static int s_result_count = -1;          // -1: still looking
static char s_query[64];

static Window *s_home, *s_results_win, *s_nav_win;
static MenuLayer *s_menu, *s_results_menu;
static Layer *s_nav_layer;
static int s_card;                         // 0: the turn, 1: the trip
static int s_spin;                         // the crumbs that trot along while waiting
static AppTimer *s_spin_timer;
#if defined(PBL_MICROPHONE)
static DictationSession *s_dictation;
#endif

#define KEY_MODE 1
#define KEY_COUNT 2
#define KEY_METRIC 3
#define KEY_PLACE0 10   // 10..21: the place names, so the list shows straight away

// ---------------------------------------------------------------------------------------------------------------
// Colours and type
// ---------------------------------------------------------------------------------------------------------------

#define PAPER   PBL_IF_COLOR_ELSE(GColorPastelYellow, GColorWhite)
#define INK     GColorBlack
#define ACCENT  PBL_IF_COLOR_ELSE(GColorOrange, GColorWhite)
#define CRUST   PBL_IF_COLOR_ELSE(GColorWindsorTan, GColorBlack)
#define CRUMB   PBL_IF_COLOR_ELSE(GColorRajah, GColorWhite)
#define SOFT    PBL_IF_COLOR_ELSE(GColorArmyGreen, GColorBlack)
#define BERRY   PBL_IF_COLOR_ELSE(GColorFolly, GColorBlack)

static bool big_screen(GRect b) { return b.size.w >= 200; }   // emery and gabbro

static GFont font(const char *key) { return fonts_get_system_font(key); }

static void text(GContext *ctx, const char *s, const char *key, GRect box, GTextAlignment align, GColor color) {
  graphics_context_set_text_color(ctx, color);
  graphics_draw_text(ctx, s, font(key), box, GTextOverflowModeTrailingEllipsis, align, NULL);
}

static int text_w(const char *s, const char *key) {
  return graphics_text_layout_get_content_size(s, font(key), GRect(0, 0, 400, 60), GTextOverflowModeWordWrap,
                                               GTextAlignmentLeft).w;
}

// ---------------------------------------------------------------------------------------------------------------
// Words: distances and times
// ---------------------------------------------------------------------------------------------------------------

/** "0.3" + "mi", "350" + "ft", "1.2" + "km", "80" + "m". */
static void distance(int32_t m, char *num, int nlen, const char **unit) {
  if (m < 0) m = 0;
  if (s_metric) {
    if (m < 1000) {
      int r = m < 100 ? (m + 2) / 5 * 5 : (m + 5) / 10 * 10;
      snprintf(num, nlen, "%d", r);
      *unit = "m";
    } else if (m < 10000) {
      int t = (m + 50) / 100;
      snprintf(num, nlen, "%d.%d", t / 10, t % 10);
      *unit = "km";
    } else {
      snprintf(num, nlen, "%d", (int)((m + 500) / 1000));
      *unit = "km";
    }
  } else {
    int32_t ft = m * 3281 / 1000;
    if (ft < 528) {                               // under a tenth of a mile: feet
      int r = ft < 100 ? (ft + 5) / 10 * 10 : (ft + 25) / 50 * 50;
      snprintf(num, nlen, "%d", r);
      *unit = "ft";
    } else {
      int32_t tenths = (m * 10 + 804) / 1609;     // tenths of a mile, rounded
      if (tenths < 100) snprintf(num, nlen, "%d.%d", (int)(tenths / 10), (int)(tenths % 10));
      else snprintf(num, nlen, "%d", (int)((tenths + 5) / 10));
      *unit = "mi";
    }
  }
}

static void distance_text(int32_t m, char *buf, int n) {
  char num[12];
  const char *unit;
  distance(m, num, sizeof(num), &unit);
  snprintf(buf, n, "%s %s", num, unit);
}

static void clock_text(time_t t, char *buf, int n) {
  struct tm *tm = localtime(&t);
  if (clock_is_24h_style()) strftime(buf, n, "%H:%M", tm);
  else {
    strftime(buf, n, "%I:%M %p", tm);
    if (buf[0] == '0') memmove(buf, buf + 1, strlen(buf));
  }
}

static void duration_text(int32_t s, char *buf, int n) {
  int mins = (s + 59) / 60;
  if (mins < 60) snprintf(buf, n, "%d min", mins < 1 ? 1 : mins);
  else snprintf(buf, n, "%d h %02d", mins / 60, mins % 60);
}

static const char *mode_name(void) {
  return s_mode == MODE_CAR ? "Driving" : s_mode == MODE_BIKE ? "Cycling" : "Walking";
}

// ---------------------------------------------------------------------------------------------------------------
// Hand drawing: wobbly ink lines, a colour fill a little off the lines, crumbs
// ---------------------------------------------------------------------------------------------------------------

/** A small, steady wobble: the same drawing always wobbles the same way. */
static int wobble(int seed, int i) {
  uint32_t x = (uint32_t)(seed * 7919 + i * 104729);
  x ^= x >> 13; x *= 0x5bd1e995; x ^= x >> 15;
  return (int)(x % 3) - 1;
}

/** A thick line through points, with round joints; a wobble of j pixels makes it look drawn by hand. */
static void stroke(GContext *ctx, const GPoint *p, int n, int width, GColor color, int j, int seed) {
  graphics_context_set_stroke_color(ctx, color);
  graphics_context_set_fill_color(ctx, color);
  graphics_context_set_stroke_width(ctx, width);
  for (int i = 0; i + 1 < n; i++) {
    GPoint a = p[i], b = p[i + 1];
    const int parts = 3;
    GPoint prev = a;
    for (int k = 1; k <= parts; k++) {
      GPoint q = GPoint(a.x + (b.x - a.x) * k / parts, a.y + (b.y - a.y) * k / parts);
      if (k < parts && j) { q.x += wobble(seed, i * 7 + k) * j; q.y += wobble(seed + 3, i * 7 + k) * j; }
      graphics_draw_line(ctx, prev, q);
      prev = q;
    }
    graphics_fill_circle(ctx, b, width / 2);
  }
  graphics_fill_circle(ctx, p[0], width / 2);
}

static void triangle(GContext *ctx, GPoint a, GPoint b, GPoint c, GColor color) {
  GPoint pts[3] = { a, b, c };
  GPathInfo info = { .num_points = 3, .points = pts };
  GPath *path = gpath_create(&info);
  graphics_context_set_fill_color(ctx, color);
  gpath_draw_filled(ctx, path);
  graphics_context_set_stroke_color(ctx, color);
  graphics_context_set_stroke_width(ctx, 1);
  gpath_draw_outline(ctx, path);
  gpath_destroy(path);
}

static GPoint shift(GPoint p, int dx, int dy) { return GPoint(p.x + dx, p.y + dy); }

/** A few breadcrumbs scattered on the ground. */
static void crumbs(GContext *ctx, GPoint at, int size, int seed) {
  static const int8_t dx[] = { 0, 9, -7, 16, 4 }, dy[] = { 0, 4, 6, -2, 10 };
  for (int i = 0; i < 5; i++) {
    int r = (size + (i % 2)) / 2 + 1;
    GPoint c = GPoint(at.x + dx[i] * size / 4 + wobble(seed, i), at.y + dy[i] * size / 4);
    graphics_context_set_fill_color(ctx, CRUST);
    graphics_fill_circle(ctx, c, r + 1);
    graphics_context_set_fill_color(ctx, CRUMB);
    graphics_fill_circle(ctx, shift(c, -1, -1), r - 1 > 0 ? r - 1 : 1);
  }
}

// ---------------------------------------------------------------------------------------------------------------
// Crumb, the slice of bread
// ---------------------------------------------------------------------------------------------------------------

enum { MOOD_HAPPY, MOOD_THINK, MOOD_OOPS, MOOD_PARTY, MOOD_SAD };

/** Crumb, centred at c, s pixels wide; t makes him bob (0..3). */
static void draw_crumb(GContext *ctx, GPoint c, int s, int mood, int t) {
  int hw = s / 2, top = c.y - s * 2 / 5 + (t % 2), bottom = c.y + s / 2 + (t % 2);
  int r = s / 4 + 1;
  GPoint lt = GPoint(c.x - hw + r, top), rt = GPoint(c.x + hw - r, top);
  // Little feet
  graphics_context_set_fill_color(ctx, INK);
  graphics_fill_rect(ctx, GRect(c.x - hw / 2 - 2, bottom, 5, s / 8 + 2), 2, GCornersAll);
  graphics_fill_rect(ctx, GRect(c.x + hw / 2 - 2, bottom, 5, s / 8 + 2), 2, GCornersAll);
  // Arms: up for a party, out for "oops", down otherwise
  graphics_context_set_stroke_color(ctx, INK);
  graphics_context_set_stroke_width(ctx, 3);
  int ay = c.y + s / 8;
  if (mood == MOOD_PARTY) {
    graphics_draw_line(ctx, GPoint(c.x - hw, ay), GPoint(c.x - hw - s / 4, ay - s / 3));
    graphics_draw_line(ctx, GPoint(c.x + hw, ay), GPoint(c.x + hw + s / 4, ay - s / 3));
  } else if (mood == MOOD_OOPS || mood == MOOD_SAD) {
    graphics_draw_line(ctx, GPoint(c.x - hw, ay), GPoint(c.x - hw - s / 4, ay - s / 10));
    graphics_draw_line(ctx, GPoint(c.x + hw, ay), GPoint(c.x + hw + s / 4, ay - s / 10));
  } else {
    graphics_draw_line(ctx, GPoint(c.x - hw, ay), GPoint(c.x - hw - s / 6, ay + s / 5));
    graphics_draw_line(ctx, GPoint(c.x + hw, ay), GPoint(c.x + hw + s / 6, ay + s / 5));
  }
  // Crust: the loaf's two round bumps on top, and the slice
  graphics_context_set_fill_color(ctx, PBL_IF_COLOR_ELSE(CRUST, INK));
  graphics_fill_circle(ctx, lt, r + 2);
  graphics_fill_circle(ctx, rt, r + 2);
  graphics_fill_rect(ctx, GRect(c.x - hw - 2, top, s + 4, bottom - top + 2), s / 6, GCornersBottom);
  graphics_fill_rect(ctx, GRect(lt.x, top - r - 2, rt.x - lt.x, r + 2), 0, GCornerNone);
  // The soft inside
  graphics_context_set_fill_color(ctx, CRUMB);
  graphics_fill_circle(ctx, lt, r - 1);
  graphics_fill_circle(ctx, rt, r - 1);
  graphics_fill_rect(ctx, GRect(c.x - hw + 2, top, s - 4, bottom - top - 2), s / 8, GCornersBottom);
  graphics_fill_rect(ctx, GRect(lt.x, top - r + 1, rt.x - lt.x, r), 0, GCornerNone);
  // Air holes in the bread
  graphics_context_set_fill_color(ctx, PBL_IF_COLOR_ELSE(GColorChromeYellow, INK));
  graphics_fill_circle(ctx, GPoint(c.x - hw / 2, bottom - s / 6), 1);
  graphics_fill_circle(ctx, GPoint(c.x + hw / 2 + 1, top + 2), 1);
  // Face
  int ey = c.y - s / 12 + (t % 2), ex = s / 6 + 1, er = s >= 40 ? 3 : 2;
  graphics_context_set_fill_color(ctx, INK);
  if (mood == MOOD_PARTY) {                     // happy squint: ^ ^
    graphics_context_set_stroke_width(ctx, 2);
    graphics_draw_line(ctx, GPoint(c.x - ex - er, ey + 1), GPoint(c.x - ex, ey - er));
    graphics_draw_line(ctx, GPoint(c.x - ex, ey - er), GPoint(c.x - ex + er, ey + 1));
    graphics_draw_line(ctx, GPoint(c.x + ex - er, ey + 1), GPoint(c.x + ex, ey - er));
    graphics_draw_line(ctx, GPoint(c.x + ex, ey - er), GPoint(c.x + ex + er, ey + 1));
  } else {
    graphics_fill_circle(ctx, GPoint(c.x - ex, ey), er);
    graphics_fill_circle(ctx, GPoint(c.x + ex, ey), er);
    if (mood == MOOD_THINK) {                   // looking up and to the side, thinking
      graphics_context_set_fill_color(ctx, GColorWhite);
      graphics_fill_circle(ctx, GPoint(c.x - ex + 1, ey - 1), er / 2);
      graphics_fill_circle(ctx, GPoint(c.x + ex + 1, ey - 1), er / 2);
    }
  }
#if defined(PBL_COLOR)
  graphics_context_set_fill_color(ctx, GColorMelon);   // rosy cheeks
  graphics_fill_circle(ctx, GPoint(c.x - ex - er - 2, ey + er + 2), er - 1 > 1 ? er - 1 : 1);
  graphics_fill_circle(ctx, GPoint(c.x + ex + er + 2, ey + er + 2), er - 1 > 1 ? er - 1 : 1);
#endif
  // Mouth
  int my = ey + s / 6 + 1, mw = s / 7 + 1;
  graphics_context_set_stroke_color(ctx, INK);
  graphics_context_set_stroke_width(ctx, 2);
  switch (mood) {
    case MOOD_PARTY:
      graphics_context_set_fill_color(ctx, INK);
      graphics_fill_rect(ctx, GRect(c.x - mw, my - 1, mw * 2 + 1, mw + 2), mw, GCornersBottom);
      break;
    case MOOD_OOPS:
      graphics_draw_circle(ctx, GPoint(c.x, my + 1), mw / 2 + 1);
      break;
    case MOOD_SAD:
      graphics_draw_line(ctx, GPoint(c.x - mw, my + 2), GPoint(c.x, my));
      graphics_draw_line(ctx, GPoint(c.x, my), GPoint(c.x + mw, my + 2));
      break;
    case MOOD_THINK:
      graphics_draw_line(ctx, GPoint(c.x - mw / 2, my + 1), GPoint(c.x + mw, my));
      break;
    default:
      graphics_draw_line(ctx, GPoint(c.x - mw, my), GPoint(c.x - mw / 2, my + 2));
      graphics_draw_line(ctx, GPoint(c.x - mw / 2, my + 2), GPoint(c.x + mw / 2, my + 2));
      graphics_draw_line(ctx, GPoint(c.x + mw / 2, my + 2), GPoint(c.x + mw, my));
  }
}

// ---------------------------------------------------------------------------------------------------------------
// The arrows
// ---------------------------------------------------------------------------------------------------------------

/** Degrees clockwise from straight ahead for each turn. */
static int turn_angle(int a) {
  switch (a) {
    case A_SLIGHT_L: case A_ROUND_SLIGHT_L: return -45;
    case A_LEFT: case A_ROUND_L: return -90;
    case A_SHARP_L: case A_ROUND_SHARP_L: return -135;
    case A_SLIGHT_R: case A_ROUND_SLIGHT_R: return 45;
    case A_RIGHT: case A_ROUND_R: return 90;
    case A_SHARP_R: case A_ROUND_SHARP_R: return 135;
    case A_ROUND_UTURN: return 180;
    default: return 0;
  }
}

static GPoint along(GPoint from, int deg, int len) {
  int32_t ang = DEG_TO_TRIGANGLE(deg);
  return GPoint(from.x + sin_lookup(ang) * len / TRIG_MAX_RATIO, from.y - cos_lookup(ang) * len / TRIG_MAX_RATIO);
}

/** An arrowhead at tip-end e pointing along deg, for a shaft w wide; grow makes the ink edge. */
static void head(GContext *ctx, GPoint e, int deg, int w, int grow, GColor color) {
  int len = w * 13 / 10 + grow, half = w * 5 / 4 + grow;
  GPoint tip = along(e, deg, len);
  GPoint base = along(e, deg, -grow / 2);
  triangle(ctx, tip, along(base, deg - 90, half), along(base, deg + 90, half), color);
}

/** The arrow for a turn, filling box: ink first, then colour a touch off the lines, like a quick sketch. */
static void draw_arrow(GContext *ctx, GRect box, int arrow, int exit_no) {
  int w = box.size.w / 7;
  if (w > box.size.h / 6) w = box.size.h / 6;
  if (w < 8) w = 8;
  int ink = w + 6;
  int cx = box.origin.x + box.size.w / 2;
  GPoint bottom = GPoint(cx, box.origin.y + box.size.h - w / 2 - 2);
  GPoint pts[10];
  int n = 0, end_deg = 0;
  int seed = arrow + 11;

  if (arrow == A_ARRIVE) {
    // A path up to a flag on a little hill
    GPoint pole = GPoint(cx + w / 2, box.origin.y + w);
    GPoint foot = GPoint(cx + w / 2, box.origin.y + box.size.h * 2 / 3);
    pts[0] = bottom; pts[1] = shift(foot, -w / 2, w); n = 2;
    stroke(ctx, pts, n, ink, INK, 1, seed);
    stroke(ctx, pts, n, w, ACCENT, 0, seed);
    graphics_context_set_fill_color(ctx, INK);
    graphics_fill_circle(ctx, GPoint(foot.x - w / 2, foot.y + w / 2), w);
    graphics_context_set_fill_color(ctx, SOFT);
    graphics_fill_circle(ctx, GPoint(foot.x - w / 2 - 1, foot.y + w / 2 - 1), w - 3);
    GPoint pole_pts[2] = { foot, pole };
    stroke(ctx, pole_pts, 2, 4, INK, 0, seed);
    int fh = box.size.h / 4;
    triangle(ctx, shift(pole, 1, -1), shift(pole, fh + 4, fh / 3 + 1), shift(pole, 1, fh * 2 / 3 + 2), INK);
    triangle(ctx, shift(pole, 3, 2), shift(pole, fh, fh / 3 + 1), shift(pole, 3, fh * 2 / 3 - 1), BERRY);
    return;
  }

  if (arrow == A_UTURN_L || arrow == A_UTURN_R) {
    int side = arrow == A_UTURN_L ? -1 : 1;     // the shaft goes up on one side and comes back down the other
    int gap = box.size.w / 5, topy = box.origin.y + box.size.h / 4;
    int x0 = cx - side * gap / 2, x1 = cx + side * gap / 2;
    pts[n++] = GPoint(x0, bottom.y);
    pts[n++] = GPoint(x0, topy + gap / 2);
    pts[n++] = GPoint(x0 + side * gap / 6, topy + gap / 8);
    pts[n++] = GPoint(cx, topy);
    pts[n++] = GPoint(x1 - side * gap / 6, topy + gap / 8);
    pts[n++] = GPoint(x1, topy + gap / 2);
    pts[n++] = GPoint(x1, topy + box.size.h / 3);
    end_deg = 180;
  } else if (arrow >= A_ROUND_STRAIGHT && arrow <= A_ROUND_UTURN) {
    // A roundabout: come up to the ring, go round, leave by the arm for this exit
    int rr = box.size.h / 5;
    GPoint ring = GPoint(cx, box.origin.y + box.size.h / 2 - w / 2);
    GPoint entry = GPoint(cx, ring.y + rr);
    GPoint in_pts[2] = { bottom, entry };
    stroke(ctx, in_pts, 2, ink, INK, 1, seed);
    graphics_context_set_stroke_color(ctx, INK);
    graphics_context_set_stroke_width(ctx, ink);
    graphics_draw_circle(ctx, ring, rr);
    int deg = turn_angle(arrow);
    GPoint from = along(ring, deg, rr);
    GPoint to = along(ring, deg, rr + box.size.h / 4);
    GPoint out_pts[2] = { from, to };
    stroke(ctx, out_pts, 2, ink, INK, 1, seed);
    head(ctx, to, deg, w, 3, INK);
    // colour
    stroke(ctx, in_pts, 2, w, ACCENT, 0, seed);
    graphics_context_set_stroke_color(ctx, ACCENT);
    graphics_context_set_stroke_width(ctx, w);
    graphics_draw_circle(ctx, shift(ring, -1, -1), rr);
    stroke(ctx, out_pts, 2, w, ACCENT, 0, seed);
    head(ctx, shift(to, -1, -1), deg, w, 0, ACCENT);
    if (exit_no > 0) {
      char num[4];
      snprintf(num, sizeof(num), "%d", exit_no);
      graphics_context_set_fill_color(ctx, PAPER);
      graphics_fill_circle(ctx, ring, rr - w / 2 - 2 > 6 ? rr - w / 2 - 2 : 6);
      const char *key = rr > 22 ? FONT_KEY_GOTHIC_24_BOLD : FONT_KEY_GOTHIC_18_BOLD;
      text(ctx, num, key, GRect(ring.x - 15, ring.y - (rr > 22 ? 16 : 12), 30, 26), GTextAlignmentCenter, INK);
    }
    crumbs(ctx, GPoint(cx - w * 2 - 4, bottom.y - 4), w / 3 + 2, seed);
    return;
  } else {
    int deg = turn_angle(arrow);
    int bend = arrow == A_STRAIGHT ? box.origin.y + w : box.origin.y + box.size.h * 11 / 20;
    // Bigger turns bend lower and leave a shorter arm, so everything fits the box
    int arm = arrow == A_STRAIGHT ? 0 : (deg == 45 || deg == -45 ? box.size.h * 2 / 5 : box.size.w * 3 / 10);
    int sx = cx - (deg > 0 ? arm / 3 : deg < 0 ? -arm / 3 : 0);
    pts[n++] = GPoint(sx, bottom.y);
    pts[n++] = GPoint(sx, bend);
    if (arrow != A_STRAIGHT) {
      if (deg == 135 || deg == -135) arm = arm * 3 / 4;
      pts[n++] = along(GPoint(sx, bend), deg, arm);
    }
    end_deg = arrow == A_STRAIGHT ? 0 : deg;
    bottom = pts[0];
  }
  GPoint end = pts[n - 1];
  stroke(ctx, pts, n, ink, INK, 1, seed);
  head(ctx, end, end_deg, w, 3, INK);
  GPoint fill_pts[10];
  for (int i = 0; i < n; i++) fill_pts[i] = shift(pts[i], -1, -1);
  stroke(ctx, fill_pts, n, w, ACCENT, 0, seed);
  head(ctx, shift(end, -1, -1), end_deg, w, 0, ACCENT);
  crumbs(ctx, GPoint(bottom.x - w * 2 - 4, bottom.y - 6), w / 3 + 2, seed);
}

/** A small arrow for "then …" hints and menu rows. */
static void draw_mini_arrow(GContext *ctx, GRect box, int arrow) {
  if (arrow == A_NONE) return;
  int deg = turn_angle(arrow);
  if (arrow == A_UTURN_L) deg = -180;
  if (arrow == A_UTURN_R) deg = 180;
  GPoint c = GPoint(box.origin.x + box.size.w / 2, box.origin.y + box.size.h - 3);
  GPoint mid = GPoint(c.x, box.origin.y + box.size.h / 2);
  GPoint end = arrow == A_STRAIGHT || arrow == A_ARRIVE ? GPoint(c.x, box.origin.y + 4) : along(mid, deg, box.size.w / 3);
  GPoint pts[3] = { c, mid, end };
  stroke(ctx, pts, 3, 3, INK, 0, 0);
  int d = arrow == A_STRAIGHT || arrow == A_ARRIVE ? 0 : deg;
  GPoint tip = along(end, d, 5);
  triangle(ctx, tip, along(end, d - 90, 4), along(end, d + 90, 4), INK);
}

// ---------------------------------------------------------------------------------------------------------------
// The navigation window
// ---------------------------------------------------------------------------------------------------------------

static GRect inset(GRect b) {
#if defined(PBL_ROUND)
  return grect_inset(b, GEdgeInsets(b.size.h / 10, b.size.w / 9));
#else
  return grect_inset(b, GEdgeInsets(2, 4));
#endif
}

static void paper(GContext *ctx, GRect b) {
  graphics_context_set_fill_color(ctx, PAPER);
  graphics_fill_rect(ctx, b, 0, GCornerNone);
#if defined(PBL_COLOR)
  // faint ruled lines, like a notebook
  graphics_context_set_stroke_color(ctx, GColorIcterine);
  graphics_context_set_stroke_width(ctx, 1);
  for (int y = 22; y < b.size.h; y += 22) graphics_draw_line(ctx, GPoint(0, y), GPoint(b.size.w, y));
#endif
}

/** Crumb with a caption: finding you, plotting, recalculating, arrived, trouble. */
static void draw_status(GContext *ctx, GRect b) {
  GRect c = inset(b);
  bool big = big_screen(b);
  int s = big ? 64 : 50;
  int mood = MOOD_THINK;
  const char *title = "Finding you", *sub = "Looking for a GPS signal";
  switch (s_nav.state) {
    case ST_ROUTING: title = "Plotting a path"; sub = s_nav.dest; break;
    case ST_REROUTE: mood = MOOD_OOPS; title = "Off the trail!"; sub = "Finding a new way"; break;
    case ST_ARRIVED: mood = MOOD_PARTY; title = "You made it!"; sub = s_nav.dest; break;
    case ST_ERROR: mood = MOOD_SAD; title = "Lost the trail"; sub = s_nav.err; break;
    default: break;
  }
  GPoint mid = GPoint(c.origin.x + c.size.w / 2, c.origin.y + c.size.h * 2 / 5);
  if (s_nav.state == ST_ARRIVED) {
#if defined(PBL_COLOR)
    static const GColor confetti[] = { GColorOrange, GColorFolly, GColorVividCerulean, GColorGreen, GColorPurple };
#endif
    for (int i = 0; i < 14; i++) {
      int x = c.origin.x + 6 + (i * 37 + wobble(i, 1) * 5) % (c.size.w - 12);
      int y = c.origin.y + 4 + (i * 23) % (c.size.h / 2);
      graphics_context_set_fill_color(ctx, PBL_IF_COLOR_ELSE(confetti[i % 5], INK));
      graphics_fill_rect(ctx, GRect(x, y, 4, i % 2 ? 4 : 2), 1, GCornersAll);
    }
  }
  draw_crumb(ctx, mid, s, mood, s_spin);
  int ty = mid.y + s * 3 / 5 + 8;
  const char *tk = big ? FONT_KEY_GOTHIC_28_BOLD : FONT_KEY_GOTHIC_24_BOLD;
  text(ctx, title, tk, GRect(c.origin.x, ty, c.size.w, 32), GTextAlignmentCenter, INK);
  text(ctx, sub, big ? FONT_KEY_GOTHIC_18 : FONT_KEY_GOTHIC_14, GRect(c.origin.x, ty + (big ? 30 : 26), c.size.w, 36),
       GTextAlignmentCenter, INK);
  if (s_nav.state == ST_LOCATING || s_nav.state == ST_ROUTING || s_nav.state == ST_REROUTE) {
    // crumbs trotting along underneath while we wait
    for (int i = 0; i < 3; i++) {
      GPoint p = GPoint(mid.x - 14 + i * 14, ty - 4);
      graphics_context_set_fill_color(ctx, i == s_spin % 3 ? CRUST : PBL_IF_COLOR_ELSE(GColorChromeYellow, GColorWhite));
      graphics_fill_circle(ctx, p, i == s_spin % 3 ? 4 : 3);
      graphics_context_set_stroke_color(ctx, INK);
      graphics_context_set_stroke_width(ctx, 1);
      graphics_draw_circle(ctx, p, i == s_spin % 3 ? 4 : 3);
    }
  }
}

/** The turn: how far, the arrow, the street, and the trip in a line at the bottom. */
static void draw_turn(GContext *ctx, GRect b) {
  GRect c = inset(b);
  bool big = big_screen(b);
  // How far to the turn: a big number and its unit, side by side
  char num[12], line[40], when[12];
  const char *unit;
  distance(s_nav.dist, num, sizeof(num), &unit);
  const char *nk = big ? FONT_KEY_BITHAM_42_BOLD : FONT_KEY_BITHAM_34_MEDIUM_NUMBERS;
  const char *uk = big ? FONT_KEY_GOTHIC_24_BOLD : FONT_KEY_GOTHIC_18_BOLD;
  int top = c.origin.y + PBL_IF_ROUND_ELSE(0, 0);
  int nw = text_w(num, nk), uw = text_w(unit, uk);
  int x = c.origin.x + (c.size.w - nw - uw - 4) / 2;
  int nh = big ? 46 : 38;
  text(ctx, num, nk, GRect(x, top - (big ? 8 : 6), nw + 4, nh + 6), GTextAlignmentLeft, INK);
  text(ctx, unit, uk, GRect(x + nw + 4, top + nh - (big ? 30 : 24), uw + 4, 28), GTextAlignmentLeft, INK);
  // Then: a small hint for the turn after this one, top right
  if (s_nav.then_arrow != A_NONE && !PBL_IF_ROUND_ELSE(true, false)) {
    GRect hint = GRect(c.origin.x + c.size.w - (big ? 22 : 18), top + 4, big ? 20 : 16, big ? 24 : 20);
    draw_mini_arrow(ctx, hint, s_nav.then_arrow);
    text(ctx, "then", FONT_KEY_GOTHIC_14, GRect(hint.origin.x - 8, hint.origin.y + hint.size.h - 2, 32, 16),
         GTextAlignmentCenter, INK);
  }
  // The street and the trip line take the bottom
  int foot_h = big ? 24 : 18, street_h = big ? 54 : 42;
  int bottom = c.origin.y + c.size.h;
  GRect arrow_box = GRect(c.origin.x + 8, top + nh + 2, c.size.w - 16, bottom - foot_h - street_h - (top + nh + 2));
  draw_arrow(ctx, arrow_box, s_nav.arrow, s_nav.exit);
  const char *street = s_nav.street[0] ? s_nav.street : (s_nav.arrow == A_ARRIVE ? s_nav.dest : "the road");
  text(ctx, street, big ? FONT_KEY_GOTHIC_24_BOLD : FONT_KEY_GOTHIC_18_BOLD,
       GRect(c.origin.x, bottom - foot_h - street_h, c.size.w, street_h), GTextAlignmentCenter, INK);
  // The trip: how far is left, and when you'll be there
  char left[16];
  distance_text(s_nav.left_m, left, sizeof(left));
  clock_text(time(NULL) + s_nav.left_s, when, sizeof(when));
  snprintf(line, sizeof(line), "%s · %s", left, when);
  graphics_context_set_fill_color(ctx, INK);
  graphics_fill_rect(ctx, GRect(c.origin.x + c.size.w / 6, bottom - foot_h, c.size.w * 2 / 3, foot_h - 2), foot_h / 2,
                     GCornersAll);
  text(ctx, line, big ? FONT_KEY_GOTHIC_18_BOLD : FONT_KEY_GOTHIC_14_BOLD,
       GRect(c.origin.x, bottom - foot_h - (big ? 2 : 1), c.size.w, foot_h), GTextAlignmentCenter, PAPER);
}

/** The trip: where you're going, how far, how long, when you'll arrive. */
static void draw_trip(GContext *ctx, GRect b) {
  GRect c = inset(b);
  bool big = big_screen(b);
  char num[12], when[12], dur[16], line[32];
  const char *unit;
  int y = c.origin.y;
  text(ctx, "Heading to", FONT_KEY_GOTHIC_14, GRect(c.origin.x, y, c.size.w, 16), GTextAlignmentCenter, INK);
  y += 14;
  text(ctx, s_nav.dest, big ? FONT_KEY_GOTHIC_24_BOLD : FONT_KEY_GOTHIC_18_BOLD, GRect(c.origin.x, y, c.size.w, big ? 30 : 24),
       GTextAlignmentCenter, INK);
  y += big ? 30 : 24;
  distance(s_nav.left_m, num, sizeof(num), &unit);
  const char *nk = big ? FONT_KEY_BITHAM_42_BOLD : FONT_KEY_BITHAM_34_MEDIUM_NUMBERS;
  const char *uk = big ? FONT_KEY_GOTHIC_24_BOLD : FONT_KEY_GOTHIC_18_BOLD;
  int nw = text_w(num, nk), uw = text_w(unit, uk), nh = big ? 46 : 38;
  int x = c.origin.x + (c.size.w - nw - uw - 4) / 2;
  text(ctx, num, nk, GRect(x, y - 6, nw + 4, nh + 6), GTextAlignmentLeft, INK);
  text(ctx, unit, uk, GRect(x + nw + 4, y + nh - (big ? 30 : 24), uw + 4, 28), GTextAlignmentLeft, INK);
  y += nh + 2;
  clock_text(time(NULL) + s_nav.left_s, when, sizeof(when));
  snprintf(line, sizeof(line), "Arrive %s", when);
  text(ctx, line, big ? FONT_KEY_GOTHIC_24_BOLD : FONT_KEY_GOTHIC_18_BOLD, GRect(c.origin.x, y, c.size.w, 28),
       GTextAlignmentCenter, INK);
  y += big ? 28 : 22;
  duration_text(s_nav.left_s, dur, sizeof(dur));
  snprintf(line, sizeof(line), "%s · %s", dur, mode_name());
  text(ctx, line, big ? FONT_KEY_GOTHIC_18 : FONT_KEY_GOTHIC_14, GRect(c.origin.x, y, c.size.w, 22), GTextAlignmentCenter, INK);
  // Crumb, strolling along a trail of crumbs at the bottom
  int s = big ? 34 : 26;
  int by = c.origin.y + c.size.h - s / 2 - 6;
  if (by - s / 2 - 6 < y + 18) return;   // no room on small round screens: Crumb sits this one out
  graphics_context_set_stroke_color(ctx, PBL_IF_COLOR_ELSE(GColorBrass, INK));
  for (int i = 0; i < 6; i++) {
    graphics_context_set_fill_color(ctx, CRUST);
    graphics_fill_circle(ctx, GPoint(c.origin.x + 10 + i * 12, by + s / 2 + 2 + (i % 2)), 2);
  }
  draw_crumb(ctx, GPoint(c.origin.x + c.size.w / 2 + s, by - 2), s, MOOD_HAPPY, 0);
}

static void nav_update(Layer *layer, GContext *ctx) {
  GRect b = layer_get_bounds(layer);
  paper(ctx, b);
  if (s_nav.state == ST_NAV) {
    if (s_card == 0) draw_turn(ctx, b);
    else draw_trip(ctx, b);
  } else {
    draw_status(ctx, b);
  }
}

static bool waiting(void) {
  return s_nav.state == ST_LOCATING || s_nav.state == ST_ROUTING || s_nav.state == ST_REROUTE;
}

static void spin_tick(void *data) {
  s_spin_timer = NULL;
  s_spin++;
  if (s_nav_layer) layer_mark_dirty(s_nav_layer);
  if (waiting() || s_nav.state == ST_ARRIVED) s_spin_timer = app_timer_register(waiting() ? 450 : 700, spin_tick, NULL);
}

static void redraw_nav(void) {
  if (s_nav_layer) layer_mark_dirty(s_nav_layer);
  if ((waiting() || s_nav.state == ST_ARRIVED) && !s_spin_timer) s_spin_timer = app_timer_register(450, spin_tick, NULL);
}

// ---------------------------------------------------------------------------------------------------------------
// Talking to the phone
// ---------------------------------------------------------------------------------------------------------------

static void send_cmd(int cmd, int key, int value) {
#ifdef BREADCRUMB_DEMO
  return;
#endif
  DictionaryIterator *it;
  if (app_message_outbox_begin(&it) != APP_MSG_OK) return;
  dict_write_uint8(it, MESSAGE_KEY_CMD, cmd);
  if (key >= 0) dict_write_int32(it, key, value);
  dict_write_uint8(it, MESSAGE_KEY_MODE, s_mode);
  app_message_outbox_send();
}

static void __attribute__((unused)) send_search(const char *q) {
#ifdef BREADCRUMB_DEMO
  return;
#endif
  DictionaryIterator *it;
  if (app_message_outbox_begin(&it) != APP_MSG_OK) return;
  dict_write_uint8(it, MESSAGE_KEY_CMD, CMD_SEARCH);
  dict_write_cstring(it, MESSAGE_KEY_QUERY, q);
  app_message_outbox_send();
}

static void save_places(void) {
  persist_write_int(KEY_COUNT, s_place_count);
  for (int i = 0; i < s_place_count; i++) persist_write_string(KEY_PLACE0 + i, s_places[i]);
}

static void load_places(void) {
  s_mode = persist_exists(KEY_MODE) ? persist_read_int(KEY_MODE) : MODE_WALK;
  s_metric = persist_exists(KEY_METRIC) && persist_read_int(KEY_METRIC);
  s_place_count = persist_exists(KEY_COUNT) ? persist_read_int(KEY_COUNT) : 0;
  if (s_place_count > MAX_PLACES) s_place_count = MAX_PLACES;
  for (int i = 0; i < s_place_count; i++) {
    persist_read_string(KEY_PLACE0 + i, s_places[i], NAME_LEN);
    s_place_dist[i] = -1;
  }
}

static void vibe(int kind) {
  static const uint32_t twice[] = { 120, 120, 120 };
  static const uint32_t party[] = { 80, 80, 80, 80, 300 };
  light_enable_interaction();
  switch (kind) {
    case 1: vibes_short_pulse(); break;
    case 2: vibes_enqueue_custom_pattern((VibePattern){ .durations = twice, .num_segments = 3 }); break;
    case 3: vibes_enqueue_custom_pattern((VibePattern){ .durations = party, .num_segments = 5 }); break;
    case 4: vibes_long_pulse(); break;
  }
}

static int32_t int_of(DictionaryIterator *it, uint32_t key, int32_t fallback) {
  Tuple *t = dict_find(it, key);
  if (!t) return fallback;
  if (t->type == TUPLE_CSTRING) return fallback;
  return t->length == 1 ? (t->type == TUPLE_INT ? t->value->int8 : t->value->uint8)
       : t->length == 2 ? (t->type == TUPLE_INT ? t->value->int16 : t->value->uint16) : t->value->int32;
}

static void copy_str(DictionaryIterator *it, uint32_t key, char *dst, int n) {
  Tuple *t = dict_find(it, key);
  if (t && t->type == TUPLE_CSTRING) snprintf(dst, n, "%s", t->value->cstring);
}

static void inbox(DictionaryIterator *it, void *context) {
#ifdef BREADCRUMB_DEMO
  return;
#endif
  bool menu = false, results = false, nav = false;
  if (dict_find(it, MESSAGE_KEY_METRIC)) { s_metric = int_of(it, MESSAGE_KEY_METRIC, 0); persist_write_int(KEY_METRIC, s_metric); nav = true; }
  if (dict_find(it, MESSAGE_KEY_MODE) && !dict_find(it, MESSAGE_KEY_STATE)) {
    s_mode = int_of(it, MESSAGE_KEY_MODE, s_mode); persist_write_int(KEY_MODE, s_mode); menu = true;
  }
  if (dict_find(it, MESSAGE_KEY_PLACE_COUNT)) {
    s_place_count = int_of(it, MESSAGE_KEY_PLACE_COUNT, 0);
    if (s_place_count > MAX_PLACES) s_place_count = MAX_PLACES;
    persist_write_int(KEY_COUNT, s_place_count);
    menu = true;
  }
  if (dict_find(it, MESSAGE_KEY_PLACE_INDEX)) {
    int i = int_of(it, MESSAGE_KEY_PLACE_INDEX, 0);
    if (i >= 0 && i < MAX_PLACES) {
      copy_str(it, MESSAGE_KEY_PLACE_NAME, s_places[i], NAME_LEN);
      s_place_dist[i] = int_of(it, MESSAGE_KEY_PLACE_DIST, -1);
      if (i == s_place_count - 1) save_places();
    }
    menu = true;
  }
  if (dict_find(it, MESSAGE_KEY_RESULT_COUNT)) {
    s_result_count = int_of(it, MESSAGE_KEY_RESULT_COUNT, 0);
    if (s_result_count > MAX_RESULTS) s_result_count = MAX_RESULTS;
    results = true;
  }
  if (dict_find(it, MESSAGE_KEY_RESULT_INDEX)) {
    int i = int_of(it, MESSAGE_KEY_RESULT_INDEX, 0);
    if (i >= 0 && i < MAX_RESULTS) {
      copy_str(it, MESSAGE_KEY_RESULT_NAME, s_results[i], NAME_LEN);
      s_result_dist[i] = int_of(it, MESSAGE_KEY_RESULT_DIST, -1);
    }
    results = true;
  }
  if (dict_find(it, MESSAGE_KEY_STATE)) {
    uint8_t before = s_nav.state;
    s_nav.state = int_of(it, MESSAGE_KEY_STATE, s_nav.state);
    s_nav.arrow = int_of(it, MESSAGE_KEY_ARROW, s_nav.arrow);
    s_nav.exit = int_of(it, MESSAGE_KEY_EXIT, 0);
    s_nav.then_arrow = int_of(it, MESSAGE_KEY_THEN_ARROW, A_NONE);
    s_nav.dist = int_of(it, MESSAGE_KEY_DIST, s_nav.dist);
    s_nav.left_m = int_of(it, MESSAGE_KEY_LEFT_M, s_nav.left_m);
    s_nav.left_s = int_of(it, MESSAGE_KEY_LEFT_S, s_nav.left_s);
    if (dict_find(it, MESSAGE_KEY_STREET)) copy_str(it, MESSAGE_KEY_STREET, s_nav.street, sizeof(s_nav.street));
    copy_str(it, MESSAGE_KEY_DEST, s_nav.dest, sizeof(s_nav.dest));
    copy_str(it, MESSAGE_KEY_ERR, s_nav.err, sizeof(s_nav.err));
    if (s_nav.state == ST_ARRIVED && before != ST_ARRIVED) vibe(3);
    nav = true;
  }
  if (dict_find(it, MESSAGE_KEY_VIBE)) vibe(int_of(it, MESSAGE_KEY_VIBE, 0));
  if (menu && s_menu) menu_layer_reload_data(s_menu);
  if (results && s_results_menu) menu_layer_reload_data(s_results_menu);
  if (nav) redraw_nav();
}

// ---------------------------------------------------------------------------------------------------------------
// Navigation window: buttons
// ---------------------------------------------------------------------------------------------------------------

static void nav_up(ClickRecognizerRef r, void *ctx) { if (s_nav.state == ST_NAV) { s_card ^= 1; redraw_nav(); } }
static void nav_select(ClickRecognizerRef r, void *ctx) {
  if (s_nav.state == ST_ERROR) { s_nav.state = ST_LOCATING; redraw_nav(); send_cmd(CMD_RETRY, -1, 0); }
  else if (s_nav.state == ST_ARRIVED) window_stack_pop(true);
  else if (s_nav.state == ST_NAV) { s_card ^= 1; redraw_nav(); }
}
static void nav_back(ClickRecognizerRef r, void *ctx) {
  send_cmd(CMD_STOP, -1, 0);
  window_stack_pop(true);
}
static void nav_clicks(void *ctx) {
  window_single_click_subscribe(BUTTON_ID_UP, nav_up);
  window_single_click_subscribe(BUTTON_ID_DOWN, nav_up);
  window_single_click_subscribe(BUTTON_ID_SELECT, nav_select);
  window_single_click_subscribe(BUTTON_ID_BACK, nav_back);
}

static void nav_load(Window *w) {
  Layer *root = window_get_root_layer(w);
  s_nav_layer = layer_create(layer_get_bounds(root));
  layer_set_update_proc(s_nav_layer, nav_update);
  layer_add_child(root, s_nav_layer);
}
static void nav_unload(Window *w) {
  layer_destroy(s_nav_layer);
  s_nav_layer = NULL;
  if (s_spin_timer) { app_timer_cancel(s_spin_timer); s_spin_timer = NULL; }
}

static void tick(struct tm *t, TimeUnits u) { if (s_nav_layer && s_nav.state == ST_NAV) layer_mark_dirty(s_nav_layer); }

/** Start a trip: the phone takes it from here. */
static void open_nav(const char *dest) {
  memset(&s_nav, 0, sizeof(s_nav));
  s_nav.state = ST_LOCATING;
  s_nav.then_arrow = A_NONE;
  snprintf(s_nav.dest, sizeof(s_nav.dest), "%s", dest);
  s_card = 0;
  window_stack_push(s_nav_win, true);
  redraw_nav();
}

// ---------------------------------------------------------------------------------------------------------------
// Where to? (the first screen) and search results
// ---------------------------------------------------------------------------------------------------------------

static bool has_mic(void) { return PBL_IF_MICROPHONE_ELSE(true, false); }

// Rows: [Speak a place] [places…] [Travel by]
static int row_speak(void) { return has_mic() ? 0 : -1; }
static int first_place(void) { return has_mic() ? 1 : 0; }
static int row_mode(void) { return first_place() + (s_place_count ? s_place_count : 1); }

static uint16_t home_rows(MenuLayer *m, uint16_t section, void *ctx) { return row_mode() + 1; }

static int16_t home_header_h(MenuLayer *m, uint16_t section, void *ctx) {
  return PBL_IF_ROUND_ELSE(64, big_screen(layer_get_bounds(menu_layer_get_layer(m))) ? 74 : 58);
}

static int16_t row_h(MenuLayer *m, MenuIndex *i, void *ctx) {
  return PBL_IF_ROUND_ELSE(menu_layer_is_index_selected(m, i) ? 56 : 36, big_screen(layer_get_bounds(menu_layer_get_layer(m))) ? 52 : 44);
}

static void home_header(GContext *ctx, const Layer *cell, uint16_t section, void *data) {
  GRect b = layer_get_bounds(cell);
  graphics_context_set_fill_color(ctx, PAPER);
  graphics_fill_rect(ctx, b, 0, GCornerNone);
  bool big = big_screen(b);
  int s = big ? 40 : 32;
#if defined(PBL_ROUND)
  draw_crumb(ctx, GPoint(b.size.w / 2, s / 2 + 6), s - 8, MOOD_HAPPY, 0);
  text(ctx, "Where to?", FONT_KEY_GOTHIC_18_BOLD, GRect(0, b.size.h - 24, b.size.w, 22), GTextAlignmentCenter, INK);
#else
  draw_crumb(ctx, GPoint(4 + s / 2 + 4, b.size.h / 2 + 1), s, MOOD_HAPPY, 0);
  text(ctx, "Breadcrumb", FONT_KEY_GOTHIC_14, GRect(s + 14, b.size.h / 2 - (big ? 22 : 19), b.size.w - s - 16, 18), GTextAlignmentLeft, INK);
  text(ctx, "Where to?", big ? FONT_KEY_GOTHIC_28_BOLD : FONT_KEY_GOTHIC_24_BOLD, GRect(s + 14, b.size.h / 2 - (big ? 10 : 9), b.size.w - s - 16, 32),
       GTextAlignmentLeft, INK);
  graphics_context_set_stroke_color(ctx, INK);
  graphics_context_set_stroke_width(ctx, 2);
  graphics_draw_line(ctx, GPoint(4, b.size.h - 2), GPoint(b.size.w - 4, b.size.h - 2));
#endif
}

/** A row: a little drawing on the left, a title, and a smaller line under it. */
static void row(GContext *ctx, const Layer *cell, int icon, const char *title, const char *sub) {
  GRect b = layer_get_bounds(cell);
  bool big = big_screen(b);
  bool hl = menu_cell_layer_is_highlighted(cell);
  GColor fg = hl ? PBL_IF_COLOR_ELSE(INK, GColorWhite) : INK;
  int ix = PBL_IF_ROUND_ELSE(0, 22);
  GPoint ic = GPoint(13, b.size.h / 2);
#if !defined(PBL_ROUND)
  graphics_context_set_fill_color(ctx, fg);
  graphics_context_set_stroke_color(ctx, fg);
  graphics_context_set_stroke_width(ctx, 2);
  switch (icon) {
    case 0:                                        // a microphone
      graphics_fill_rect(ctx, GRect(ic.x - 3, ic.y - 8, 7, 11), 3, GCornersAll);
      graphics_draw_line(ctx, GPoint(ic.x - 6, ic.y), GPoint(ic.x - 5, ic.y + 4));
      graphics_draw_line(ctx, GPoint(ic.x + 6, ic.y), GPoint(ic.x + 5, ic.y + 4));
      graphics_draw_line(ctx, GPoint(ic.x - 5, ic.y + 4), GPoint(ic.x + 5, ic.y + 4));
      graphics_draw_line(ctx, GPoint(ic.x, ic.y + 4), GPoint(ic.x, ic.y + 8));
      break;
    case 1:                                        // a pin
      graphics_fill_circle(ctx, GPoint(ic.x, ic.y - 3), 5);
      triangle(ctx, GPoint(ic.x - 4, ic.y), GPoint(ic.x + 4, ic.y), GPoint(ic.x, ic.y + 8), fg);
      graphics_context_set_fill_color(ctx, hl ? ACCENT : PAPER);
      graphics_fill_circle(ctx, GPoint(ic.x, ic.y - 3), 2);
      break;
    case 2:                                        // a little trail of crumbs
      for (int i = 0; i < 3; i++) graphics_fill_circle(ctx, GPoint(ic.x - 6 + i * 6, ic.y + 4 - i * 4), 2);
      break;
  }
#else
  (void)ic; (void)ix;
#endif
#if defined(PBL_ROUND)
  if (!hl) sub = NULL;                             // round screens: the small line only on the row in focus
#endif
  if (sub && sub[0]) {
    text(ctx, title, big ? FONT_KEY_GOTHIC_24_BOLD : FONT_KEY_GOTHIC_18_BOLD,
         GRect(ix + 4, b.size.h / 2 - (big ? 22 : 18), b.size.w - ix - 8, big ? 28 : 22),
         PBL_IF_ROUND_ELSE(GTextAlignmentCenter, GTextAlignmentLeft), fg);
    text(ctx, sub, big ? FONT_KEY_GOTHIC_18 : FONT_KEY_GOTHIC_14,
         GRect(ix + 4, b.size.h / 2 + (big ? 2 : 1), b.size.w - ix - 8, big ? 22 : 18),
         PBL_IF_ROUND_ELSE(GTextAlignmentCenter, GTextAlignmentLeft), fg);
  } else {
    text(ctx, title, big ? FONT_KEY_GOTHIC_24_BOLD : FONT_KEY_GOTHIC_18_BOLD,
         GRect(ix + 4, b.size.h / 2 - (big ? 16 : 13), b.size.w - ix - 8, big ? 28 : 22),
         PBL_IF_ROUND_ELSE(GTextAlignmentCenter, GTextAlignmentLeft), fg);
  }
}

static void home_row(GContext *ctx, const Layer *cell, MenuIndex *i, void *data) {
  int r = i->row;
  char sub[24];
  if (r == row_speak()) { row(ctx, cell, 0, "Speak a place", "Say where you're going"); return; }
  if (r == row_mode()) {
    snprintf(sub, sizeof(sub), "%s · tap to change", mode_name());
    row(ctx, cell, 2, "Travel by", sub);
    return;
  }
  int p = r - first_place();
  if (!s_place_count) { row(ctx, cell, 1, "No places yet", "Add them in the Pebble app"); return; }
  sub[0] = '\0';
  if (s_place_dist[p] >= 0) { distance_text(s_place_dist[p], sub, sizeof(sub)); strncat(sub, " away", sizeof(sub) - strlen(sub) - 1); }
  row(ctx, cell, 1, s_places[p], sub);
}

#if defined(PBL_MICROPHONE)
static void dictated(DictationSession *session, DictationSessionStatus status, char *transcription, void *ctx) {
  if (status != DictationSessionStatusSuccess) return;
  snprintf(s_query, sizeof(s_query), "%s", transcription);
  s_result_count = -1;
  send_search(s_query);
  window_stack_push(s_results_win, true);
}
#endif

static void home_select(MenuLayer *m, MenuIndex *i, void *data) {
  int r = i->row;
  if (r == row_speak()) {
#if defined(PBL_MICROPHONE)
    if (!s_dictation) s_dictation = dictation_session_create(sizeof(s_query), dictated, NULL);
    if (s_dictation) dictation_session_start(s_dictation);
#endif
    return;
  }
  if (r == row_mode()) {
    s_mode = (s_mode + 1) % 3;
    persist_write_int(KEY_MODE, s_mode);
    send_cmd(CMD_MODE, -1, 0);
    menu_layer_reload_data(m);
    return;
  }
  int p = r - first_place();
  if (!s_place_count || p < 0 || p >= s_place_count) return;
  open_nav(s_places[p]);
  send_cmd(CMD_GO_PLACE, MESSAGE_KEY_PLACE_INDEX, p);
}

static void style(MenuLayer *m) {
  menu_layer_set_normal_colors(m, PAPER, INK);
  menu_layer_set_highlight_colors(m, PBL_IF_COLOR_ELSE(ACCENT, INK), PBL_IF_COLOR_ELSE(INK, GColorWhite));
}

static void home_load(Window *w) {
  Layer *root = window_get_root_layer(w);
  s_menu = menu_layer_create(layer_get_bounds(root));
  menu_layer_set_callbacks(s_menu, NULL, (MenuLayerCallbacks){
    .get_num_rows = home_rows,
    .get_header_height = home_header_h,
    .draw_header = home_header,
    .get_cell_height = row_h,
    .draw_row = home_row,
    .select_click = home_select,
  });
  style(s_menu);
  menu_layer_set_click_config_onto_window(s_menu, w);
  layer_add_child(root, menu_layer_get_layer(s_menu));
}
static void home_unload(Window *w) { menu_layer_destroy(s_menu); s_menu = NULL; }

static uint16_t result_rows(MenuLayer *m, uint16_t s, void *ctx) { return s_result_count > 0 ? s_result_count : 1; }

static void result_row(GContext *ctx, const Layer *cell, MenuIndex *i, void *data) {
  char sub[24];
  if (s_result_count < 0) { row(ctx, cell, 2, "Looking…", s_query); return; }
  if (s_result_count == 0) { row(ctx, cell, 1, "Nothing found", s_query); return; }
  sub[0] = '\0';
  if (s_result_dist[i->row] >= 0) { distance_text(s_result_dist[i->row], sub, sizeof(sub)); strncat(sub, " away", sizeof(sub) - strlen(sub) - 1); }
  row(ctx, cell, 1, s_results[i->row], sub);
}

static void result_select(MenuLayer *m, MenuIndex *i, void *data) {
  if (s_result_count <= 0) return;
  open_nav(s_results[i->row]);
  send_cmd(CMD_GO_RESULT, MESSAGE_KEY_RESULT_INDEX, i->row);
}

static void results_load(Window *w) {
  Layer *root = window_get_root_layer(w);
  s_results_menu = menu_layer_create(layer_get_bounds(root));
  menu_layer_set_callbacks(s_results_menu, NULL, (MenuLayerCallbacks){
    .get_num_rows = result_rows,
    .get_cell_height = row_h,
    .draw_row = result_row,
    .select_click = result_select,
  });
  style(s_results_menu);
  menu_layer_set_click_config_onto_window(s_results_menu, w);
  layer_add_child(root, menu_layer_get_layer(s_results_menu));
}
static void results_unload(Window *w) { menu_layer_destroy(s_results_menu); s_results_menu = NULL; }

// ---------------------------------------------------------------------------------------------------------------
// Demo (store screenshots): a made-up walk, one screen every 8 s
// ---------------------------------------------------------------------------------------------------------------

#ifdef BREADCRUMB_DEMO
static int s_demo;
static void demo_nav(uint8_t state, uint8_t arrow, uint8_t exit_no, int32_t dist, const char *street, uint8_t then) {
  s_nav.state = state; s_nav.arrow = arrow; s_nav.exit = exit_no; s_nav.dist = dist; s_nav.then_arrow = then;
  snprintf(s_nav.street, sizeof(s_nav.street), "%s", street);
}
static void demo_tick(void *data) {
  s_demo++;
  switch (s_demo) {
    case 1:
      open_nav("Coffee on Main");
      demo_nav(ST_NAV, A_RIGHT, 0, 90, "onto Main Street", A_SLIGHT_L);
      s_nav.left_m = 1950; s_nav.left_s = 1380;
      break;
    case 2: demo_nav(ST_NAV, A_ROUND_L, 2, 420, "2nd exit, Park Avenue", A_STRAIGHT); break;
    case 3: s_card = 1; break;
    case 4: s_card = 0; demo_nav(ST_NAV, A_SLIGHT_L, 0, 1290, "onto River Trail", A_NONE); s_nav.left_m = 1290; s_nav.left_s = 960; break;
    case 5: demo_nav(ST_REROUTE, A_SLIGHT_L, 0, 0, "", A_NONE); break;
    case 6: demo_nav(ST_ARRIVED, A_ARRIVE, 0, 0, "", A_NONE); break;
  }
  redraw_nav();
  if (s_demo < 6) app_timer_register(8000, demo_tick, NULL);
}
#endif

// ---------------------------------------------------------------------------------------------------------------
// App
// ---------------------------------------------------------------------------------------------------------------

static void init(void) {
  load_places();
#ifdef BREADCRUMB_DEMO
  static const char *demo_places[] = { "Home", "Coffee on Main", "Riverside Park", "Work" };
  static const int32_t demo_dist[] = { 2400, 650, 3100, 12800 };
  s_place_count = 4;
  s_metric = false;
  s_mode = MODE_WALK;
  for (int i = 0; i < 4; i++) { snprintf(s_places[i], NAME_LEN, "%s", demo_places[i]); s_place_dist[i] = demo_dist[i]; }
#endif
  s_home = window_create();
  window_set_window_handlers(s_home, (WindowHandlers){ .load = home_load, .unload = home_unload });
  s_results_win = window_create();
  window_set_window_handlers(s_results_win, (WindowHandlers){ .load = results_load, .unload = results_unload });
  s_nav_win = window_create();
  window_set_click_config_provider(s_nav_win, nav_clicks);
  window_set_window_handlers(s_nav_win, (WindowHandlers){ .load = nav_load, .unload = nav_unload });
  window_stack_push(s_home, true);
  app_message_register_inbox_received(inbox);
  app_message_open(512, 128);
  tick_timer_service_subscribe(MINUTE_UNIT, tick);
#ifdef BREADCRUMB_DEMO
  app_timer_register(8000, demo_tick, NULL);
#else
  send_cmd(CMD_HELLO, -1, 0);
#endif
}

static void deinit(void) {
  send_cmd(CMD_STOP, -1, 0);
#if defined(PBL_MICROPHONE)
  if (s_dictation) dictation_session_destroy(s_dictation);
#endif
  window_destroy(s_nav_win);
  window_destroy(s_results_win);
  window_destroy(s_home);
}

int main(void) {
  init();
  app_event_loop();
  deinit();
}
