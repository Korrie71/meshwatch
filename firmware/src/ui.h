// The user interface: screens, navigation and motion.
//
// Everything is drawn with gfx.h into one framebuffer. All motion is driven by
// elapsed time, never by frame count, so it looks the same at any frame rate.
// Included once by main.cpp and by the PC simulator in firmware/sim.
//
//   A (front)  select            B (side)  next            hold B  back
#pragma once
#include <time.h>
#include "model.h"
#include "gfx.h"
#include "font_data.h"

// Implemented next to the hardware code.
static void applyStealth();
static int convoyUnits();

// ------------------------------------------------------------------- theme
#define RGB565(r, g, b) (uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3))
static uint16_t
  C_BG    = RGB565(8, 24, 28),     C_SURF  = RGB565(18, 42, 47),   C_SEL  = RGB565(32, 64, 68),
  C_TEXT  = RGB565(248, 240, 222), C_DIM   = RGB565(164, 178, 168), C_FAINT = RGB565(88, 120, 120),
  C_BRAND = RGB565(61, 220, 151),  C_BAD   = RGB565(255, 92, 97),  C_AMBER = RGB565(255, 190, 70),
  C_INK   = RGB565(4, 18, 21);

// Swappable colour themes. bad/amber stay alert-coloured in every one so the
// detector reads the same; only the surfaces and the accent change character.
struct Palette { uint16_t bg, surf, sel, text, dim, faint, brand, bad, amber, ink; const char* name; };
static const Palette THEMES[] = {
  {RGB565(8,24,28),  RGB565(18,42,47),  RGB565(32,64,68),  RGB565(248,240,222), RGB565(164,178,168), RGB565(88,120,120),  RGB565(61,220,151),  RGB565(255,92,97),  RGB565(255,190,70),  RGB565(4,18,21),  "Mint"},
  {RGB565(22,17,14), RGB565(44,34,28),  RGB565(70,54,44),  RGB565(250,238,222), RGB565(192,172,150), RGB565(124,102,84),  RGB565(255,150,58),  RGB565(255,96,92),  RGB565(255,214,120), RGB565(24,16,10), "Ember"},
  {RGB565(9,16,30),  RGB565(22,34,54),  RGB565(38,56,84),  RGB565(234,242,255), RGB565(150,170,202), RGB565(82,106,142),  RGB565(78,190,255),  RGB565(255,98,122), RGB565(255,200,92),  RGB565(5,10,22),  "Ice"},
  {RGB565(18,13,30), RGB565(38,28,56),  RGB565(60,46,86),  RGB565(244,236,255), RGB565(180,164,204), RGB565(116,98,146),  RGB565(201,122,255), RGB565(255,92,134), RGB565(255,198,98),  RGB565(13,8,24),  "Violet"},
  {RGB565(5,13,8),   RGB565(13,30,18),  RGB565(24,50,32),  RGB565(212,255,222), RGB565(132,194,152), RGB565(72,124,88),   RGB565(96,240,146),  RGB565(255,120,110),RGB565(232,228,120), RGB565(3,11,6),   "Phosphor"},
};
#define THEME_COUNT ((int)(sizeof(THEMES) / sizeof(THEMES[0])))
static uint8_t theme = 0;
static void applyTheme(uint8_t t) {
  theme = t % THEME_COUNT;
  const Palette& p = THEMES[theme];
  C_BG = p.bg; C_SURF = p.surf; C_SEL = p.sel; C_TEXT = p.text; C_DIM = p.dim;
  C_FAINT = p.faint; C_BRAND = p.brand; C_BAD = p.bad; C_AMBER = p.amber; C_INK = p.ink;
}

static const char* const CAT_NAME[CAT_COUNT] = {
  "Flock", "Raven", "Axon", "Tracker", "Glasses", "Deauth", "Beacon", "Mesh",
  "Rogue AP", "Attack", "Skimmer", "Camera", "Drone", "Canary"
};
static const char* const SCAN_NAME[CAT_COUNT] = {
  "Flock cameras", "Raven gunshot sensors", "Axon body cams, Tasers", "Trackers (AirTag, Tile...)",
  "Smart glasses", "WiFi deauth attacks", "Beacons (iBeacon...)", "Mesh radios nearby",
  "Rogue access points", "Attack tools (Flipper...)", "Card skimmers (HC-05...)",
  "WiFi cameras (Ring, Wyze...)", "Drones (Remote ID)", "Canary SSID (your bait)",
};

// Preset messages, sent with one press.
static const char* const CANNED[] = {
  "Type a message", "OK", "Yes", "No", "On my way", "Where are you?", "Call me",
  "Need help", "All safe", "Camera spotted here",
};
static const int CANNED_COUNT = sizeof(CANNED) / sizeof(CANNED[0]);

#define HOLD_MS   450
#define HEAD_H    21
#define ROW_H     23
#define HINT_MS   2800

// ------------------------------------------------------------------- state
enum Screen : uint8_t { SCR_DETECT, SCR_MENU, SCR_MESH, SCR_THREAD, SCR_COMPOSE, SCR_TYPE, SCR_SETTINGS,
                        SCR_GROUP, SCR_PICK, SCR_FILTER, SCR_FIND, SCR_TRACK, SCR_BASELINE, SCR_RADAR,
                        SCR_SUMMARY, SCR_AUDIT, SCR_AUDIT1, SCR_AIRSPACE, SCR_GAMES, SCR_DASH, SCR_SNAKE, SCR_BREAKOUT, SCR_DODGE, SCR_PONG };

struct Input {
  bool a, b, aHold, bHold;          // events: click, or held long enough
  uint32_t aMs, bMs;                // how long each button has been down, 0 = up
};

struct Nav { Screen scr; int sel; int32_t key; };
static Nav navStack[10];
static int navDepth = 0;

static Screen screen = SCR_DETECT;
static int sel = 0;                 // cursor in the current list
static int32_t selKey = -1;         // identity of the selected row, so it survives reordering
static int curConv = -1, curGroup = 0;
static float threadTarget = 0;      // chat scroll in pixels
static bool threadTop = false;

// Text entry. \x01 = accept, \x02 = cancel.
static const char CHARS_TEXT[] = "\x01\x02 abcdefghijklmnopqrstuvwxyz0123456789.,?!'-:/@";
static const char CHARS_PIN[]  = "0123456789\x01\x02";
static char typed[MESH_TEXT_MAX + 1];
static int typedLen = 0, charIdx = 0;
enum { TYPE_MSG, TYPE_RADIO_PIN, TYPE_LOCK_PIN, TYPE_DURESS_PIN, TYPE_UNLOCK };
static uint8_t typePurpose = TYPE_MSG;
static bool typingPin = false;

// Device lock: an optional unlock code. A separate duress code unlocks too but
// first wipes the radio pairing and baseline. Off by default; a USB "lockoff"
// command clears it, so the device can never be locked for good.
static bool lockOn = false;
static uint32_t lockPin = 0, duressPin = 0;
static bool locked = false;

// ------------------------------------------------------------------ motion
static uint32_t uiNow = 0;
static float uiDt = 0;              // seconds since the previous frame
static bool uiMoving = false;       // something is in motion: draw at full rate
static bool uiAmbient = false;      // gentle idle motion: a lower rate is enough
static uint32_t enteredAt = 0;      // when the current screen was opened
static bool snap = true;            // first frame of a screen: place, do not glide

static uint16_t* prevFb = nullptr;  // the outgoing screen during a transition
static uint32_t transAt = 0;
static int transDir = 0;            // +1 deeper, -1 back, 0 none
#define TRANS_MS 240

// Exponential approach: rate is roughly 1/time-constant in 1/s.
static float glide(float v, float target, float rate = 18, float eps = 0.3f) {
  if (snap) return target;
  v += (target - v) * (1 - expf(-uiDt * rate));
  if (fabsf(target - v) < eps) return target;
  uiMoving = true;
  return v;
}
static float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
static float easeOut(float t) { t = 1 - clamp01(t); return 1 - t * t * t; }
static float wave(uint32_t period) { return 0.5f + 0.5f * sinf((uiNow % period) * 6.28318f / period); }
static float signal01(float rssi) { return clamp01((rssi + 95) / 60.0f); }

static void beginTransition(int dir) {
  if (prevFb && g::fb) { memcpy(prevFb, g::fb, g::W * g::H * 2); transDir = dir; transAt = millis(); }
  enteredAt = millis();
  snap = true;
}

static void enter(Screen s, int row, int32_t key) {
  screen = s; sel = row; selKey = key; threadTarget = 0;
}
// Open a screen on top of this one; back() returns here, cursor included.
static void openScreen(Screen s) {
  if (navDepth == 10) { memmove(navStack + 1, navStack + 2, sizeof(Nav) * 8); navDepth--; }
  navStack[navDepth++] = {screen, sel, selKey};
  beginTransition(1);
  enter(s, 0, -1);
}
static void back() {
  if (!navDepth) return;
  Nav n = navStack[--navDepth];
  beginTransition(-1);
  enter(n.scr, n.sel, n.key);
}
static void backTo(Screen s) {
  while (navDepth > 1 && navStack[navDepth - 1].scr != s) navDepth--;
  back();
}
static void goHome() {
  navDepth = 0;
  beginTransition(-1);
  enter(SCR_DETECT, 0, -1);
}

// Toast: a short confirmation of what a press just did.
static char toastText[40] = "";
static uint32_t toastAt = 0;
static void toast(const char* s) { strlcpy(toastText, s, sizeof(toastText)); toastAt = millis(); }

// ----------------------------------------------------------------- threads
// The look of MeshWatch: everything hangs on threads. Lists are beads on a
// string, detections are strands that lead to you, and strings twang when
// something moves.
static uint32_t pluckAt = 0;
static void pluck() { pluckAt = millis(); }
// Sideways swing of a string, d pixels from where it was plucked.
static float twang(float d, float size = 5) {
  float t = (uiNow - pluckAt) / 1000.0f;
  if (t > 0.6f) return 0;
  uiMoving = true;
  return size * expf(-t * 7) * sinf(t * 42) * expf(-d * d / 1400);
}
struct Pt { float x, y; };
static Pt along(Pt a, Pt b, float sag, float t) {
  return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t + sag * 4 * t * (1 - t)};
}
static void strand(Pt a, Pt b, float sag, float w, uint16_t c, int al = 255, float upTo = 1) {
  Pt p = a;
  for (int i = 1; i <= 10; i++) {
    Pt q = along(a, b, sag, upTo * i / 10);
    g::line(p.x, p.y, q.x, q.y, w, c, al);
    p = q;
  }
}

// ----------------------------------------------------------------- widgets
struct ClipTo {                     // clip to a box inside the current clip, restore on exit
  int a, b, c, d;
  ClipTo(int x, int y, int w, int h) : a(g::cx0), b(g::cy0), c(g::cx1), d(g::cy1) {
    g::cx0 = max(a, x); g::cy0 = max(b, y); g::cx1 = min(c, x + w); g::cy1 = min(d, y + h);
    if (g::cx1 < g::cx0) g::cx1 = g::cx0;
    if (g::cy1 < g::cy0) g::cy1 = g::cy0;
  }
  ~ClipTo() { g::cx0 = a; g::cy0 = b; g::cx1 = c; g::cy1 = d; }
};

// Text limited to maxW: too long fades out at the edge, or scrolls when run is set.
static void label(const g::Font& f, int x, int y, int maxW, const char* s, uint16_t c, uint16_t bg,
                  int a = 255, uint32_t runSince = 0) {
  int w = g::textW(f, s);
  ClipTo cl(x, y - 4, maxW, f.cap + 9);
  if (w <= maxW) { g::text(f, x, y, s, c, a); return; }
  int off = 0;
  if (runSince) {
    uint32_t t = uiNow - runSince;
    int loop = w + 28;
    if (t > 900) { off = (int)((t - 900) * 0.035f) % loop; uiAmbient = true; }
    g::text(f, x - off + loop, y, s, c, a);
  }
  g::text(f, x - off, y, s, c, a);
  for (int i = 0; i < 12; i++) g::fill(x + maxW - 12 + i, y - 4, 1, f.cap + 9, bg, (i + 1) * 255 / 12);
  if (off) for (int i = 0; i < 6; i++) g::fill(x + i, y - 4, 1, f.cap + 9, bg, (6 - i) * 255 / 7);
}

static void bars(int x, int y, float rssi, uint16_t c, int a = 255) {   // 15x11 signal meter
  float s = signal01(rssi) * 4;
  for (int i = 0; i < 4; i++) {
    int h = 3 + i * 8 / 3;
    g::rrect(x + i * 4, y + 11 - h, 3, h, 1, C_FAINT, a * 110 / 255);
    g::rrect(x + i * 4, y + 11 - h, 3, h, 1, c, (int)(clamp01(s - i + 0.25f) * a));
  }
}

