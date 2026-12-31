// Small anti-aliased software renderer for a 240x135 RGB565 framebuffer.
//
// It writes straight into the sprite buffer, so it is fast, has no dependency
// on the display library, and compiles unchanged on a PC (see firmware/sim).
// Shapes take float coordinates: things that move glide between pixels.
#pragma once
#include <stdint.h>
#include <math.h>
#include <string.h>

namespace g {

static const int W = 240, H = 135;

struct Glyph { uint16_t off; uint8_t w, h; int8_t ox, oy; uint16_t adv; };   // adv in 1/16 px
struct Font  { const uint8_t* bits; const Glyph* glyphs; uint8_t first, last, cap; };

// Pixels are stored byte-swapped, the order the display wants them in.
static uint16_t* fb = nullptr;
static int cx0 = 0, cy0 = 0, cx1 = W, cy1 = H;

static inline uint16_t swap(uint16_t c) { return (uint16_t)((c << 8) | (c >> 8)); }

// a: 0..255 coverage/opacity of c over bg
static inline uint16_t mix(uint16_t bg, uint16_t c, int a) {
  uint32_t k = (uint32_t)(a + 4) >> 3;               // 0..32
  uint32_t b = (bg | ((uint32_t)bg << 16)) & 0x07E0F81F;
  uint32_t f = (c | ((uint32_t)c << 16)) & 0x07E0F81F;
  uint32_t r = ((b * (32 - k) + f * k) >> 5) & 0x07E0F81F;
  return (uint16_t)(r | (r >> 16));
}

static inline void px(int x, int y, uint16_t c, int a) {
  if (a <= 3 || x < cx0 || x >= cx1 || y < cy0 || y >= cy1) return;
  uint16_t* p = fb + y * W + x;
  *p = a >= 252 ? swap(c) : swap(mix(swap(*p), c, a));
}

static inline void span(int x0, int x1, int y, uint16_t c, int a) {
  if (y < cy0 || y >= cy1 || a <= 3) return;
  if (x0 < cx0) x0 = cx0;
  if (x1 > cx1) x1 = cx1;
  uint16_t* p = fb + y * W + x0;
  if (a >= 252) { uint16_t s = swap(c); for (int x = x0; x < x1; x++) *p++ = s; }
  else for (int x = x0; x < x1; x++, p++) *p = swap(mix(swap(*p), c, a));
}

static inline void clip(int x, int y, int w, int h) {
  cx0 = x < 0 ? 0 : x; cy0 = y < 0 ? 0 : y;
  cx1 = x + w > W ? W : x + w; cy1 = y + h > H ? H : y + h;
}
static inline void noclip() { cx0 = cy0 = 0; cx1 = W; cy1 = H; }

static inline void fill(int x, int y, int w, int h, uint16_t c, int a = 255) {
  for (int j = 0; j < h; j++) span(x, x + w, y + j, c, a);
}

static inline float cover(float sd) { return sd <= -0.5f ? 1.0f : sd >= 0.5f ? 0.0f : 0.5f - sd; }

// Rounded rectangle; with r = w/2 = h/2 it is a circle.
static void rrect(float x, float y, float w, float h, float r, uint16_t c, int a = 255) {
  if (w <= 0 || h <= 0) return;
  if (r > w / 2) r = w / 2;
  if (r > h / 2) r = h / 2;
  float mx = x + w / 2, my = y + h / 2, hx = w / 2 - r, hy = h / 2 - r;
  int xa = (int)floorf(x), xb = (int)ceilf(x + w), ya = (int)floorf(y), yb = (int)ceilf(y + h);
  if (ya < cy0) ya = cy0;
  if (yb > cy1) yb = cy1;
  int ia = (int)ceilf(mx - hx), ib = (int)floorf(mx + hx);   // columns with no corner
  for (int j = ya; j < yb; j++) {
    float qy = fabsf(j + 0.5f - my) - hy;
    if (ib > ia) span(ia, ib, j, c, (int)(cover(qy - r) * a));
    for (int side = 0; side < 2; side++) {
      int s = side ? (ib > ia ? ib : ia) : xa, e = side ? xb : ia;
      for (int i = s; i < e; i++) {
        float qx = fabsf(i + 0.5f - mx) - hx, d;
        if (qx <= 0) d = qy - r;
        else if (qy <= 0) d = qx - r;
        else d = sqrtf(qx * qx + qy * qy) - r;
        px(i, j, c, (int)(cover(d) * a));
      }
    }
  }
}

// Filled circle: solid spans, with only the rim blended pixel by pixel.
static void disc(float x, float y, float r, uint16_t c, int a = 255) {
  if (r <= 0) return;
  int ya = (int)floorf(y - r - 0.5f), yb = (int)ceilf(y + r + 0.5f);
  if (ya < cy0) ya = cy0;
  if (yb > cy1) yb = cy1;
  float ro = r + 0.5f, ri = r - 0.5f;
  for (int j = ya; j < yb; j++) {
    float dy = j + 0.5f - y, d2 = dy * dy, qo = ro * ro - d2;
    if (qo <= 0) continue;
    float ho = sqrtf(qo);
    int xa = (int)floorf(x - ho), xb = (int)ceilf(x + ho), ia = xb, ib = xb;
    if (ri > 0 && ri * ri > d2) {
      float hi = sqrtf(ri * ri - d2);
      ia = (int)ceilf(x - hi - 0.5f); ib = (int)floorf(x + hi + 0.5f);
      if (ib > ia) span(ia, ib, j, c, a); else ia = ib = xb;
    }
    for (int i = xa; i < xb; i++) {
      if (i == ia && ib > ia) { i = ib - 1; continue; }
      float dx = i + 0.5f - x;
      px(i, j, c, (int)(cover(sqrtf(dx * dx + d2) - r) * a));
    }
  }
}

// A large filled circle, drawn as spans: much faster than disc() at this size.
static void blob(float x, float y, float r, uint16_t c, int a = 255) {
  for (int j = cy0; j < cy1; j++) {
    float dy = j + 0.5f - y, q = r * r - dy * dy;
    if (q <= 0) continue;
    float h = sqrtf(q), l = x - h, e = x + h;
    int il = (int)ceilf(l), ie = (int)floorf(e);
    if (ie < il) continue;
    span(il, ie, j, c, a);
    px(il - 1, j, c, (int)((il - l) * a));
    px(ie, j, c, (int)((e - ie) * a));
  }
}

// Circle outline, or the part of it from the top, clockwise, up to frac 0..1.
static void ring(float x, float y, float r, float t, uint16_t c, int a = 255, float frac = 1.0f) {
  float o = r + t / 2 + 1, in = r - t / 2 - 1;
  int ya = (int)floorf(y - o), yb = (int)ceilf(y + o);
  for (int j = ya; j < yb; j++) {
    if (j < cy0 || j >= cy1) continue;
    float dy = j + 0.5f - y, q = o * o - dy * dy;
    if (q <= 0) continue;
    int ex = (int)ceilf(sqrtf(q));
    float qi = in > 0 ? in * in - dy * dy : -1;
    int ix = qi > 0 ? (int)floorf(sqrtf(qi)) - 1 : -1;      // hollow middle, skipped
    for (int i = (int)x - ex; i <= (int)x + ex; i++) {
      float dx = i + 0.5f - x;
      if (ix > 0 && fabsf(dx) < ix) { i = (int)x + ix - 1; ix = -1; continue; }
      if (frac < 1.0f) {
        float ang = atan2f(dx, -dy) / 6.28318f;
        if (ang < 0) ang += 1;
        if (ang > frac) continue;
      }
      px(i, j, c, (int)(cover(fabsf(sqrtf(dx * dx + dy * dy) - r) - t / 2) * a));
    }
  }
}

// Round-ended line of thickness t. Each row only visits the pixels near the line.
static void line(float x0, float y0, float x1, float y1, float t, uint16_t c, int a = 255) {
  float r = t / 2, dx = x1 - x0, dy = y1 - y0, l2 = dx * dx + dy * dy;
  if (l2 < 0.01f) { disc(x0, y0, r, c, a); return; }
  float len = sqrtf(l2), inv = 1 / len, ux = dx * inv, uy = dy * inv, m = r + 0.5f;
  int xa = (int)floorf(fminf(x0, x1) - m), xb = (int)ceilf(fmaxf(x0, x1) + m);
  int ya = (int)floorf(fminf(y0, y1) - m), yb = (int)ceilf(fmaxf(y0, y1) + m);
  if (xa < cx0) xa = cx0;
  if (xb > cx1) xb = cx1;
  if (ya < cy0) ya = cy0;
  if (yb > cy1) yb = cy1;
  bool steep = fabsf(uy) > 0.02f;
  float slope = steep ? dx / dy : 0, half = steep ? m / fabsf(uy) : 0;
  for (int j = ya; j < yb; j++) {
    float vy = j + 0.5f - y0;
    int s = xa, e = xb;
    if (steep) {                                      // where the endless line crosses this row
      float mid = x0 + vy * slope;
      int l = (int)floorf(mid - half - 0.5f), h = (int)ceilf(mid + half + 0.5f);
      if (l > s) s = l;
      if (h < e) e = h;
    }
    for (int i = s; i < e; i++) {
      float vx = i + 0.5f - x0, u = vx * ux + vy * uy, d;
      if (u < 0) d = sqrtf(vx * vx + vy * vy);
      else if (u > len) { float ex = i + 0.5f - x1, ey = j + 0.5f - y1; d = sqrtf(ex * ex + ey * ey); }
      else d = fabsf(vx * uy - vy * ux);
      if (d < m) px(i, j, c, (int)(cover(d - r) * a));
    }
  }
}

static inline const Glyph* glyph(const Font& f, char ch) {
  uint8_t u = (uint8_t)ch;
  if (u < f.first || u > f.last) u = f.first;
  return &f.glyphs[u - f.first];
}

static int textW(const Font& f, const char* s) {
  int w = 0;
  for (; *s; s++) w += glyph(f, *s)->adv;
  return (w + 8) >> 4;
}

// y is the top of the capitals. Returns the advance in pixels.
static int text(const Font& f, int x, int y, const char* s, uint16_t c, int a = 255) {
  int pen = x * 16;
  for (; *s; s++) {
    const Glyph* gl = glyph(f, *s);
    int gx = ((pen + 8) >> 4) + gl->ox, gy = y + gl->oy;
    pen += gl->adv;
    if (gx >= cx1 || gx + gl->w <= cx0 || gy >= cy1 || gy + gl->h <= cy0) continue;
    const uint8_t* row = f.bits + gl->off;
    int stride = (gl->w + 1) / 2;
    for (int j = 0; j < gl->h; j++, row += stride)
      for (int i = 0; i < gl->w; i++) {
        int v = (i & 1) ? row[i >> 1] & 15 : row[i >> 1] >> 4;
        if (v) px(gx + i, gy + j, c, v * 17 * a / 255);
      }
  }
  return ((pen + 8) >> 4) - x;
}

static inline void textC(const Font& f, int x, int y, const char* s, uint16_t c, int a = 255) {
  text(f, x - textW(f, s) / 2, y, s, c, a);
}
static inline int textR(const Font& f, int x, int y, const char* s, uint16_t c, int a = 255) {
  int w = textW(f, s);
  text(f, x - w, y, s, c, a);
  return w;
}

}  // namespace g