static void toggle(int x, int y, float on, uint16_t) {                  // a bead on a short string
  g::line(x + 2, y + 7, x + 25, y + 7, 1.6f, C_FAINT);
  if (on > 0) g::line(x + 2, y + 7, x + 2 + on * 19, y + 7, 2.6f, C_BRAND, (int)(on * 255));
  float bx = x + 6 + on * 15;
  g::disc(bx, y + 7, 5.5f, on > 0.5f ? C_BRAND : C_FAINT);
  g::disc(bx, y + 7, 3.4f * (1 - on), C_BG);
}

static void spinner(float x, float y, float r, uint16_t c) {
  for (int i = 0; i < 8; i++) {
    float an = i * 0.7854f;
    int age = (int)((uiNow / 90 + 8 - i) % 8);
    g::disc(x + cosf(an) * r, y + sinf(an) * r, 1.4f, c, 255 - age * 28);
  }
  uiAmbient = true;
}

// Number of characters of s that fit on one line, breaking at spaces.
static int wrapAt(const g::Font& f, const char* s, int maxW) {
  int w = 0, lastSpace = -1, i = 0;
  for (; s[i]; i++) {
    if (s[i] == ' ') lastSpace = i;
    w += g::glyph(f, s[i])->adv;
    if ((w >> 4) > maxW) return lastSpace > 0 ? lastSpace + 1 : (i ? i : 1);
  }
  return i;
}
static int paragraph(const g::Font& f, int x, int y, int maxW, int lh, const char* s, uint16_t c, int maxLines = 99) {
  char ln[64];
  while (*s && maxLines-- > 0) {
    int n = min(wrapAt(f, s, maxW), (int)sizeof(ln) - 4);
    memcpy(ln, s, n); ln[n] = '\0';
    if (!maxLines && s[n]) {                          // more to come, but no room
      int k = n;
      do { while (k && ln[k - 1] == ' ') k--; strcpy(ln + k, "..."); } while (g::textW(f, ln) > maxW && k-- > 0);
    }
    g::text(f, x, y, ln, c);
    y += lh; s += n;
  }
  return y;
}

// ------------------------------------------------------------ header, hints
static int batLevel = 100;          // cached: reading it is a slow I2C transfer
static bool batCharging = false;

static void header(const char* title, bool live = false) {
  int x = 232;
  // battery
  uint16_t bc = batCharging || batLevel > 50 ? C_BRAND : batLevel > 20 ? C_AMBER : C_BAD;
  g::rrect(x - 20, 5, 20, 11, 3, C_FAINT);
  g::rrect(x - 19, 6, 18, 9, 2, C_BG);
  g::fill(x, 8, 2, 5, C_FAINT);
  g::rrect(x - 18, 7, fmaxf(2, 16 * batLevel / 100.0f), 7, 1.5f, bc, batCharging ? 130 + (int)(wave(1800) * 125) : 255);
  if (batCharging) uiAmbient = true;
  x -= 27;
  // clock, from the radio
  uint32_t e = mesh::epoch();
  if (e) {
    time_t t = e; struct tm tm; char buf[8];
    localtime_r(&t, &tm);
    snprintf(buf, sizeof(buf), "%02d:%02d", tm.tm_hour, tm.tm_min);
    x -= g::textR(F_SMALL, x, 7, buf, C_DIM) + 7;
  }
  // mesh link: three connected nodes
  mesh::State ms = mesh::state();
  bool busy = ms == mesh::CONNECTING || ms == mesh::SYNCING;
  uint16_t mc = ms == mesh::READY ? C_BRAND : ms == mesh::PAIR_FAILED ? C_BAD : busy ? C_AMBER : C_FAINT;
  int ma = busy ? 90 + (int)(wave(900) * 165) : 255;
  if (busy) uiAmbient = true;
  g::line(x - 11, 13, x - 6, 7, 1.2f, mc, ma);
  g::line(x - 6, 7, x - 1, 13, 1.2f, mc, ma);
  g::disc(x - 11, 13.5f, 2.1f, mc, ma); g::disc(x - 6, 7, 2.1f, mc, ma); g::disc(x - 1, 13.5f, 2.1f, mc, ma);
  x -= 19;
  int unread = mesh::unreadTotal();
  if (unread) {
    char buf[8]; snprintf(buf, sizeof(buf), "%d", unread);
    int w = max(13, g::textW(F_SMALL, buf) + 8);
    g::rrect(x - w, 4, w, 13, 6.5f, C_BAD);
    g::textC(F_SMALL, x - w / 2, 7, buf, C_INK);
    x -= w + 6;
  }
  if (muted) {                      // speaker, struck through
    g::rrect(x - 11, 8, 4, 5, 1, C_DIM);
    g::line(x - 7, 10.5f, x - 4, 7, 2, C_DIM); g::line(x - 7, 10.5f, x - 4, 14, 2, C_DIM);
    g::line(x - 12, 15, x - 1, 6, 1.4f, C_BAD);
    x -= 18;
  }
  int tx = 10;
  if (live) {                       // breathing dot while scanning
    g::disc(13, 10.5f, 3, stealthOn ? C_FAINT : C_BRAND, stealthOn ? 255 : 90 + (int)(wave(2400) * 165));
    if (!stealthOn) uiAmbient = true;
    tx = 22;
  }
  label(F_HEAD, tx, 5, x - tx - 4, title, C_TEXT, C_BG);
}

// What the buttons do here. Shown when a screen opens, then it gets out of the way.
struct Hints { const char *a, *b, *aHold, *bHold; };
static Hints hints = {};
static float hintP = 0;

static int hintKey(int x, int y, const char* key, const char* what) {
  int w = g::textW(F_SMALL, key) + 8;
  g::rrect(x, y + 2, w, 13, 4, C_SEL);
  g::text(F_SMALL, x + 4, y + 5, key, C_TEXT);
  return x + w + 4 + g::text(F_SMALL, x + w + 4, y + 5, what, C_DIM) + 9;
}

static uint32_t holdA = 0, holdB = 0;
static void drawHints() {
  // Holding a button fills a bar, so it is clear that a hold does something and when.
  const char* what = holdB && hints.bHold ? hints.bHold : holdA && hints.aHold ? hints.aHold : nullptr;
  uint32_t ms = holdB && hints.bHold ? holdB : holdA;
  bool holding = what && ms > 130;
  bool want = holding || uiNow - enteredAt < HINT_MS;
  hintP = glide(hintP, want ? 1 : 0, 16, 0.01f);
  if (hintP <= 0) return;
  float y = g::H - 18 * hintP;
  for (int i = 0; i < 8; i++) g::fill(0, (int)y - 8 + i, g::W, 1, C_BG, (int)((i + 1) * 28 * hintP));
  g::fill(0, (int)y, g::W, 19, C_BG);
  if (holding) {
    float p = ms >= HOLD_MS ? 1 : (float)(ms - 130) / (HOLD_MS - 130);
    float x = 12 + 216 * p, dip = 5 * p * (1 - p);
    g::textC(F_SMALL, 120, (int)y, what, C_TEXT);
    strand({x, y + 13}, {228, y + 13}, 0, 1.2f, C_FAINT);
    strand({12, y + 13}, {x, y + 13}, dip, 2.4f, C_BRAND);
    g::disc(x, y + 13, 4, C_BRAND);
    uiMoving = true;
    return;
  }
  int x = 8;
  if (hints.a) x = hintKey(x, (int)y, "A", hints.a);
  if (hints.b) x = hintKey(x, (int)y, "B", hints.b);
  if (hints.aHold) x = hintKey(x, (int)y, "hold A", hints.aHold);
  if (hints.bHold && x < 180) hintKey(x, (int)y, "hold B", hints.bHold);
}

static void drawToast() {
  uint32_t t = uiNow - toastAt;
  if (!toastText[0] || t > 1500) return;
  float p = t < 180 ? easeOut(t / 180.0f) : t > 1300 ? 1 - (t - 1300) / 200.0f : 1;
  int w = g::textW(F_BOLD, toastText) + 28, a = (int)(p * 255);
  float y = 100 + (1 - p) * 14;
  g::rrect(120 - w / 2 - 1, y - 1, w + 2, 26, 13, C_BG, a);
  g::rrect(120 - w / 2, y, w, 24, 12, C_TEXT, a);
  g::textC(F_BOLD, 120, (int)y + 7, toastText, C_INK, a);
  if (t < 200 || t > 1280) uiMoving = true; else uiAmbient = true;
}

// ------------------------------------------------------------------- lists
struct Row {
  char left[56], right[28];
  uint16_t col, rightCol;
  int dot;                          // coloured marker: an RGB565 colour, or -1
  int on;                           // switch state 0/1, or -1
  float rssi;                       // signal meter, or 0
};

static float listScroll = 0, listHl = 0, rowOn[MAX_DEVS];
static float pressP = 0;
static uint32_t selAt = 0;
static int lastSel = -1;

static void icon(int id, float x, float y, uint16_t c, uint16_t bg) {   // 14x14, centred on x, y
  switch (id) {
    case 0: g::rrect(x - 7, y - 6, 14, 10, 3, c); g::line(x - 3, y + 3, x - 4, y + 6, 2, c); break;
    case 1: g::ring(x, y, 6, 1.4f, c); g::line(x, y, x + 4, y - 4, 1.4f, c); g::disc(x, y, 1.6f, c); break;
    case 2: for (int i = 0; i < 4; i++) g::rrect(x - 7 + i * 4, y + 6 - (3 + i * 3), 3, 3 + i * 3, 1, c); break;
    case 3: g::line(x - 5, y, x - 1.5f, y + 4, 2, c); g::line(x - 1.5f, y + 4, x + 6, y - 4, 2, c); break;
    case 4: g::ring(x, y, 6, 1.6f, c); g::disc(x, y, 2.4f, c); break;
    case 5: g::line(x - 6, y - 4, x + 6, y - 4, 1.8f, c); g::line(x - 4, y, x + 4, y, 1.8f, c);
            g::line(x - 1.5f, y + 4, x + 1.5f, y + 4, 1.8f, c); break;
    case 6: for (int i = 0; i < 6; i++) { float an = i * 1.0472f; g::line(x, y, x + cosf(an) * 6, y + sinf(an) * 6, 2.4f, c); }
            g::disc(x, y, 4.4f, c); g::disc(x, y, 1.9f, bg); break;
    case 7: g::line(x - 6, y - 5, x, y - 7, 1.8f, c); g::line(x + 6, y - 5, x, y - 7, 1.8f, c);
            g::line(x - 6, y - 5, x - 5, y + 2, 1.8f, c); g::line(x + 6, y - 5, x + 5, y + 2, 1.8f, c);
            g::line(x - 5, y + 2, x, y + 7, 1.8f, c); g::line(x + 5, y + 2, x, y + 7, 1.8f, c);
            g::line(x - 2.5f, y, x - 0.5f, y + 2.5f, 1.8f, c); g::line(x - 0.5f, y + 2.5f, x + 3, y - 2, 1.8f, c); break;
    case 8: g::line(x - 5, y + 5, x - 5, y + 1, 2.4f, c); g::line(x, y + 5, x, y - 6, 2.4f, c); g::line(x + 5, y + 5, x + 5, y - 2, 2.4f, c); break;
    case 9: g::ring(x, y - 2, 4.3f, 1.8f, c); g::line(x, y + 2, x, y + 6, 2.4f, c); g::line(x - 4, y + 6, x + 4, y + 6, 2.4f, c); break;
  }
}

// Keep the cursor on the same item when the list reorders underneath it.
template <typename K> static void syncSel(int n, K key) {
  if (!n) { sel = 0; return; }
  if (selKey >= 0 && !(sel < n && key(sel) == selKey))
    for (int i = 0; i < n; i++) if (key(i) == selKey) { sel = i; break; }
  if (sel >= n) sel = n - 1;
  selKey = key(sel);
}
template <typename K> static void nextSel(int n, K key) {
  if (!n) return;
  sel = (sel + 1) % n;
  selKey = key(sel);
}

template <typename F> static void drawList(int n, int top, F fillRow) {
  if (!n) return;
  if (sel >= n) sel = n - 1;
  if (!snap && sel != lastSel) pluck();
  if (snap || sel != lastSel) { lastSel = sel; selAt = uiNow; }
  const int view = g::H - top, content = n * ROW_H + (n * ROW_H > view ? 14 : 0);
  float want = sel * ROW_H - (view - ROW_H) / 2.0f;
  want = max(0.0f, min(want, (float)max(0, content - view)));
  listScroll = glide(listScroll, want, 15);
  listHl = glide(listHl, sel * ROW_H, 22);

  ClipTo cl(0, top, g::W, view);
  // the string bends out towards the chosen row
  const float hy = top + listHl - listScroll + ROW_H / 2.0f;
  auto stringX = [&](float y) { float d = y - hy; return 11 + 6 * expf(-d * d / 130) + twang(d); };
  float y0 = max((float)top, top - listScroll + ROW_H / 2.0f), y1 = min((float)g::H, top + (n - 0.5f) * ROW_H - listScroll);
  for (float y = y0; y < y1; y += 5) { float e = min(y + 5, y1); g::line(stringX(y), y, stringX(e), e, 1.4f, C_FAINT); }

  for (int i = max(0, (int)(listScroll / ROW_H)); i < n; i++) {
    int y = (int)lroundf(top + i * ROW_H - listScroll);
    if (y >= g::H) break;
    Row r = {}; r.col = C_TEXT; r.rightCol = C_DIM; r.dot = r.on = -1;
    fillRow(i, r);
    const uint16_t bg = C_BG;
    float near = clamp01(1 - fabsf(listHl - i * ROW_H) / ROW_H), bx = stringX(y + ROW_H / 2.0f), by = y + ROW_H / 2.0f;
    uint16_t bead = r.dot >= 0 ? (uint16_t)r.dot : near > 0.5f ? C_BRAND : C_FAINT;
    if (near > 0) g::disc(bx, by, 5 + 4 * near - pressP * 2, bead, (int)(near * 70));
    g::disc(bx, by, 2.8f + 2.4f * near, bead);
    int x = 24 + (int)lroundf(near * 7), rx = 225;
    if (near < 0.5f && r.col == C_TEXT) r.col = C_DIM;  // the chosen row is the bright one
    if (r.on >= 0 && i < MAX_DEVS) {
      rowOn[i] = glide(rowOn[i], r.on, 20, 0.01f);
      toggle(rx - 26, y + 4, rowOn[i], bg);
      rx -= 34;
    } else {
      if (r.rssi) { bars(rx - 15, y + 5, r.rssi, r.col == C_TEXT ? C_BRAND : r.col); rx -= 23; }
      if (r.right[0]) rx -= g::textR(F_SMALL, rx, y + 7, r.right, r.rightCol) + 8;
    }
    label(near > 0.5f ? F_BOLD : F_BODY, x, y + 6, rx - x, r.left, r.col, bg, 255, i == sel ? selAt : 0);
  }
  if (content > view) {
    float h = fmaxf(14, (float)view * view / content);
    g::rrect(235, top + (view - h) * listScroll / (content - view), 2.5f, h, 1.2f, C_FAINT);
  }
}

static void emptyState(const char* title, const char* body) {
  g::textC(F_BOLD, 120, 52, title, C_DIM);
  const char* s = body; int y = 72; char ln[64];
  while (*s) {
    int n = min(wrapAt(F_SMALL, s, 190), (int)sizeof(ln) - 1);
    memcpy(ln, s, n); ln[n] = '\0';
    if (n && ln[n - 1] == ' ') ln[n - 1] = '\0';
    g::textC(F_SMALL, 120, y, ln, C_FAINT);
    y += 14; s += n;
  }
}

// ---------------------------------------------------------- detection order
// Most important first, and stable: a device hearing another packet does not
// make the list jump. The order is kept between frames, so sorting is cheap.
static uint8_t devOrder[MAX_DEVS];
static bool devOrderInit = false;

static bool liveDev(const Dev& d) { return d.used && uiNow - d.last < ACTIVE_MS; }
static bool realThreat(const Dev& d) { return isThreat(d.cat) && d.conf >= CONF_ALERT && !d.ign && !d.known; }
static int devRank(const Dev& d) {
  if (!d.used) return -1;
  if (!liveDev(d)) return 0;
  if (d.ign) return 1;
  if (d.persist) return 5;
  if (realThreat(d)) return 4;
  return d.cat == CAT_BEACON || d.cat == CAT_MESH ? 2 : 3;
}
static int rankDevs() {             // returns how many slots are in use
  if (!devOrderInit) { for (int i = 0; i < MAX_DEVS; i++) devOrder[i] = i; devOrderInit = true; }
  int rk[MAX_DEVS], n = 0;
  for (int i = 0; i < MAX_DEVS; i++) { rk[i] = devRank(devs[i]); n += devs[i].used; }
  for (int i = 1; i < MAX_DEVS; i++) {
    uint8_t v = devOrder[i]; int j = i - 1;
    auto before = [&](uint8_t a, uint8_t b) {
      if (rk[a] != rk[b]) return rk[a] > rk[b];
      if (rk[a] < 0) return false;
      return devs[a].id > devs[b].id;                  // newest first
    };
    while (j >= 0 && before(v, devOrder[j])) { devOrder[j + 1] = devOrder[j]; j--; }
    devOrder[j + 1] = v;
  }
  return n;
}
static void macText(char* out, size_t n, const uint8_t* m) {
  snprintf(out, n, "%02x:%02x:%02x:%02x:%02x:%02x", m[0], m[1], m[2], m[3], m[4], m[5]);
}
static int32_t devKey(int i) { return devs[devOrder[i]].id; }

// -------------------------------------------------------------------- home
static float homeY[MAX_DEVS], homeA[MAX_DEVS], homeR[MAX_DEVS];
static uint16_t homeId[MAX_DEVS];

static const Pt YOU = {214, 88};

static void drawDetect() {
  header("MeshWatch", true);
  hints = {muted ? "sound on" : "mute", "menu", nullptr, "messages"};
  rankDevs();
  int live = 0, threats = 0, following = 0;
  for (auto& d : devs) {
    if (!liveDev(d)) continue;
    live++;
    if (d.persist && !d.ign) following++;
    if (realThreat(d)) threats++;
  }

  char big[24], sub[48];
  uint16_t c = C_BRAND;
  if (!scanMask) { strcpy(big, "Scanning off"); c = C_DIM; }
  else if (following) { strcpy(big, "Following you"); c = C_BAD; }
  else if (threats) { snprintf(big, sizeof(big), "%d threat%s", threats, threats == 1 ? "" : "s"); c = C_BAD; }
  else strcpy(big, "All clear");
  if (baselineState == BL_LEARNING)
    snprintf(sub, sizeof(sub), "Learning this area, %ds left", (int)max(0L, (long)(int32_t)(blLearnUntil - uiNow) / 1000));
  else if (!scanMask) strcpy(sub, "Turn it on in Menu, Scan filters");
  else {
    int on = __builtin_popcount(scanMask);
    if (on < CAT_COUNT) snprintf(sub, sizeof(sub), "%d in range, %d of %d filters", live, on, (int)CAT_COUNT);
    else snprintf(sub, sizeof(sub), "%d device%s in range", live, live == 1 ? "" : "s");
  }
  // You are the knot on the right. Every device is a strand that leads to you,
  // and its bead slides closer as the signal gets stronger.
  const Pt you = YOU;
  const int top = 65, rh = 18, shown = 4;
  bool any = false;
  for (int k = 0; k < MAX_DEVS; k++) {
    int i = devOrder[k];
    Dev& d = devs[i];
    if (!d.used) { homeId[i] = 0; continue; }
    bool vis = k < shown, lv = liveDev(d);
    float ty = top + min(k, shown) * rh;
    if (homeId[i] != d.id || snap) {
      homeId[i] = d.id; homeR[i] = snap ? d.rssi : -100;   // a new bead runs in from afar
      homeY[i] = snap ? ty : ty + 12;
      homeA[i] = snap && vis ? 1 : 0;
    }
    if (!vis && homeA[i] <= 0) {
      homeY[i] = ty;
      if (lv && k < 14) {                             // the rest: faint strands from below
        float a = 1.75f + (k - shown) * 0.28f;
        strand({you.x + cosf(a) * 70, you.y + sinf(a) * 70}, you, 0, 1, catColor(d.cat), 90);
      }
      continue;
    }
    homeY[i] = glide(homeY[i], ty, 14);
    homeA[i] = glide(homeA[i], vis ? 1 : 0, 14, 0.02f);
    homeR[i] = glide(homeR[i], d.rssi, 5, 0.5f);
    any = true;
    int a = (int)(homeA[i] * (lv && !d.ign ? 255 : 110)), y = (int)lroundf(homeY[i]);
    uint16_t cc = lv ? catColor(d.cat) : C_FAINT;
    bool hot = lv && (d.persist || realThreat(d));
    const char* name = labelFor(d.cat, d.method);
    int nw = min(g::textW(F_BODY, name), 150);
    label(F_BODY, 12, y, 150, name, d.persist ? C_BAD : C_TEXT, C_BG, a);
    Pt from = {17.0f + nw, y + 5.5f};
    float sag = 7 - k * 3 + (hot ? sinf(uiNow * 0.012f + i) * 2.2f : 0);   // threats tremble
    strand(from, you, sag, hot ? 1.8f : 1.1f, cc, a * 3 / 4);
    if (hot) uiAmbient = true;
    if (lv) {
      Pt b = along(from, you, sag, 0.06f + 0.78f * signal01(homeR[i]));
      g::disc(b.x, b.y, 6, C_BG, a);
      g::disc(b.x, b.y, hot ? 4.4f : 3.4f, cc, a);
    }
  }
  if (!any && scanMask) {                             // nothing yet: loose threads, feeling around
    for (int i = 0; i < 5; i++) {
      float sw = sinf(uiNow * 0.0011f + i * 1.9f);
      strand({150.0f - i * 9 + sw * 6, 70.0f + i * 14}, you, 8 * sw, 1, C_FAINT, 150);
    }
    g::text(F_SMALL, 12, 80, "Listening...", C_DIM);
  }
  if (scanMask) {
    float p = (uiNow % 2200) / 2200.0f;
    g::ring(you.x, you.y, 8 + easeOut(p) * 13, 1.6f, c, (int)((1 - p) * 200));
    uiAmbient = true;
  }
  g::disc(you.x, you.y, 10, C_BG);
  g::disc(you.x, you.y, 7.5f, c);
  g::disc(you.x, you.y, 2.6f, C_BG);
  g::text(F_TITLE, 12, 25, big, c);
  g::text(F_SMALL, 13, 47, sub, C_DIM);
}

// -------------------------------------------------------------------- menu
enum { MN_MESSAGES, MN_RADAR, MN_FINDER, MN_SUMMARY, MN_BASELINE, MN_AUDIT, MN_AIRSPACE, MN_GAMES, MN_FILTER, MN_SETTINGS, MN_COUNT };
static int32_t rowKey(int i) { return i; }

static void menuInfo(int i, char* out, size_t cap, uint16_t* c) {
  int n = 0;
  *c = C_DIM; out[0] = '\0';
  switch (i) {
    case MN_MESSAGES:
      n = mesh::unreadTotal();
      if (n) { snprintf(out, cap, "%d new", n); *c = C_BRAND; }
      else strlcpy(out, mesh::state() == mesh::READY ? "radio online" : mesh::hasRadio() ? "radio offline" : "no radio yet", cap);
      break;
    case MN_RADAR:
      for (auto& d : devs) n += liveDev(d);
      snprintf(out, cap, "%d in range", n);
      break;
    case MN_FINDER:
      for (auto& d : devs) n += d.used;
      snprintf(out, cap, "%d found", n);
      break;
    case MN_SUMMARY:
      for (auto& d : devs) n += d.used && isThreat(d.cat) && d.conf >= CONF_ALERT;
      if (n) { snprintf(out, cap, "%d threat%s", n, n == 1 ? "" : "s"); *c = C_BAD; }
      else { strlcpy(out, "clean", cap); *c = C_BRAND; }
      break;
    case MN_BASELINE:
      strlcpy(out, baselineState == BL_ACTIVE ? "on watch" : baselineState == BL_LEARNING ? "learning" : "off", cap);
      if (baselineState != BL_OFF) *c = C_BRAND;
      break;
    case MN_FILTER:
      n = __builtin_popcount(scanMask);
      if (n == CAT_COUNT) strlcpy(out, "looking for everything", cap);
      else snprintf(out, cap, "%d of %d on", n, (int)CAT_COUNT);
      break;
    case MN_AUDIT: {
      int m = net::apCount();
      if (m) snprintf(out, cap, "%d networks seen", m);
      else strlcpy(out, "Wi-Fi security of your network", cap);
      break;
    }
    case MN_AIRSPACE: {
      int busiest = 1; for (int c = 1; c <= 13; c++) if (chanLoad[c] > chanLoad[busiest]) busiest = c;
      if (chanLoad[busiest] > 1) snprintf(out, cap, "2.4 GHz use, busiest ch %d", busiest);
      else strlcpy(out, "2.4 GHz channel use", cap);
      break;
    }
    case MN_GAMES: strlcpy(out, "two quick games", cap); break;
    case MN_SETTINGS: strlcpy(out, "radio, sound, display, lock", cap); break;
  }
}

// One long string of beads, running round. The chosen one hangs lowest.
static void drawMenu() {
  static const char* const NAME[] = {"Messages", "Radar", "Signal finder", "Sweep summary",
                                     "Baseline watch", "Network audit", "Airspace", "Games", "Scan filters", "Settings"};
  header("Menu");
  hints = {"open", "next", nullptr, "back"};
  static float pos = 0;
  float d = sel - pos;
  while (d > MN_COUNT / 2.0f) { d -= MN_COUNT; pos += MN_COUNT; }
  while (d < -MN_COUNT / 2.0f) { d += MN_COUNT; pos -= MN_COUNT; }
  if (!snap && fabsf(d) > 0.95f) pluck();
  pos = glide(pos, sel, 13, 0.004f);

  const float gap = 62;
  auto hang = [&](float x) { float q = (x - 120) / 75; return 42 + 9 / (1 + q * q) + twang(x - 120, 7); };
  for (int x = -4; x < 244; x += 8) g::line(x, hang(x), x + 8, hang(x + 8), 1.6f, C_FAINT);
  int c0 = (int)floorf(pos);
  for (int k = c0 - 2; k <= c0 + 3; k++) {
    int i = ((k % MN_COUNT) + MN_COUNT) % MN_COUNT;
    float off = k - pos, near = clamp01(1 - fabsf(off)), x = 120 + off * gap, y = hang(x);
    float rad = 11 + 9 * near - pressP * 3 * near;
    uint16_t body = g::mix(C_SEL, C_BRAND, (int)(near * 255));
    g::disc(x, y, rad + 3, C_BG);
    g::disc(x, y, rad, body);
    icon(i, x, y, near > 0.5f ? C_INK : C_TEXT, body);
    if (i == MN_MESSAGES && mesh::unreadTotal()) g::disc(x + rad * 0.72f, y - rad * 0.72f, 4, C_BAD);
  }
  char info[32]; uint16_t ic;
  menuInfo(sel, info, sizeof(info), &ic);
  int a = (int)(clamp01(1 - fabsf(sel - pos) * 1.6f) * 255);   // the name follows the bead in
  int dx = (int)((sel - pos) * 40);
  if (fabsf(sel - pos) > MN_COUNT / 2.0f) dx = 0;
  g::textC(F_TITLE, 120 + dx, 78, NAME[sel], C_TEXT, a);
  g::textC(F_SMALL, 120 + dx, 101, info, ic, a);
}

// Row 0 is everything, the others are the categories.
static void toggleScan(int row) {
  if (row == 0) scanMask = scanMask == SCAN_ALL ? 0 : SCAN_ALL;
  else scanMask ^= 1 << (row - 1);
  uiPrefs.putUShort("scan3", scanMask);
  uiPrefs.putUChar("scancnt", CAT_COUNT);
  for (int i = 0; i < MAX_DEVS; i++) {                // drop what is no longer scanned for
    if (!devs[i].used || (scanMask & (1 << devs[i].cat))) continue;
    devs[i].used = false;
    if (bannerDev == i) bannerDev = -1;
  }
}
static void drawFilter() {
  header("Scan filters");
  hints = {"on/off", "next", nullptr, "back"};
  drawList(CAT_COUNT + 1, HEAD_H, [](int i, Row& r) {
    strlcpy(r.left, i ? SCAN_NAME[i - 1] : "Everything", sizeof(r.left));
    r.on = i ? (scanMask >> (i - 1)) & 1 : scanMask == SCAN_ALL;
    if (i) r.dot = r.on ? catColor(i - 1) : C_FAINT;
    if (!r.on) r.col = C_DIM;
  });
}

// ---------------------------------------------------------------- messages
static const char* meshStateText() {
  switch (mesh::state()) {
    case mesh::SEARCHING:   return mesh::hasRadio() ? "Looking for your radio" : "No radio yet. Press A to choose one.";
    case mesh::CONNECTING:  return "Connecting to the radio";
    case mesh::PAIR_FAILED: return "Pairing failed. Check the PIN in Settings.";
    case mesh::SYNCING:     return "Syncing with the radio";
    default:                return "";
  }
}
static int convOrder[MESH_MAX_CONVS];
static int32_t convKey(int i) { return convOrder[i]; }

static void drawMesh() {
  header("Messages");
  int n = mesh::order(convOrder), top = HEAD_H;
  hints = {n ? "open" : mesh::hasRadio() ? nullptr : "choose radio", n ? "next" : nullptr, nullptr, "back"};
  syncSel(n, convKey);
  if (mesh::state() != mesh::READY) {
    bool bad = mesh::state() == mesh::PAIR_FAILED;
    int x = 12;
    if (!bad && mesh::hasRadio()) { spinner(17, top + 9, 5, C_AMBER); x = 30; }
    label(F_SMALL, x, top + 5, 226 - x, meshStateText(), bad ? C_BAD : C_DIM, C_BG);
    top += 19;
  } else if (!n) emptyState("No conversations", "This radio has no channels or contacts yet.");
  drawList(n, top, [](int i, Row& r) {
    const mesh::Conv& c = mesh::conv(convOrder[i]);
    snprintf(r.left, sizeof(r.left), "%s%s", c.channel ? "# " : "", c.name);
    if (c.unread) {
      r.dot = C_BRAND; r.col = C_TEXT;
      snprintf(r.right, sizeof(r.right), "%u new", c.unread); r.rightCol = C_BRAND; }
  });
}

static void drawThread() {
  const mesh::Conv& c = mesh::conv(curConv);
  char title[32];
  snprintf(title, sizeof(title), "%s%s", c.channel ? "# " : "", c.name);
  bool ready = mesh::state() == mesh::READY;
  hints = {ready ? "write" : nullptr, "older", nullptr, "back"};
  mesh::markRead(curConv);

  static float scroll = 0, rise = 0;
  static uint32_t newest = 0;
  const int lh = 16, maxW = 172;
  const mesh::Msg* m0 = mesh::message(curConv, 0);
  auto linesOf = [&](const char* s) { int l = 0; do { s += wrapAt(F_BODY, s, maxW); l++; } while (*s); return l; };
  if (snap) { newest = m0 ? m0->at : 0; rise = 0; }
  else if (m0 && m0->at != newest) { newest = m0->at; rise = linesOf(m0->text) * lh + 14; }   // new bubble slides in
  rise = glide(rise, 0, 14);
  scroll = glide(scroll, threadTarget, 14);

  float total = 0;
  {
    ClipTo cl(0, HEAD_H, g::W, g::H - HEAD_H);
    float y = g::H - 6 - 17 * hintP + scroll + rise;      // stay clear of the hints
    for (int k = 0;; k++) {
      const mesh::Msg* m = mesh::message(curConv, k);
      if (!m) break;
      int lines = linesOf(m->text), h = lines * lh + 8;
      total += h + 6;
      y -= h;
      if (y < g::H && y + h > HEAD_H) {
        bool mine = m->state != mesh::MS_IN, bad = m->state == mesh::MS_FAILED;
        int bw = 0;
        for (const char* s = m->text; *s;) {
          char ln[64]; int nch = min(wrapAt(F_BODY, s, maxW), 63);
          memcpy(ln, s, nch); ln[nch] = '\0';
          if (nch && ln[nch - 1] == ' ') ln[nch - 1] = '\0';
          bw = max(bw, g::textW(F_BODY, ln));
          s += nch;
        }
        bw += 18;
        int x = mine ? 232 - bw : 8;
        g::rrect(x, y, bw, h, 9, bad ? C_BAD : mine ? C_BRAND : C_SEL);
        paragraph(F_BODY, x + 9, (int)lroundf(y) + 7, maxW, lh, m->text, mine ? C_INK : C_TEXT);
        if (mine) {
          const char* st = m->state == mesh::MS_QUEUED ? "..." : m->state == mesh::MS_SENT ? "sent"
                         : m->state == mesh::MS_DELIVERED ? "arrived" : "failed";
          g::textR(F_SMALL, x - 6, (int)lroundf(y) + h - 15, st, bad ? C_BAD : C_FAINT);
        }
      }
      y -= 6;
    }
    if (!m0) emptyState("No messages yet", ready ? "Press A to write the first one." : "The radio is offline.");
  }
  threadTop = threadTarget + (g::H - HEAD_H) >= total;
  g::fill(0, 0, g::W, HEAD_H, C_BG);
  header(title);
}

static void drawCompose() {
  char title[32];
  snprintf(title, sizeof(title), "To %s", mesh::conv(curConv).name);
  header(title);
  hints = {sel ? "send" : "type", "next", nullptr, "back"};
  drawList(CANNED_COUNT, HEAD_H, [](int i, Row& r) {
    strlcpy(r.left, CANNED[i], sizeof(r.left));
    if (!i) r.col = C_BRAND;
  });
}

// ------------------------------------------------------------------ typing
static uint32_t shakeAt = 0;
static float charPos = 0;

static void drawType() {
  const char* set = typingPin ? CHARS_PIN : CHARS_TEXT;
  int n = strlen(set);
  header(typePurpose == TYPE_MSG ? "Write" : typePurpose == TYPE_RADIO_PIN ? "Radio PIN"
       : typePurpose == TYPE_LOCK_PIN ? "New unlock code" : typePurpose == TYPE_DURESS_PIN ? "New duress code"
       : "Locked");
  hints = {"pick", "next", typedLen ? "delete" : nullptr, nullptr};

  if (typingPin) {
    float sx = 0;
    uint32_t t = uiNow - shakeAt;
    if (shakeAt && t < 420) { sx = sinf(t * 0.06f) * 7 * (1 - t / 420.0f); uiMoving = true; }
    static float fillP[6];
    for (int i = 0; i < 6; i++) {
      fillP[i] = glide(fillP[i], i < typedLen ? 1 : 0, 24, 0.02f);
      float x = 43 + i * 26 + sx;
      g::rrect(x, 28, 22, 26, 6, i == typedLen ? C_SEL : C_SURF);
      if (typePurpose == TYPE_UNLOCK) g::disc(x + 11, 41, 4 * fillP[i], C_TEXT);
      else if (i < typedLen) { char o[2] = {typed[i], 0}; g::textC(F_BOLD, (int)x + 11, 36, o, C_TEXT, (int)(fillP[i] * 255)); }
    }
  } else {
    // the last two lines of what is typed, with a blinking cursor
    const char *s = typed, *p1 = typed, *p2 = nullptr;
    int lines = 0;
    while (true) {
      int k = wrapAt(F_BODY, s, 214);
      p2 = p1; p1 = s; lines++;
      if (!s[k]) break;
      s += k;
    }
    char ln[64];
    int y = 28;
    if (lines > 1) {
      int k = min((int)(p1 - p2), 63);
      memcpy(ln, p2, k); ln[k] = '\0';
      g::text(F_BODY, 12, y, ln, C_DIM);
      y += 17;
    }
    strlcpy(ln, p1, sizeof(ln));
    int w = g::text(F_BODY, 12, y, ln, C_TEXT);
    if (uiNow % 1000 < 550) g::fill(13 + w, y - 2, 2, 14, C_BRAND);
    uiAmbient = true;
  }

  // the characters are a wheel turning past a fixed window
  float d = charIdx - charPos;
  while (d > n / 2.0f) { d -= n; charPos += n; }
  while (d < -n / 2.0f) { d += n; charPos -= n; }
  charPos = glide(charPos, charIdx, 24, 0.01f);
  g::line(0, 106, 98, 106 + twang(0), 1.4f, C_FAINT); g::line(142, 106 + twang(0), 240, 106, 1.4f, C_FAINT);
  g::disc(120, 88, 24 - pressP * 2, C_SEL);
  g::ring(120, 88, 24 - pressP * 2, 1.6f, C_BRAND);
  int c0 = (int)floorf(charPos);
  for (int k = c0 - 4; k <= c0 + 5; k++) {
    float off = k - charPos;
    char ch = set[((k % n) + n) % n], one[2] = {ch, 0};
    const char* s = ch == '\x01' ? (typingPin ? "Save" : "Send") : ch == '\x02' ? "Exit" : ch == ' ' ? "Space" : one;
    if (typePurpose == TYPE_UNLOCK && ch == '\x01') s = "Open";
    if (typePurpose == TYPE_UNLOCK && ch == '\x02') s = "Clear";
    float near = clamp01(1 - fabsf(off));
    float x = 120 + off * 33 + (off > 0 ? 1 : -1) * fminf(fabsf(off), 1) * 9;
    int a = (int)(255 * clamp01(1.2f - fabsf(off) * 0.27f));
    if (near > 0.5f) g::textC(s[1] ? F_BOLD : F_TITLE, (int)lroundf(x), s[1] ? 83 : 80, s, C_TEXT, a);
    else g::textC(s[1] ? F_SMALL : F_BODY, (int)lroundf(x), 83, s, C_DIM, a);
  }
}

static void startTyping(uint8_t purpose) {
  if (screen != SCR_TYPE) openScreen(SCR_TYPE);
  typePurpose = purpose;
  typingPin = purpose != TYPE_MSG;
  typedLen = 0;
  typed[0] = '\0';
  charIdx = typingPin ? 0 : 3;                        // '0' or 'a'
  charPos = charIdx;
}

static void wipeForDuress() {
  mesh::forget();
  baselineState = BL_OFF;
  blCount = 0;
}

static void finishTyping(bool accept) {
  uint32_t v = strtoul(typed, nullptr, 10);
  bool six = typedLen == 6;
  if (typePurpose == TYPE_UNLOCK) {
    if (accept && six && lockOn && (v == lockPin || (duressPin && v == duressPin))) {
      if (v != lockPin) wipeForDuress();
      locked = false;
      goHome();
      return;
    }
    if (accept) { if (!muted) M5.Speaker.tone(300, 200); shakeAt = uiNow; }   // wrong code, ask again
    startTyping(TYPE_UNLOCK);
    return;
  }
  if (accept && typingPin && !six) { shakeAt = uiNow; toast("Enter 6 digits"); return; }
  if (accept && typePurpose == TYPE_MSG) {
    if (!typedLen) { toast("Nothing typed yet"); return; }
    if (mesh::send(curConv, typed)) backTo(SCR_THREAD);
    else toast("Radio is offline");                   // keep the text
    return;
  }
  back();
  if (!accept) return;
  switch (typePurpose) {
    case TYPE_RADIO_PIN: mesh::setPin(v); break;
    case TYPE_LOCK_PIN:
      lockPin = v; lockOn = true;
      uiPrefs.putBool("lockon", true);
      uiPrefs.putUInt("lockpin", v);
      break;
    case TYPE_DURESS_PIN:
      duressPin = v;
      uiPrefs.putUInt("duress", v);
      break;
  }
  toast("Saved");
}

// ---------------------------------------------------------------- settings
enum Setting : uint8_t { ST_RADIO, ST_PIN, ST_FWD, ST_FWDCH, ST_REPORT, ST_ANNOUNCE, ST_SOUND, ST_CLOSE,
                         ST_CANARY, ST_IGNORED, ST_BRIGHT, ST_SLEEP, ST_THEME, ST_ZONE, ST_STEALTH, ST_LOCK, ST_DURESS };
struct Group { const char* name; uint8_t n; Setting item[6]; };
static const Group GROUPS[] = {
  {"Mesh radio",       6, {ST_RADIO, ST_PIN, ST_FWD, ST_FWDCH, ST_REPORT, ST_ANNOUNCE}},
  {"Sound and alerts", 4, {ST_SOUND, ST_CLOSE, ST_CANARY, ST_IGNORED}},
  {"Display, clock",    4, {ST_BRIGHT, ST_SLEEP, ST_THEME, ST_ZONE}},
  {"Privacy and lock", 3, {ST_STEALTH, ST_LOCK, ST_DURESS}},
};
static const int GROUP_COUNT = sizeof(GROUPS) / sizeof(GROUPS[0]);

static void drawSettings() {
  header("Settings");
  hints = {"open", "next", nullptr, "back"};
  drawList(GROUP_COUNT, HEAD_H, [](int i, Row& r) {
    strlcpy(r.left, GROUPS[i].name, sizeof(r.left));
    if (i == 0) strlcpy(r.right, mesh::hasRadio() ? mesh::savedName() : "no radio", 18);
    if (i == 1) strcpy(r.right, muted ? "muted" : "on");
    if (i == 2) snprintf(r.right, sizeof(r.right), "%d%%", brightness * 100 / 255);
    if (i == 3) strcpy(r.right, stealthOn ? "stealth" : lockOn ? "locked" : "");
  });
  g::textC(F_SMALL, 120, 121, "MeshWatch " FW_VERSION, C_FAINT);
}

static void drawGroup() {
  const Group& gr = GROUPS[curGroup];
  header(gr.name);
  hints = {"change", "next", gr.item[sel] == ST_RADIO && mesh::hasRadio() ? "forget" : nullptr, "back"};
  drawList(gr.n, HEAD_H, [&](int i, Row& r) {
    const char* nm = "";
    switch (gr.item[i]) {
      case ST_RADIO:
        nm = "Radio";
        if (!mesh::hasRadio()) strcpy(r.right, "choose");
        else if (mesh::state() == mesh::PAIR_FAILED) { strcpy(r.right, "wrong PIN"); r.rightCol = C_BAD; }
        else {
          strlcpy(r.right, mesh::radioName()[0] ? mesh::radioName() : mesh::savedName(), 20);
          if (mesh::state() == mesh::READY) r.rightCol = C_BRAND;
        }
        break;
      case ST_PIN: nm = "Radio PIN"; snprintf(r.right, sizeof(r.right), "%06lu", (unsigned long)mesh::pin()); break;
      case ST_FWD: nm = "Forward alerts"; r.on = fwdOn; break;
      case ST_FWDCH:
        nm = "Forward to";
        snprintf(r.right, sizeof(r.right), "channel %u", fwdCh);
        for (int k = 0; k < MESH_MAX_CONVS; k++) {
          const mesh::Conv& c = mesh::conv(k);
          if (c.used && c.channel && c.chIdx == fwdCh) snprintf(r.right, sizeof(r.right), "# %s", c.name);
        }
        break;
      case ST_REPORT: nm = "Report every 5 min"; r.on = reportOn; break;
      case ST_ANNOUNCE: {
        nm = "Announce me";
        mesh::Announce an = mesh::announceState();
        strcpy(r.right, an == mesh::AN_SENDING ? "sending" : an == mesh::AN_SENT ? "sent"
                      : an == mesh::AN_FAILED ? "failed" : "send");
        if (an == mesh::AN_SENT) r.rightCol = C_BRAND;
        if (an == mesh::AN_FAILED) r.rightCol = C_BAD;
        break;
      }
      case ST_SOUND: nm = "Sound"; r.on = !muted; break;
      case ST_CLOSE: nm = "Close-range alarm"; r.on = closeAlarm; break;
      case ST_CANARY:
        nm = "Canary SSID";
        if (!canarySsid[0]) strcpy(r.right, "set in app"); else r.on = canaryOn;
        break;
      case ST_IGNORED:
        nm = "Silenced devices";
        if (ignCount) snprintf(r.right, sizeof(r.right), "clear %u", ignCount); else strcpy(r.right, "none");
        break;
      case ST_BRIGHT: nm = "Brightness"; snprintf(r.right, sizeof(r.right), "%d%%", brightness * 100 / 255); break;
      case ST_SLEEP:
        nm = "Screen off after";
        if (screenOffSecs >= 60) snprintf(r.right, sizeof(r.right), "%u min", screenOffSecs / 60);
        else if (screenOffSecs) snprintf(r.right, sizeof(r.right), "%u s", screenOffSecs);
        else strcpy(r.right, "never");
        break;
      case ST_THEME: nm = "Colour theme"; strcpy(r.right, THEMES[theme].name); break;
      case ST_ZONE: nm = "Time zone"; strcpy(r.right, ZONES[zone].name); break;
      case ST_STEALTH: nm = "Stealth, no beacon"; r.on = stealthOn; break;
      case ST_LOCK: nm = "Lock at start"; r.on = lockOn; break;
      case ST_DURESS: nm = "Duress wipe code"; strcpy(r.right, duressPin ? "set" : "off"); break;
    }
    strlcpy(r.left, nm, sizeof(r.left));
  });
}

static void changeSetting(Setting s) {
  switch (s) {
    case ST_RADIO: openScreen(SCR_PICK); break;
    case ST_PIN: startTyping(TYPE_RADIO_PIN); break;
    case ST_FWD: fwdOn = !fwdOn; uiPrefs.putBool("fwd", fwdOn); break;
    case ST_FWDCH: {                                  // next channel that exists on the radio
      bool moved = false;
      for (int step = 1; step <= 8 && !moved; step++) {
        uint8_t cand = (fwdCh + step) % 8;
        for (int k = 0; k < MESH_MAX_CONVS; k++) {
          const mesh::Conv& c = mesh::conv(k);
          if (c.used && c.channel && c.chIdx == cand) { fwdCh = cand; moved = true; break; }
        }
      }
      if (moved) uiPrefs.putUChar("fwdch", fwdCh); else toast("Connect a radio first");
      break;
    }
    case ST_REPORT: reportOn = !reportOn; uiPrefs.putBool("report", reportOn); break;
    case ST_ANNOUNCE:
      if (mesh::state() != mesh::READY) toast("Radio is offline"); else mesh::announce();
      break;
    case ST_SOUND: muted = !muted; if (!muted) M5.Speaker.tone(1500, 50); break;
    case ST_CLOSE: closeAlarm = !closeAlarm; uiPrefs.putBool("close", closeAlarm); break;
    case ST_CANARY:
      if (!canarySsid[0]) { toast("Set the name in the app"); break; }
      canaryOn = !canaryOn;
      uiPrefs.putBool("canon", canaryOn);
      break;
    case ST_IGNORED:
      if (!ignCount) break;
      ignCount = 0;
      uiPrefs.remove("ign");
      for (auto& d : devs) d.ign = false;
      toast("Cleared");
      break;
    case ST_BRIGHT:
      brightness = brightness >= 250 ? 30 : brightness >= 160 ? 255 : brightness >= 90 ? 160 : 90;
      uiPrefs.putUChar("bri", brightness);            // the backlight glides there, see loop()
      break;
    case ST_SLEEP:
      screenOffSecs = screenOffSecs == 0 ? 15 : screenOffSecs == 15 ? 60 : screenOffSecs == 60 ? 300 : 0;
      uiPrefs.putUShort("soff", screenOffSecs);
      break;
    case ST_THEME: applyTheme((theme + 1) % THEME_COUNT); uiPrefs.putUChar("theme", theme); break;
    case ST_ZONE: setZone((zone + 1) % ZONE_COUNT); uiPrefs.putUChar("zone", zone); break;
    case ST_STEALTH:
      stealthOn = !stealthOn;
      uiPrefs.putBool("stealth", stealthOn);
      applyStealth();
      break;
    case ST_LOCK:
      if (lockOn) { lockOn = false; uiPrefs.putBool("lockon", false); }
      else startTyping(TYPE_LOCK_PIN);
      break;
    case ST_DURESS: startTyping(TYPE_DURESS_PIN); break;
  }
}

static mesh::Radio pickList[6];
static int32_t pickKey(int i) { return pickList[i].slot; }
static void drawPick() {
  header("Choose radio");
  int n = mesh::radios(pickList, 6);
  hints = {n ? "connect" : nullptr, n ? "next" : nullptr, nullptr, "back"};
  syncSel(n, pickKey);
  drawList(n, HEAD_H, [](int i, Row& r) {
    strlcpy(r.left, pickList[i].name, sizeof(r.left));
    r.rssi = pickList[i].rssi;
  });
  if (!n) {
    spinner(120, 40, 7, C_BRAND);
    g::textC(F_BOLD, 120, 62, "Looking for radios", C_TEXT);
    g::textC(F_SMALL, 120, 82, "Turn on Bluetooth on the radio and", C_DIM);
    g::textC(F_SMALL, 120, 96, "disconnect any phone from it.", C_DIM);
  }
}

// ----------------------------------------------------------- signal finder
static void drawFind() {
  header("Signal finder");
  int n = rankDevs();
  syncSel(n, devKey);
  bool ign = n && devs[devOrder[sel]].ign;
  hints = {n ? "track" : nullptr, n ? "next" : nullptr, n ? (ign ? "unmute" : "silence") : nullptr, "back"};
  drawList(n, HEAD_H, [](int i, Row& r) {
    const Dev& d = devs[devOrder[i]];
    bool lv = liveDev(d);
    if (d.detail[0]) snprintf(r.left, sizeof(r.left), "%s  %s", CAT_NAME[d.cat], d.detail);
    else snprintf(r.left, sizeof(r.left), "%s  %02x:%02x", labelFor(d.cat, d.method), d.mac[4], d.mac[5]);
    r.dot = lv && !d.ign ? catColor(d.cat) : C_FAINT;
    r.col = d.ign || !lv ? C_DIM : C_TEXT;
    if (d.ign) strcpy(r.right, "silenced");
    else if (lv) r.rssi = d.rssi;
    else snprintf(r.right, sizeof(r.right), "%lum ago", (unsigned long)((uiNow - d.last) / 60000));
  });
  if (!n) emptyState("Nothing found yet", "Devices appear here as soon as they are heard.");
}

static bool findValid() { return findIdx >= 0 && devs[findIdx].used && devs[findIdx].id == findId; }

static void openTrack(int idx) {
  findIdx = idx;
  findId = devs[idx].id;
  memcpy(findMac, devs[idx].mac, 6);
  if (screen != SCR_TRACK) openScreen(SCR_TRACK);
}

static void drawTrack() {
  hints = {muted ? "sound on" : "mute", nullptr, nullptr, "back"};
  if (!findValid()) { header("Tracking"); emptyState("Signal gone", "This device is no longer in the list."); return; }
  const Dev& d = devs[findIdx];
  header(labelFor(d.cat, d.method));
  uint32_t age = uiNow - d.last;
  bool live = age < 4000;
  uint16_t col = live ? catColor(d.cat) : C_FAINT;
  char buf[64];
  const int N = 60, STEP = 150;                       // history: 60 samples, 150 ms apart

  // Two averages, one quick and one slow: the gap between them is the direction.
  static uint16_t histId = 0;
  static float fast, slow, shown, hist[N];
  static int histN, dir;
  static uint32_t lastSample;
  if (histId != d.id) {
    histId = d.id; fast = slow = shown = d.rssi; histN = 0; dir = 0; lastSample = uiNow;
  }
  int due = (uiNow - lastSample) / STEP;
  if (due > N) { due = 1; lastSample = uiNow - STEP; }
  for (; due > 0; due--) {
    lastSample += STEP;
    if (live) { fast += (d.rssi - fast) * 0.30f; slow += (d.rssi - slow) * 0.06f; }
    if (histN == N) memmove(hist, hist + 1, sizeof(float) * (N - 1)); else histN++;
    hist[histN - 1] = live ? fast : -95;
    float gap = fast - slow;                          // separate on/off levels stop flicker
    if (dir == 0) dir = gap > 2.2f ? 1 : gap < -2.2f ? -1 : 0;
    else if (dir * gap < 0.8f) dir = 0;
  }
  shown = glide(shown, fast, 10, 0.4f);

  if (d.detail[0]) strlcpy(buf, d.detail, sizeof(buf)); else macText(buf, sizeof(buf), d.mac);
  label(F_SMALL, 10, 27, 220, buf, C_DIM, C_BG);

  snprintf(buf, sizeof(buf), "%d", (int)lroundf(shown));
  int w = g::text(F_HUGE, 8, 43, buf, live ? C_TEXT : C_FAINT);
  g::text(F_SMALL, 14 + w, 68, "dBm", C_DIM);

  // direction
  static float arrow = 0;
  arrow = glide(arrow, live ? dir : 0, 10, 0.02f);
  uint16_t dc = !live ? C_FAINT : dir > 0 ? C_BRAND : dir < 0 ? C_BAD : C_DIM;
  float ax = 140, ay = 52, bend = arrow * 6;
  g::line(ax - 8, ay + bend / 2, ax, ay - bend / 2, 3, dc);
  g::line(ax, ay - bend / 2, ax + 8, ay + bend / 2, 3, dc);
  if (live) g::text(F_BOLD, 156, 47, dir > 0 ? "Closer" : dir < 0 ? "Farther" : "Steady", dc);
  else { snprintf(buf, sizeof(buf), "Lost %lus", (unsigned long)(age / 1000)); g::text(F_BOLD, 156, 47, buf, C_DIM); }
  snprintf(buf, sizeof(buf), "Peak %d, sure %u/4", d.peak, d.conf);
  g::text(F_SMALL, 132, 68, buf, C_DIM);

  // history, scrolling continuously between samples
  const int gy = 84, gh = 50;
  float step = 240.0f / (N - 2), shift = (float)(uiNow - lastSample) / STEP;
  auto xOf = [&](int i) { return 240 - (histN - 1 - i + shift - 1) * step; };
  auto yOf = [&](float v) { return gy + gh - 3 - signal01(v) * (gh - 8); };
  for (int i = 1; i < histN; i++) {
    float x0 = xOf(i - 1), x1 = xOf(i), y0 = yOf(hist[i - 1]), y1 = yOf(hist[i]);
    for (int x = max(0, (int)ceilf(x0)); x < x1 && x < 240; x++) {
      float y = y0 + (y1 - y0) * (x - x0) / (x1 - x0);
      for (int j = (int)y; j < g::H; j++) g::px(x, j, col, 95 - (j - gy) * 70 / gh);
    }
  }
  for (int i = 1; i < histN; i++) g::line(xOf(i - 1), yOf(hist[i - 1]), xOf(i), yOf(hist[i]), 2, col);
  uiMoving = true;
}

// ---------------------------------------------------------------- baseline
static void drawBaseline() {
  header("Baseline watch");
  char num[8];
  const char *title, *body;
  float p = 1;
  uint16_t c = C_BRAND;
  if (baselineState == BL_LEARNING) {
    int32_t left = (int32_t)(blLearnUntil - uiNow);
    p = 1 - clamp01((float)left / BL_LEARN_MS);
    title = "Learning";
    body = "Stay here while nearby devices are logged as known.";
    c = C_AMBER;
    hints = {"finish", nullptr, nullptr, "back"};
    uiAmbient = true;
  } else if (baselineState == BL_ACTIVE) {
    title = "On watch";
    body = "Anything that was not here before raises an alert.";
    hints = {"stop", nullptr, nullptr, "back"};
  } else {
    title = "Off";
    body = "Learn a place you trust, then get an alert for anything new.";
    p = 0;
    hints = {"learn, 60 s", nullptr, nullptr, "back"};
  }
  g::ring(46, 68, 27, 5, C_SEL);
  if (p > 0) g::ring(46, 68, 27, 5, c, 255, p);
  snprintf(num, sizeof(num), "%u", blCount);
  g::textC(F_TITLE, 46, 55, num, C_TEXT);
  g::textC(F_SMALL, 46, 76, "known", C_DIM);
  g::text(F_TITLE, 90, 36, title, baselineState == BL_OFF ? C_TEXT : c);
  paragraph(F_SMALL, 91, 61, 140, 14, body, C_DIM);
}

// ------------------------------------------------------------------- radar
// Distance from the centre is signal strength; the angle is only an identity,
// derived from the address, not a bearing.
#define RADAR_R 52
static uint8_t* radarAngle = nullptr;                 // angle of every pixel, 0..255
static void radarInit() {                             // slow, so done once at start
  const int R = RADAR_R, D = 2 * R + 1;
  radarAngle = (uint8_t*)malloc(D * D);
  if (radarAngle) for (int j = 0; j < D; j++) for (int i = 0; i < D; i++)
    radarAngle[j * D + i] = (uint8_t)(int)(atan2f(j - R, i - R) * 40.7437f + 256);
}

static void drawRadar() {
  header("Radar");
  hints = {nullptr, nullptr, nullptr, "back"};
  const int R = RADAR_R, D = 2 * R + 1, cx = 64, cy = 78;
  const uint8_t* ang = radarAngle;
  uint8_t sweep = (uint8_t)((uiNow % 3200) * 256 / 3200);
  const uint16_t ground = RGB565(12, 34, 37);
  if (ang) {
    static uint16_t shade[256];                       // display colour by angle behind the sweep
    static bool shaded = false;
    if (!shaded) {
      for (int b = 0; b < 256; b++) shade[b] = g::swap(b < 80 ? g::mix(ground, C_BRAND, (80 - b) * 3 / 2) : ground);
      shaded = true;
    }
    for (int j = 0; j < D; j++) {
      int dy = j - R, ex = (int)sqrtf(R * R - dy * dy);
      uint16_t* p = g::fb + (cy - R + j) * g::W + cx - R;
      const uint8_t* an = ang + j * D;
      for (int i = R - ex; i <= R + ex; i++) p[i] = shade[(uint8_t)(sweep - an[i])];
    }
  } else g::disc(cx + 0.5f, cy + 0.5f, R + 1, ground);
  // a spider's web: spokes, and threads sagging between them
  for (int s = 0; s < 8; s++) {
    float a0 = s * 0.785398f + 0.2f, a1 = a0 + 0.785398f, am = a0 + 0.392699f;
    g::line(cx + 0.5f, cy + 0.5f, cx + cosf(a0) * R, cy + sinf(a0) * R, 1, C_BRAND, 80);
    for (int k = 1; k <= 3; k++) {
      float q = R * k / 3.0f, m = q * 0.84f;
      float mx = cx + cosf(am) * m, my = cy + sinf(am) * m;
      g::line(cx + cosf(a0) * q, cy + sinf(a0) * q, mx, my, 1, C_BRAND, k == 3 ? 170 : 95);
      g::line(mx, my, cx + cosf(a1) * q, cy + sinf(a1) * q, 1, C_BRAND, k == 3 ? 170 : 95);
    }
  }
  g::disc(cx + 0.5f, cy + 0.5f, 2.5f, C_TEXT);

  static float rad[MAX_DEVS];
  static uint16_t radId[MAX_DEVS];
  int live = 0, best = -1;
  for (int i = 0; i < MAX_DEVS; i++) {
    const Dev& d = devs[i];
    if (!liveDev(d) || !(scanMask & (1 << d.cat))) continue;
    live++;
    if (!d.ign && (best < 0 || d.rssi > devs[best].rssi)) best = i;
    float want = 6 + (R - 9) * (1 - signal01(d.rssi));
    if (radId[i] != d.id) { radId[i] = d.id; rad[i] = want; }
    rad[i] = glide(rad[i], want, 4);
    uint8_t an = macHash(d.mac) & 255;
    float t = an * 0.0245437f, x = cx + 0.5f + cosf(t) * rad[i], y = cy + 0.5f + sinf(t) * rad[i];
    float glow = 1 - (uint8_t)(sweep - an) / 255.0f;  // lights up as the sweep passes
    uint16_t c = d.ign ? C_FAINT : catColor(d.cat);
    bool th = realThreat(d);
    if (th) g::ring(x, y, 5 + (1 - glow) * 5, 1.2f, c, (int)(glow * 220));
    g::disc(x, y, th ? 3.6f : 2.6f, c, 120 + (int)(glow * 135));
  }
  uiMoving = true;

  char buf[24];
  snprintf(buf, sizeof(buf), "%d", live);
  int w = g::text(F_TITLE, 134, 32, buf, C_TEXT);
  g::text(F_SMALL, 140 + w, 39, "in range", C_DIM);
  if (best >= 0) {
    const Dev& d = devs[best];
    g::text(F_SMALL, 134, 62, "Closest", C_DIM);
    paragraph(F_BOLD, 134, 77, 98, 16, labelFor(d.cat, d.method), catColor(d.cat));
    int y = g::textW(F_BOLD, labelFor(d.cat, d.method)) > 98 ? 109 : 95;
    bars(134, y, d.rssi, catColor(d.cat));
    snprintf(buf, sizeof(buf), "%d dBm", d.rssi);
    g::text(F_SMALL, 154, y + 2, buf, C_DIM);
  } else g::text(F_SMALL, 134, 62, "Quiet out there", C_DIM);
}

// ----------------------------------------------------------------- summary
static void clearDevs() {
  memset(devs, 0, sizeof(devs));
  bannerDev = -1;
  sessionStart = millis();
}

static void drawSummary() {
  header("Sweep summary");
  hints = {nullptr, nullptr, "new sweep", "back"};
  int total = 0, threats = 0, following = 0, worst = -1, perCat[CAT_COUNT] = {};
  for (int i = 0; i < MAX_DEVS; i++) {
    const Dev& d = devs[i];
    if (!d.used) continue;
    total++;
    if (d.persist) following++;
    if (isThreat(d.cat) && d.conf >= CONF_ALERT) {
      threats++;
      perCat[d.cat]++;
      if (worst < 0 || d.peak > devs[worst].peak) worst = i;
    }
  }
  int convoy = convoyUnits();
  bool tail = following || convoy >= CONVOY_MIN;
  char buf[64];
  if (threats) snprintf(buf, sizeof(buf), "%d threat%s", threats, threats == 1 ? "" : "s");
  else strcpy(buf, tail ? "Being followed" : "Area clean");
  g::text(F_TITLE, 12, 26, buf, threats || tail ? C_BAD : C_BRAND);
  uint32_t secs = (uiNow - sessionStart) / 1000;
  if (secs < 60) snprintf(buf, sizeof(buf), "%lu s scanned, %d device%s", (unsigned long)secs, total, total == 1 ? "" : "s");
  else snprintf(buf, sizeof(buf), "%lu min scanned, %d device%s", (unsigned long)(secs / 60), total, total == 1 ? "" : "s");
  g::text(F_SMALL, 12, 48, buf, C_DIM);

  int y = 63;
  if (worst >= 0) {
    int x = 12;                                       // one pill per category
    for (int c = 0; c < CAT_COUNT; c++) {
      if (!perCat[c]) continue;
      snprintf(buf, sizeof(buf), "%d %s", perCat[c], CAT_NAME[c]);
      int w = g::textW(F_SMALL, buf) + 14;
      if (x + w > 232) break;
      g::rrect(x, y, w, 16, 8, catColor(c));
      g::text(F_SMALL, x + 7, y + 4, buf, C_INK);
      x += w + 5;
    }
    y += 22;
    snprintf(buf, sizeof(buf), "Strongest: %s, %d dBm", CAT_NAME[devs[worst].cat], devs[worst].peak);
    label(F_SMALL, 12, y, 220, buf, C_TEXT, C_BG);
    y += 15;
  }
  if (convoy >= CONVOY_MIN) snprintf(buf, sizeof(buf), "Convoy: %d units around you", convoy);
  else if (following) snprintf(buf, sizeof(buf), "%d device%s following you", following, following == 1 ? " is" : "s are");
  else strcpy(buf, "Nothing is tailing you.");
  g::text(F_SMALL, 12, y, buf, tail ? C_BAD : C_DIM);
}


// --------------------------------------------------------------- net audit
// A passive read of the Wi-Fi around you: how each access point is protected,
// and whether it would fall to a deauth attack. Pick your own network to see
// its full report. Nothing is transmitted.
static uint16_t sevColor(int s) {
  return s >= 4 ? C_BAD : s == 3 ? C_BAD : s == 2 ? C_AMBER : s == 1 ? C_DIM : C_BRAND;
}
static uint8_t auditSel[6];                           // bssid of the selected row, survives reorder
static uint8_t auditOrder[MAX_APS];

static int rankAps() {
  int n = 0, rk[MAX_APS];
  for (int i = 0; i < MAX_APS; i++) {
    auditOrder[i] = i;
    rk[i] = net::aps[i].used ? (net::aps[i].mine ? 100 : net::severity(net::aps[i]) * 10 + (net::aps[i].rssi + 100) / 10) : -1;
    n += net::aps[i].used;
  }
  for (int i = 1; i < MAX_APS; i++) {
    uint8_t v = auditOrder[i]; int j = i - 1;
    while (j >= 0 && rk[auditOrder[j]] < rk[v]) { auditOrder[j + 1] = auditOrder[j]; j--; }
    auditOrder[j + 1] = v;
  }
  return n;
}
static int32_t apKey(int i) { const uint8_t* b = net::aps[auditOrder[i]].bssid; return b[3] << 16 | b[4] << 8 | b[5]; }

static void drawAudit() {
  auditOn = true;
  header("Network audit");
  int n = rankAps();
  hints = {n ? "details" : nullptr, n ? "next" : nullptr, nullptr, "back"};
  syncSel(n, apKey);
  drawList(n, HEAD_H, [](int i, Row& r) {
    const net::Ap& a = net::aps[auditOrder[i]];
    snprintf(r.left, sizeof(r.left), "%s%s", a.mine ? "* " : "", a.hidden ? "(hidden network)" : a.ssid);
    r.dot = a.evilTwin ? C_BAD : sevColor(net::severity(a));
    r.rssi = a.rssi;
    strlcpy(r.right, a.evilTwin ? "evil twin" : net::SEC_NAME[a.sec], sizeof(r.right));
    r.rightCol = net::severity(a) >= 3 ? C_BAD : net::severity(a) == 2 ? C_AMBER : C_DIM;
  });
  if (!n) {
    spinner(120, 44, 7, C_BRAND);
    g::textC(F_BOLD, 120, 64, "Listening for networks", C_TEXT);
    g::textC(F_SMALL, 120, 84, "Nearby Wi-Fi and how it is secured", C_DIM);
  }
}

static void drawAudit1() {
  auditOn = true;
  int idx = net::findAp(auditSel);
  hints = {nullptr, nullptr, idx >= 0 && !net::aps[idx].mine ? "this is mine" : idx >= 0 ? "not mine" : nullptr, "back"};
  if (idx < 0) { header("Network"); emptyState("Lost this network", "It stopped beaconing while you looked."); return; }
  const net::Ap& a = net::aps[idx];
  header(a.hidden ? "(hidden network)" : a.ssid);

  int sv = net::severity(a);
  char buf[64];
  // grade disc on the left
  g::disc(28, 42, 15, sevColor(sv));
  g::disc(28, 42, 12, C_BG);
  const char* grade = sv >= 4 ? "!" : sv == 3 ? "D" : sv == 2 ? "C" : sv == 1 ? "B" : "A";
  g::textC(F_TITLE, 28, 31, grade, sevColor(sv));
  net::secLine(a, buf, sizeof(buf));
  label(F_BOLD, 50, 26, 182, buf, C_TEXT, C_BG);
  snprintf(buf, sizeof(buf), "ch %u   %d dBm   %d device%s seen", a.channel, a.rssi, a.clientN, a.clientN == 1 ? "" : "s");
  g::text(F_SMALL, 50, 45, buf, C_DIM);

  // the deauth verdict, the thing the user came to find out
  uint16_t dc = a.pmf == net::PMF_REQUIRED ? C_BRAND : a.sec <= net::SEC_WPA || a.pmf == net::PMF_NONE ? C_BAD : C_AMBER;
  g::line(12, 64, 228, 64, 1, C_FAINT, 120);
  g::text(F_SMALL, 12, 70, "Deauth attack", C_DIM);
  g::text(F_BOLD, 12, 83, net::deauthVerdict(a), dc);

  char w[5][40];
  int nw = net::weaknesses(a, w, 5);
  int y = 103;
  for (int i = 0; i < nw && y < g::H - 4; i++) {
    g::disc(16, y + 5, 2, sv >= 2 ? C_BAD : C_DIM);
    label(F_SMALL, 24, y, 208, w[i], sv >= 3 ? C_TEXT : C_DIM, C_BG);
    y += 14;
  }
}


// --------------------------------------------------------------- airspace
// How busy each 2.4 GHz channel is, from the frames heard while hopping, plus
// how many access points sit on it. Helps pick a clean channel for your own AP.
// The three non-overlapping channels, 1 / 6 / 11, are marked.
static void drawAirspace() {
  header("Airspace");
  hints = {nullptr, nullptr, nullptr, "back"};
  int apOn[14] = {0};
  for (auto& a : net::aps) if (a.used && a.channel >= 1 && a.channel <= 13) apOn[a.channel]++;
  float mx = 1;
  for (int c = 1; c <= 13; c++) mx = fmaxf(mx, chanLoad[c]);
  int best = 1;                                        // clearest of the non-overlapping three
  for (int c : {1, 6, 11}) if (chanLoad[c] < chanLoad[best]) best = c;

  char sub[48];
  if (mx > 1) snprintf(sub, sizeof(sub), "%d networks   clearest: channel %d", net::apCount(), best);
  else strlcpy(sub, "Listening across the band...", sizeof(sub));
  g::text(F_SMALL, 10, 24, sub, mx > 1 ? C_BRAND : C_DIM);

  static float shown[14] = {0};
  const int base = 112, top = 42, step = 17, bw = 14, x0 = 9;
  for (int c = 1; c <= 13; c++) {
    int x = x0 + (c - 1) * step;
    bool key = c == 1 || c == 6 || c == 11;
    float lv = clamp01(chanLoad[c] / mx);
    shown[c] = glide(shown[c], lv, 8, 0.004f);
    int h = (int)(shown[c] * (base - top));
    uint16_t col = lv > 0.66f ? C_BAD : lv > 0.33f ? C_AMBER : C_BRAND;
    g::rrect(x, top, bw, base - top, 3, C_SURF, 90);
    if (h > 2) g::rrect(x, base - h, bw, h, 3, col);
    for (int k = 0; k < apOn[c] && k < 5; k++) g::disc(x + bw / 2.0f, base - h - 6 - k * 5, 1.8f, C_TEXT);
    char n[3]; snprintf(n, sizeof(n), "%d", c);
    g::textC(key ? F_BOLD : F_SMALL, x + bw / 2, base + 3, n, key ? C_TEXT : C_FAINT);
  }
}

// ------------------------------------------------------------------ alerts
// A full-screen sheet that drops in over whatever is showing. Its text is kept
// here, so it can still slide away after the alert itself is over.
static struct { uint16_t bg, ink; char kicker[24], title[40], line[48], detail[MESH_TEXT_MAX + 1]; const char *a; } sheet;
static float sheetP = 0;
static uint32_t sheetFrom = 0;

static bool bannerActive() {
  return screen != SCR_TYPE && (int32_t)(bannerUntil - uiNow) > 0 &&
         (bannerAlert || bannerConvoy > 0 || bannerConv >= 0 || (bannerDev >= 0 && devs[bannerDev].used));
}

static void fillSheet() {
  sheet.kicker[0] = sheet.detail[0] = sheet.line[0] = '\0';
  sheet.ink = C_INK;
  if (bannerAlert) {
    sheet.bg = C_BAD;
    strcpy(sheet.kicker, "Your network");
    strlcpy(sheet.title, alertTitle, sizeof(sheet.title));
    strlcpy(sheet.detail, alertLine, sizeof(sheet.detail));
    sheet.a = "audit";
  } else if (bannerConvoy > 0) {
    sheet.bg = C_BAD;
    strcpy(sheet.kicker, "Possible team tail");
    strcpy(sheet.title, "Convoy");
    snprintf(sheet.line, sizeof(sheet.line), "%d units around you", bannerConvoy);
    sheet.a = "radar";
  } else if (bannerConv >= 0) {
    const mesh::Conv& c = mesh::conv(bannerConv);
    const mesh::Msg* m = mesh::message(bannerConv, 0);
    sheet.bg = bannerTeam ? C_BAD : C_BRAND;
    strcpy(sheet.kicker, bannerTeam ? "Team alert" : "New message");
    snprintf(sheet.title, sizeof(sheet.title), "%s%s", c.channel ? "# " : "", c.name);
    if (m) strlcpy(sheet.detail, m->text, sizeof(sheet.detail));
    sheet.a = "open";
  } else {
    const Dev& d = devs[bannerDev];
    const char* name = labelFor(d.cat, d.method);
    sheet.bg = catColor(d.cat);
    strcpy(sheet.kicker, d.persist ? "Following you" : d.isNew ? "New in this area" : "Detected");
    strlcpy(sheet.title, name, sizeof(sheet.title));
    snprintf(sheet.line, sizeof(sheet.line), "%d dBm, certainty %u of 4", d.rssi, d.conf);
    if (d.persist && d.hadFirstPos && d.movedM >= FOLLOW_MOVE_M)
      snprintf(sheet.detail, sizeof(sheet.detail), "Stayed with you for %d m, %u min", (int)d.movedM, d.minutes);
    else if (d.persist) snprintf(sheet.detail, sizeof(sheet.detail), "Near you in %u separate minutes", d.minutes);
    else if (d.detail[0]) strlcpy(sheet.detail, d.detail, sizeof(sheet.detail));
    else macText(sheet.detail, sizeof(sheet.detail), d.mac);
    sheet.a = "track";
  }
}

static void drawSheet() {
  bool on = bannerActive();
  if (on) { if (sheetP <= 0) sheetFrom = uiNow; fillSheet(); }
  sheetP = glide(sheetP, on ? 1 : 0, on ? 15 : 18, 0.004f);
  if (sheetP <= 0) return;
  uiAmbient = true;
  uint16_t ink = sheet.ink;
  // The alert spreads from you as a wave until it fills the screen.
  const Pt o = YOU;
  float rad = sheetP * 236;
  if (sheetP < 1) {
    g::blob(o.x, o.y, rad + 34, sheet.bg, 60);
    g::blob(o.x, o.y, rad + 16, sheet.bg, 120);
    g::blob(o.x, o.y, rad, sheet.bg);
  } else g::fill(0, 0, g::W, g::H, sheet.bg);
  if (sheetP < 0.55f) return;
  int al = (int)(clamp01((sheetP - 0.55f) / 0.3f) * 255);
  for (int k = 0; k < 3; k++) {                       // slow waves keep running underneath
    float p = ((uiNow - sheetFrom) % 2400) / 2400.0f + k / 3.0f;
    if (p >= 1) p -= 1;
    g::ring(o.x, o.y, 10 + p * 120, 2.5f, ink, (int)((1 - p) * 60) * al / 255);
  }
  g::disc(o.x, o.y, 7.5f, ink, al);
  g::disc(o.x, o.y, 2.6f, sheet.bg, al);
  g::text(F_BOLD, 13, 12, sheet.kicker, ink, al);
  bool fits = g::textW(F_TITLE, sheet.title) <= 220;
  label(fits ? F_TITLE : F_BOLD, 12, fits ? 34 : 38, 220, sheet.title, ink, sheet.bg, al);
  if (al < 250) return;
  int ty = 64;
  if (sheet.line[0]) { g::text(F_BODY, 13, ty, sheet.line, ink); ty += 18; }
  if (sheet.line[0]) label(F_SMALL, 13, ty, 180, sheet.detail, ink, sheet.bg);
  else paragraph(F_BODY, 13, ty, 184, 16, sheet.detail, ink, 3);
  // buttons, and how long it stays
  int x = 12 + g::text(F_SMALL, 12, 117, "A", ink) + 4;
  x += g::text(F_SMALL, x, 117, sheet.a, ink, 190) + 14;
  x += g::text(F_SMALL, x, 117, "B", ink) + 4;
  g::text(F_SMALL, x, 117, "dismiss", ink, 190);
  if (on && bannerUntil > sheetFrom)
    g::rrect(0, 132, 240.0f * (bannerUntil - uiNow) / (bannerUntil - sheetFrom), 3, 1, ink, 150);
}

// ------------------------------------------------------------------- frame
static void applyTransition() {
  if (!transDir) return;
  float t = (uiNow - transAt) / (float)TRANS_MS;
  if (t >= 1) { transDir = 0; return; }
  uiMoving = true;
  t = easeOut(t);
  // One screen is drawn over the other like a cloth; its edge is a thread that
  // bows while it is pulled. The lower screen trails at a third of the speed.
  float base = g::W * (transDir > 0 ? 1 - t : t), bow = 34 * sinf(t * 3.14159f) * (transDir > 0 ? -1 : 1);
  auto edgeAt = [&](int y) {
    float q = (float)(y - HEAD_H) / (g::H - HEAD_H);
    return base + bow * (4 * q * (1 - q) - 0.35f);
  };
  for (int y = HEAD_H; y < g::H; y++) {
    int dx = constrain((int)edgeAt(y), 0, g::W), under = (g::W - dx) * 3 / 10;
    uint16_t *n = g::fb + y * g::W, *p = prevFb + y * g::W;
    if (transDir > 0) { memmove(n + dx, n, (g::W - dx) * 2); memcpy(n, p + under, dx * 2); }
    else { memmove(n, n + under, dx * 2); memcpy(n + dx, p, (g::W - dx) * 2); }
  }
  for (int y = HEAD_H; y < g::H; y += 6) g::line(edgeAt(y), y, edgeAt(y + 6), y + 6, 2, C_BRAND);
}

#include "games.h"

static void drawFrame(uint32_t now) {
  uiDt = uiNow ? fminf((now - uiNow) / 1000.0f, 0.1f) : 0;
  uiNow = now;
  uiMoving = uiAmbient = false;
  { bool keep = snap; snap = false; pressP = glide(pressP, holdA ? 1 : 0, 40, 0.05f); snap = keep; }
  g::noclip();
  g::fill(0, 0, g::W, g::H, C_BG);
  switch (screen) {
    case SCR_DETECT:   drawDetect(); break;
    case SCR_MENU:     drawMenu(); break;
    case SCR_MESH:     drawMesh(); break;
    case SCR_THREAD:   drawThread(); break;
    case SCR_COMPOSE:  drawCompose(); break;
    case SCR_TYPE:     drawType(); break;
    case SCR_SETTINGS: drawSettings(); break;
    case SCR_GROUP:    drawGroup(); break;
    case SCR_PICK:     drawPick(); break;
    case SCR_FILTER:   drawFilter(); break;
    case SCR_FIND:     drawFind(); break;
    case SCR_TRACK:    drawTrack(); break;
    case SCR_BASELINE: drawBaseline(); break;
    case SCR_RADAR:    drawRadar(); break;
    case SCR_SUMMARY:  drawSummary(); break;
    case SCR_AUDIT:    drawAudit(); break;
    case SCR_AUDIT1:   drawAudit1(); break;
    case SCR_AIRSPACE: drawAirspace(); break;
    case SCR_GAMES:    drawGames(); break;
    case SCR_DASH:     drawDash(); break;
    case SCR_SNAKE:    drawSnake(); break;
    case SCR_BREAKOUT: drawBreakout(); break;
    case SCR_DODGE:    drawDodge(); break;
    case SCR_PONG:     drawPong(); break;
  }
  g::noclip();
  snap = false;
  applyTransition();
  drawHints();
  drawToast();
  drawSheet();
}

// Boot splash. p runs 0..1.
static void drawSplash(float p) {
  g::noclip();
  g::fill(0, 0, g::W, g::H, C_BG);
  float in = easeOut(p * 2.2f), tx = easeOut(p * 2.2f - 0.35f);
  for (int k = 0; k < 3; k++) {
    float q = p * 1.5f - k * 0.22f;
    if (q > 0 && q < 1) g::ring(48, 62, 20 + easeOut(q) * 95, 1.6f, C_BRAND, (int)((1 - q) * 130));
  }
  float s = 17 * in;
  g::rrect(48 - s, 62 - s, 2 * s, 2 * s, 9 * in, C_BRAND);
  if (in > 0.6f) {                                    // an M drawn as a mesh of nodes
    static const float P[5][2] = {{-9, 8}, {-9, -7}, {0, 3}, {9, -7}, {9, 8}};
    int a = (int)((in - 0.6f) * 637);
    for (int i = 0; i < 4; i++) g::line(48 + P[i][0], 62 + P[i][1], 48 + P[i + 1][0], 62 + P[i + 1][1], 2.6f, C_INK, a);
    for (auto& q : P) g::disc(48 + q[0], 62 + q[1], 3, C_INK, a);
  }
  int a = (int)(clamp01(tx) * 255), x = 78 + (int)((1 - tx) * 16);
  int w = g::text(F_TITLE, x, 49, "Mesh", C_TEXT, a);
  g::text(F_TITLE, x + w, 49, "Watch", C_BRAND, a);
  g::text(F_SMALL, x + 1, 72, "Version " FW_VERSION, C_DIM, a);
}

// ------------------------------------------------------------------- input
static void handleInput(const Input& in) {
  static uint32_t lastRepeat = 0;
  holdA = in.aMs; holdB = in.bMs;
  if (in.a || in.b || in.aHold || in.bHold) {
    lastInput = millis();
    if (bannerActive()) {                             // the press belongs to the alert
      int dev = bannerConvoy > 0 || bannerConv >= 0 ? -1 : bannerDev, cv = bannerConvoy > 0 ? -1 : bannerConv;
      bool convoy = bannerConvoy > 0, alert = bannerAlert;
      bannerUntil = uiNow; bannerConvoy = 0; bannerAlert = false;
      if (!in.a) return;
      if (alert) { if (screen != SCR_AUDIT) openScreen(SCR_AUDIT); }
      else if (convoy) { if (screen != SCR_RADAR) openScreen(SCR_RADAR); }
      else if (cv >= 0) { curConv = cv; if (screen != SCR_THREAD) openScreen(SCR_THREAD); }
      else if (dev >= 0) openTrack(dev);
      return;
    }
  }
  bool a = in.a, b = in.b;
  if (in.bHold && screen != SCR_TYPE && screen != SCR_DETECT) { back(); return; }

  switch (screen) {
    case SCR_DETECT:
      if (a) { muted = !muted; if (!muted) M5.Speaker.tone(1500, 50); toast(muted ? "Sound off" : "Sound on"); }
      if (b) openScreen(SCR_MENU);
      if (in.bHold) openScreen(SCR_MESH);
      break;

    case SCR_MENU:
      if (b) nextSel(MN_COUNT, rowKey);
      if (a) {
        static const Screen TO[MN_COUNT] = {SCR_MESH, SCR_RADAR, SCR_FIND, SCR_SUMMARY, SCR_BASELINE, SCR_AUDIT, SCR_AIRSPACE, SCR_GAMES, SCR_FILTER, SCR_SETTINGS};
        openScreen(TO[sel]);
      }
      break;

    case SCR_FILTER:
      if (b) nextSel(CAT_COUNT + 1, rowKey);
      if (a) toggleScan(sel);
      break;

    case SCR_MESH: {
      int n = mesh::order(convOrder);
      syncSel(n, convKey);
      if (b) nextSel(n, convKey);
      if (a && n) { int c = convOrder[sel]; openScreen(SCR_THREAD); curConv = c; }
      else if (a && !mesh::hasRadio()) openScreen(SCR_PICK);
      break;
    }

    case SCR_THREAD:
      if (b) threadTarget = threadTop ? 0 : threadTarget + 70;
      if (a) { if (mesh::state() == mesh::READY) openScreen(SCR_COMPOSE); else toast("Radio is offline"); }
      break;

    case SCR_COMPOSE:
      if (b) nextSel(CANNED_COUNT, rowKey);
      if (a) {
        if (sel == 0) startTyping(TYPE_MSG);
        else if (mesh::send(curConv, CANNED[sel])) back();
        else toast("Radio is offline");
      }
      break;

    case SCR_TYPE: {
      const char* set = typingPin ? CHARS_PIN : CHARS_TEXT;
      int n = strlen(set);
      if (b) charIdx = (charIdx + 1) % n;
      if (in.bMs > HOLD_MS && millis() - lastRepeat > 75) { lastRepeat = millis(); charIdx = (charIdx + 1) % n; }
      if (in.aHold && typedLen) typed[--typedLen] = '\0';
      if (a) {
        char ch = set[charIdx];
        if (ch == '\x01') finishTyping(true);
        else if (ch == '\x02') finishTyping(false);
        else if (typedLen < (typingPin ? 6 : MESH_TEXT_MAX)) {
          typed[typedLen++] = ch; typed[typedLen] = '\0';
          if (typingPin && typedLen == 6) charIdx = 10;   // code complete: go to Save
        }
      }
      break;
    }

    case SCR_SETTINGS:
      if (b) nextSel(GROUP_COUNT, rowKey);
      if (a) { curGroup = sel; openScreen(SCR_GROUP); }
      break;

    case SCR_GROUP: {
      const Group& gr = GROUPS[curGroup];
      if (b) nextSel(gr.n, rowKey);
      if (a) changeSetting(gr.item[sel]);
      if (in.aHold && gr.item[sel] == ST_RADIO && mesh::hasRadio()) { mesh::forget(); toast("Radio forgotten"); }
      break;
    }

    case SCR_PICK: {
      int n = mesh::radios(pickList, 6);
      syncSel(n, pickKey);
      if (b) nextSel(n, pickKey);
      if (a && n) { mesh::choose(pickList[sel].slot); back(); toast("Connecting"); }
      break;
    }

    case SCR_FIND: {
      int n = rankDevs();
      syncSel(n, devKey);
      if (b) nextSel(n, devKey);
      if (in.aHold && n) {                            // silence or unsilence this device
        Dev& d = devs[devOrder[sel]];
        ignToggle(macHash(d.mac));
        d.ign = ignored(macHash(d.mac));
        toast(d.ign ? "Silenced" : "Alerts back on");
      } else if (a && n) openTrack(devOrder[sel]);
      break;
    }

    case SCR_TRACK:
      if (a) { muted = !muted; toast(muted ? "Sound off" : "Sound on"); }
      break;

    case SCR_SUMMARY:
      if (in.aHold) { clearDevs(); toast("New sweep started"); }
      break;

    case SCR_BASELINE:
      if (a) {
        if (baselineState == BL_OFF) { blCount = 0; baselineState = BL_LEARNING; blLearnUntil = millis() + BL_LEARN_MS; }
        else if (baselineState == BL_LEARNING) baselineState = BL_ACTIVE;
        else { baselineState = BL_OFF; blCount = 0; }
      }
      break;

    case SCR_RADAR: break;
    case SCR_AIRSPACE: break;

    case SCR_GAMES:
      if (b) gamePick = (gamePick + 1) % GAME_COUNT;
      if (a) gameStart(gamePick);
      break;

    case SCR_DASH:
      if (a) { if (dashDead) dashReset(); else dashReq = true; }
      break;

    case SCR_SNAKE:
      if (snDead) { if (a) snakeReset(); }
      else if (a) snTurn = -1;
      else if (b) snTurn = 1;
      break;

    case SCR_BREAKOUT:
      if (bkDead) { if (a) brickReset(); }
      else { if (a) bkTgt -= 26; if (b) bkTgt += 26; }
      break;

    case SCR_DODGE:
      if (dgDead) { if (a) dodgeReset(); }
      else { if (a) dgTgt -= 26; if (b) dgTgt += 26; }
      break;

    case SCR_PONG:
      if (pgDead) { if (a) pongReset(); }
      else { if (a) pgTgt -= 22; if (b) pgTgt += 22; }
      break;

    case SCR_AUDIT: {
      int n = rankAps();
      syncSel(n, apKey);
      if (b) nextSel(n, apKey);
      if (a && n) { memcpy(auditSel, net::aps[auditOrder[sel]].bssid, 6); openScreen(SCR_AUDIT1); }
      break;
    }

    case SCR_AUDIT1: {
      int idx = net::findAp(auditSel);
      if (in.aHold && idx >= 0) {
        bool on = !net::aps[idx].mine;
        net::setMine(net::aps[idx], on);
        if (on) {
          uiPrefs.putBytes("mybss", net::aps[idx].bssid, 6);
          uiPrefs.putString("myssid", net::aps[idx].ssid);
          uiPrefs.putUChar("mysec", net::aps[idx].sec);
          uiPrefs.putUChar("mypmf", net::aps[idx].pmf);
          uiPrefs.putBool("mywps", net::aps[idx].wps);
        } else {
          uiPrefs.remove("mybss");
        }
        toast(on ? "Watching your network" : "Stopped watching");
      }
      break;
    }
  }
}
