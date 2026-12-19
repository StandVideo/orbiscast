#ifndef ORBISCAST_XMB_GFX_H
#define ORBISCAST_XMB_GFX_H

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#pragma GCC diagnostic ignored "-Wdouble-promotion"
#endif
#include "stb_truetype.h"
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

#define XMB_W 1920
#define XMB_H 1080

static inline uint32_t xmb_argb(uint8_t a, uint8_t r, uint8_t g, uint8_t b) {
  return ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

static inline uint32_t xmb_rgb(uint8_t r, uint8_t g, uint8_t b) {
  return 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

static inline float xmb_clampf(float v, float lo, float hi) {
  return v < lo ? lo : (v > hi ? hi : v);
}

static inline void xmb_blend_px(uint32_t *dst, uint8_t sr, uint8_t sg, uint8_t sb, uint8_t sa) {
  if (sa == 0) return;
  if (sa == 255) {
    *dst = xmb_rgb(sr, sg, sb);
    return;
  }
  uint32_t d = *dst;
  uint32_t dr = (d >> 16) & 0xFFu;
  uint32_t dg = (d >> 8) & 0xFFu;
  uint32_t db = d & 0xFFu;
  uint32_t ia = 255u - sa;
  uint32_t or_ = (sr * sa + dr * ia + 127u) / 255u;
  uint32_t og = (sg * sa + dg * ia + 127u) / 255u;
  uint32_t ob = (sb * sa + db * ia + 127u) / 255u;
  *dst = 0xFF000000u | (or_ << 16) | (og << 8) | ob;
}

static inline void xmb_plot_aa(uint32_t *fb, int x, int y, uint32_t col, float cov) {
  if ((unsigned)x >= XMB_W || (unsigned)y >= XMB_H || cov <= 0.002f) return;
  if (cov > 1.0f) cov = 1.0f;
  uint8_t a = (uint8_t)(((col >> 24) & 0xFFu) * cov + 0.5f);
  xmb_blend_px(&fb[y * XMB_W + x], (uint8_t)((col >> 16) & 0xFFu),
               (uint8_t)((col >> 8) & 0xFFu), (uint8_t)(col & 0xFFu), a);
}

/* Signed distance to rounded rectangle centered at (cx, cy) with half-extents (hx, hy) */
static inline float xmb_sdf_rrect(float px, float py, float cx, float cy, float hx, float hy, float r) {
  float qx = fabsf(px - cx) - (hx - r);
  float qy = fabsf(py - cy) - (hy - r);
  float ox = qx > 0.0f ? qx : 0.0f;
  float oy = qy > 0.0f ? qy : 0.0f;
  float m = qx > qy ? qx : qy;
  return sqrtf(ox * ox + oy * oy) + (m < 0.0f ? m : 0.0f) - r;
}

/* Anti-aliased rounded rectangle fill + optional inset stroke */
static void xmb_aa_rrect(uint32_t *fb, float x, float y, float w, float h, float r,
                         uint32_t fill, float border_w, uint32_t border_col) {
  if (w <= 0.0f || h <= 0.0f) return;
  if (r > w * 0.5f) r = w * 0.5f;
  if (r > h * 0.5f) r = h * 0.5f;
  int x0 = (int)floorf(x - 1.0f);
  int y0 = (int)floorf(y - 1.0f);
  int x1 = (int)ceilf(x + w + 1.0f);
  int y1 = (int)ceilf(y + h + 1.0f);
  if (x0 < 0) x0 = 0;
  if (y0 < 0) y0 = 0;
  if (x1 > XMB_W) x1 = XMB_W;
  if (y1 > XMB_H) y1 = XMB_H;

  float cx = x + w * 0.5f;
  float cy = y + h * 0.5f;
  float hx = w * 0.5f;
  float hy = h * 0.5f;

  uint8_t fa = (uint8_t)((fill >> 24) & 0xFFu);
  uint8_t fr = (uint8_t)((fill >> 16) & 0xFFu);
  uint8_t fg = (uint8_t)((fill >> 8) & 0xFFu);
  uint8_t fbl = (uint8_t)(fill & 0xFFu);

  uint8_t ba = (uint8_t)((border_col >> 24) & 0xFFu);
  uint8_t br = (uint8_t)((border_col >> 16) & 0xFFu);
  uint8_t bg = (uint8_t)((border_col >> 8) & 0xFFu);
  uint8_t bbl = (uint8_t)(border_col & 0xFFu);

  /* Fast inner span bounds where sdf < -border_w - 1 */
  int ix0 = (int)ceilf(x + r + border_w + 1.0f);
  int ix1 = (int)floorf(x + w - r - border_w - 1.0f);
  int iy0 = (int)ceilf(y + border_w + 1.0f);
  int iy1 = (int)floorf(y + h - border_w - 1.0f);

  for (int py = y0; py < y1; py++) {
    uint32_t *row = &fb[py * XMB_W];
    float fy = (float)py + 0.5f;
    int fast_y = (py >= iy0 && py < iy1 && ix0 < ix1);
    for (int px = x0; px < x1; px++) {
      if (fast_y && px == ix0) {
        if (fa == 255) {
          uint32_t solid = xmb_rgb(fr, fg, fbl);
          for (int k = ix0; k < ix1; k++) row[k] = solid;
        } else if (fa > 0) {
          for (int k = ix0; k < ix1; k++) xmb_blend_px(&row[k], fr, fg, fbl, fa);
        }
        px = ix1 - 1;
        continue;
      }
      float d = xmb_sdf_rrect((float)px + 0.5f, fy, cx, cy, hx, hy, r);
      if (d > 1.0f) continue;
      if (fa > 0) {
        float fcov = xmb_clampf(0.5f - d, 0.0f, 1.0f);
        if (fcov > 0.002f) {
          xmb_blend_px(&row[px], fr, fg, fbl, (uint8_t)(fa * fcov + 0.5f));
        }
      }
      if (border_w > 0.0f && ba > 0 && d > -border_w - 1.0f) {
        float outer = xmb_clampf(0.5f - d, 0.0f, 1.0f);
        float inner = xmb_clampf(0.5f - (d + border_w), 0.0f, 1.0f);
        float bcov = outer - inner;
        if (bcov > 0.002f) {
          xmb_blend_px(&row[px], br, bg, bbl, (uint8_t)(ba * bcov + 0.5f));
        }
      }
    }
  }
}

/* Anti-aliased filled circle */
static void xmb_aa_disc(uint32_t *fb, float cx, float cy, float r, uint32_t col) {
  int x0 = (int)floorf(cx - r - 1.0f);
  int y0 = (int)floorf(cy - r - 1.0f);
  int x1 = (int)ceilf(cx + r + 1.0f);
  int y1 = (int)ceilf(cy + r + 1.0f);
  if (x0 < 0) x0 = 0;
  if (y0 < 0) y0 = 0;
  if (x1 > XMB_W) x1 = XMB_W;
  if (y1 > XMB_H) y1 = XMB_H;
  for (int y = y0; y < y1; y++) {
    float dy = (float)y + 0.5f - cy;
    for (int x = x0; x < x1; x++) {
      float dx = (float)x + 0.5f - cx;
      float d = sqrtf(dx * dx + dy * dy) - r;
      if (d < 1.0f) xmb_plot_aa(fb, x, y, col, 0.5f - d);
    }
  }
}

/* Anti-aliased ring (circle stroke) */
static void xmb_aa_ring(uint32_t *fb, float cx, float cy, float r, float sw, uint32_t col) {
  float half = sw * 0.5f;
  int x0 = (int)floorf(cx - r - half - 1.5f);
  int y0 = (int)floorf(cy - r - half - 1.5f);
  int x1 = (int)ceilf(cx + r + half + 1.5f);
  int y1 = (int)ceilf(cy + r + half + 1.5f);
  if (x0 < 0) x0 = 0;
  if (y0 < 0) y0 = 0;
  if (x1 > XMB_W) x1 = XMB_W;
  if (y1 > XMB_H) y1 = XMB_H;
  for (int y = y0; y < y1; y++) {
    float dy = (float)y + 0.5f - cy;
    for (int x = x0; x < x1; x++) {
      float dx = (float)x + 0.5f - cx;
      float d = fabsf(sqrtf(dx * dx + dy * dy) - r) - half;
      if (d < 1.0f) xmb_plot_aa(fb, x, y, col, 0.5f - d);
    }
  }
}

/* Anti-aliased round-capped line segment (capsule SDF) */
static void xmb_aa_seg(uint32_t *fb, float x0, float y0, float x1, float y1, float sw, uint32_t col) {
  float half = sw * 0.5f;
  float minx = (x0 < x1 ? x0 : x1) - half - 1.5f;
  float maxx = (x0 > x1 ? x0 : x1) + half + 1.5f;
  float miny = (y0 < y1 ? y0 : y1) - half - 1.5f;
  float maxy = (y0 > y1 ? y0 : y1) + half + 1.5f;
  int ix0 = (int)floorf(minx), ix1 = (int)ceilf(maxx);
  int iy0 = (int)floorf(miny), iy1 = (int)ceilf(maxy);
  if (ix0 < 0) ix0 = 0;
  if (iy0 < 0) iy0 = 0;
  if (ix1 > XMB_W) ix1 = XMB_W;
  if (iy1 > XMB_H) iy1 = XMB_H;
  float vx = x1 - x0, vy = y1 - y0;
  float len2 = vx * vx + vy * vy;
  for (int y = iy0; y < iy1; y++) {
    float py = (float)y + 0.5f - y0;
    for (int x = ix0; x < ix1; x++) {
      float px = (float)x + 0.5f - x0;
      float h = len2 > 1e-6f ? xmb_clampf((px * vx + py * vy) / len2, 0.0f, 1.0f) : 0.0f;
      float dx = px - vx * h;
      float dy = py - vy * h;
      float d = sqrtf(dx * dx + dy * dy) - half;
      if (d < 1.0f) xmb_plot_aa(fb, x, y, col, 0.5f - d);
    }
  }
}

/* Anti-aliased circular arc (angles in radians, standard screen coords: 0=right, -PI/2=up) */
static void xmb_aa_arc(uint32_t *fb, float cx, float cy, float r, float a0, float a1, float sw, uint32_t col) {
  int steps = (int)(fabsf(a1 - a0) * r * 0.6f) + 12;
  if (steps > 64) steps = 64;
  float px = cx + cosf(a0) * r;
  float py = cy + sinf(a0) * r;
  for (int i = 1; i <= steps; i++) {
    float t = (float)i / (float)steps;
    float a = a0 + (a1 - a0) * t;
    float nx = cx + cosf(a) * r;
    float ny = cy + sinf(a) * r;
    xmb_aa_seg(fb, px, py, nx, ny, sw, col);
    px = nx;
    py = ny;
  }
}

/* Analytical anti-aliased tilted elliptical half-arc (zero segment-joint artifacts).
 * front_half=0 draws upper/back arc (ly < 0 in unrotated ellipse), front_half=1 draws lower/front arc (ly >= 0). */
static void xmb_aa_orbit_half(uint32_t *fb, float cx, float cy, float rx, float ry,
                              float rot_deg, float sw, uint32_t col, int front_half) {
  float rad = rot_deg * 3.14159265f / 180.0f;
  float cs = cosf(rad), sn = sinf(rad);
  float half = sw * 0.5f;
  float inv_rx2 = 1.0f / (rx * rx);
  float inv_ry2 = 1.0f / (ry * ry);
  float bound = (rx > ry ? rx : ry) + half + 2.0f;
  int x0 = (int)floorf(cx - bound), x1 = (int)ceilf(cx + bound);
  int y0 = (int)floorf(cy - bound), y1 = (int)ceilf(cy + bound);
  if (x0 < 0) x0 = 0;
  if (y0 < 0) y0 = 0;
  if (x1 > XMB_W) x1 = XMB_W;
  if (y1 > XMB_H) y1 = XMB_H;
  for (int y = y0; y < y1; y++) {
    float dy = (float)y + 0.5f - cy;
    for (int x = x0; x < x1; x++) {
      float dx = (float)x + 0.5f - cx;
      /* Inverse rotate into ellipse local coordinates */
      float lx = dx * cs + dy * sn;
      float ly = -dx * sn + dy * cs;
      if (front_half ? (ly < -0.5f) : (ly > 0.5f)) continue;
      float f = lx * lx * inv_rx2 + ly * ly * inv_ry2 - 1.0f;
      if (fabsf(f) > 0.35f) continue;
      float gx = 2.0f * lx * inv_rx2;
      float gy = 2.0f * ly * inv_ry2;
      float glen = sqrtf(gx * gx + gy * gy);
      if (glen < 1e-6f) continue;
      float dist = fabsf(f) / glen - half;
      if (dist < 1.0f) xmb_plot_aa(fb, x, y, col, 0.5f - dist);
    }
  }
}

/* Pre-render exact web/app.html SVG background once into cached RAM buffer */
static void xmb_render_static_bg(uint32_t *bg) {
  /* 1. Radial gradient bg: cx=1720, cy=740, r=1400: #18191C -> #0E0F11 (0.6) -> #08090A (1.0) */
  for (int y = 0; y < XMB_H; y++) {
    uint32_t *row = &bg[y * XMB_W];
    float dy = (float)y - 740.0f;
    float dy2 = dy * dy;
    for (int x = 0; x < XMB_W; x++) {
      float dx = (float)x - 1720.0f;
      float t = sqrtf(dx * dx + dy2) / 1400.0f;
      float r, g, b;
      if (t <= 0.6f) {
        float u = t / 0.6f;
        r = 24.0f + (14.0f - 24.0f) * u;
        g = 25.0f + (15.0f - 25.0f) * u;
        b = 28.0f + (17.0f - 28.0f) * u;
      } else if (t < 1.0f) {
        float u = (t - 0.6f) / 0.4f;
        r = 14.0f + (8.0f - 14.0f) * u;
        g = 15.0f + (9.0f - 15.0f) * u;
        b = 17.0f + (10.0f - 17.0f) * u;
      } else {
        r = 8.0f;
        g = 9.0f;
        b = 10.0f;
      }
      row[x] = xmb_rgb((uint8_t)(r + 0.5f), (uint8_t)(g + 0.5f), (uint8_t)(b + 0.5f));
    }
  }

  /* 2. Back half of the 4 tilted orbital rings */
  static const float scales[4] = {3.1f, 4.495f, 6.2f, 8.37f};
  static const float widths[4] = {2.5f, 1.8f, 1.6f, 1.6f};
  static const uint8_t alphas[4] = {56, 28, 15, 9};
  for (int i = 0; i < 4; i++) {
    xmb_aa_orbit_half(bg, 1720.0f, 740.0f, 108.0f * scales[i], 38.0f * scales[i],
                      -24.0f, widths[i], xmb_argb(alphas[i], 255, 255, 255), 0);
  }

  /* 3. Sphere at (1720, 740) r=142.6, radial gradient from (1650, 650) r=178.25:
   *    #2A2B30 -> #16171A (0.7) -> #0F1012 (1.0) + 1.5px white 7% rim */
  int sx0 = 1575, sx1 = 1866, sy0 = 595, sy1 = 886;
  for (int y = sy0; y <= sy1 && y < XMB_H; y++) {
    float dy = (float)y + 0.5f - 740.0f;
    float gdy = (float)y + 0.5f - 650.0f;
    for (int x = sx0; x <= sx1 && x < XMB_W; x++) {
      float dx = (float)x + 0.5f - 1720.0f;
      float dist = sqrtf(dx * dx + dy * dy);
      float d = dist - 142.6f;
      if (d > 1.5f) continue;
      float cov = xmb_clampf(0.5f - d, 0.0f, 1.0f);
      if (cov > 0.002f) {
        float gdx = (float)x + 0.5f - 1650.0f;
        float gt = sqrtf(gdx * gdx + gdy * gdy) / 178.25f;
        float r, g, b;
        if (gt <= 0.7f) {
          float u = gt / 0.7f;
          r = 42.0f + (22.0f - 42.0f) * u;
          g = 43.0f + (23.0f - 43.0f) * u;
          b = 48.0f + (26.0f - 48.0f) * u;
        } else if (gt < 1.0f) {
          float u = (gt - 0.7f) / 0.3f;
          r = 22.0f + (15.0f - 22.0f) * u;
          g = 23.0f + (16.0f - 23.0f) * u;
          b = 26.0f + (18.0f - 26.0f) * u;
        } else {
          r = 15.0f;
          g = 16.0f;
          b = 18.0f;
        }
        xmb_blend_px(&bg[y * XMB_W + x], (uint8_t)(r + 0.5f), (uint8_t)(g + 0.5f),
                     (uint8_t)(b + 0.5f), (uint8_t)(255.0f * cov + 0.5f));
      }
      float rd = fabsf(d) - 0.75f;
      if (rd < 1.0f) {
        xmb_plot_aa(bg, x, y, xmb_argb(18, 255, 255, 255), 0.5f - rd);
      }
    }
  }

  /* 4. Front half of the 4 tilted orbital rings drawn over the sphere */
  for (int i = 0; i < 4; i++) {
    xmb_aa_orbit_half(bg, 1720.0f, 740.0f, 108.0f * scales[i], 38.0f * scales[i],
                      -24.0f, widths[i], xmb_argb(alphas[i], 255, 255, 255), 1);
  }
}

/* Exact OrbisCast planet+ring brand logo (40x40 at x, y) */
static void xmb_draw_brand_logo(uint32_t *fb, float x, float y, float size) {
  float cx = x + size * 0.5f;
  float cy = y + size * 0.5f;
  float s = size / 256.0f;
  uint32_t white = xmb_argb(255, 247, 248, 248);
  uint32_t bgcut = xmb_rgb(8, 9, 10);
  /* Back ring arc */
  xmb_aa_orbit_half(fb, cx, cy, 108.0f * s, 38.0f * s, -24.0f, 12.0f * s, white, 0);
  /* Mask behind sphere + sphere fill */
  xmb_aa_disc(fb, cx, cy, 55.0f * s, bgcut);
  xmb_aa_disc(fb, cx, cy, 46.0f * s, white);
  /* Cutout gap for front ring + front ring arc */
  xmb_aa_orbit_half(fb, cx, cy, 108.0f * s, 38.0f * s, -24.0f, 26.0f * s, bgcut, 1);
  xmb_aa_orbit_half(fb, cx, cy, 108.0f * s, 38.0f * s, -24.0f, 12.0f * s, white, 1);
}

/* Exact 6 XMB category vector icons from web/app.html (viewBox 0 0 24 24, stroke 1.6) */
static void xmb_draw_cat_icon(uint32_t *fb, int cat, float cx, float cy, float box_size, float alpha) {
  float s = box_size / 24.0f;
  float ox = cx - box_size * 0.5f;
  float oy = cy - box_size * 0.5f;
  float sw = 1.65f * s;
  uint32_t col = xmb_argb((uint8_t)(255.0f * xmb_clampf(alpha, 0.0f, 1.0f) + 0.5f), 247, 248, 248);
  const float PI = 3.14159265f;

  switch (cat) {
    case 0: /* Broadcast: two top arcs + mast + center dot */
      xmb_aa_arc(fb, ox + 12 * s, oy + 12 * s, 8 * s, -PI, 0.0f, sw, col);
      xmb_aa_arc(fb, ox + 12 * s, oy + 12 * s, 4.5f * s, -PI, 0.0f, sw, col);
      xmb_aa_seg(fb, ox + 12 * s, oy + 12 * s, ox + 12 * s, oy + 20 * s, sw, col);
      xmb_aa_disc(fb, ox + 12 * s, oy + 12 * s, 1.1f * s, col);
      break;
    case 1: /* Destination: map pin + inner circle */
      xmb_aa_arc(fb, ox + 12 * s, oy + 10 * s, 7 * s, -PI * 1.05f, PI * 0.05f, sw, col);
      xmb_aa_seg(fb, ox + 5.1f * s, oy + 11.1f * s, ox + 12 * s, oy + 21 * s, sw, col);
      xmb_aa_seg(fb, ox + 18.9f * s, oy + 11.1f * s, ox + 12 * s, oy + 21 * s, sw, col);
      xmb_aa_ring(fb, ox + 12 * s, oy + 10 * s, 2.2f * s, sw, col);
      break;
    case 2: /* Stream info: 3 lines + chevron */
      xmb_aa_seg(fb, ox + 4 * s, oy + 6 * s, ox + 20 * s, oy + 6 * s, sw, col);
      xmb_aa_seg(fb, ox + 4 * s, oy + 12 * s, ox + 14 * s, oy + 12 * s, sw, col);
      xmb_aa_seg(fb, ox + 4 * s, oy + 18 * s, ox + 11 * s, oy + 18 * s, sw, col);
      xmb_aa_seg(fb, ox + 17 * s, oy + 15 * s, ox + 20 * s, oy + 18 * s, sw, col);
      xmb_aa_seg(fb, ox + 20 * s, oy + 18 * s, ox + 17 * s, oy + 21 * s, sw, col);
      break;
    case 3: /* Capture: camera outline + lens circle */
      xmb_aa_seg(fb, ox + 4 * s, oy + 7 * s, ox + 7 * s, oy + 7 * s, sw, col);
      xmb_aa_seg(fb, ox + 7 * s, oy + 7 * s, ox + 9 * s, oy + 5 * s, sw, col);
      xmb_aa_seg(fb, ox + 9 * s, oy + 5 * s, ox + 15 * s, oy + 5 * s, sw, col);
      xmb_aa_seg(fb, ox + 15 * s, oy + 5 * s, ox + 17 * s, oy + 7 * s, sw, col);
      xmb_aa_seg(fb, ox + 17 * s, oy + 7 * s, ox + 20 * s, oy + 7 * s, sw, col);
      xmb_aa_seg(fb, ox + 20 * s, oy + 7 * s, ox + 20 * s, oy + 19 * s, sw, col);
      xmb_aa_seg(fb, ox + 20 * s, oy + 19 * s, ox + 4 * s, oy + 19 * s, sw, col);
      xmb_aa_seg(fb, ox + 4 * s, oy + 19 * s, ox + 4 * s, oy + 7 * s, sw, col);
      xmb_aa_ring(fb, ox + 12 * s, oy + 13 * s, 3 * s, sw, col);
      break;
    case 4: /* Controls: DualShock silhouette + D-pad + action dot */
      xmb_aa_seg(fb, ox + 6 * s, oy + 9 * s, ox + 18 * s, oy + 9 * s, sw, col);
      xmb_aa_arc(fb, ox + 18 * s, oy + 12 * s, 3 * s, -PI * 0.5f, 0.0f, sw, col);
      xmb_aa_seg(fb, ox + 21 * s, oy + 12 * s, ox + 21 * s, oy + 14 * s, sw, col);
      xmb_aa_arc(fb, ox + 18 * s, oy + 14 * s, 3 * s, 0.0f, PI * 0.72f, sw, col);
      xmb_aa_seg(fb, ox + 15.8f * s, oy + 16 * s, ox + 14 * s, oy + 14 * s, sw, col);
      xmb_aa_seg(fb, ox + 14 * s, oy + 14 * s, ox + 10 * s, oy + 14 * s, sw, col);
      xmb_aa_seg(fb, ox + 10 * s, oy + 14 * s, ox + 8.2f * s, oy + 16 * s, sw, col);
      xmb_aa_arc(fb, ox + 6 * s, oy + 14 * s, 3 * s, PI * 0.28f, PI, sw, col);
      xmb_aa_seg(fb, ox + 3 * s, oy + 14 * s, ox + 3 * s, oy + 12 * s, sw, col);
      xmb_aa_arc(fb, ox + 6 * s, oy + 12 * s, 3 * s, PI, PI * 1.5f, sw, col);
      xmb_aa_seg(fb, ox + 8 * s, oy + 11 * s, ox + 8 * s, oy + 13 * s, sw, col);
      xmb_aa_seg(fb, ox + 7 * s, oy + 12 * s, ox + 9 * s, oy + 12 * s, sw, col);
      xmb_aa_disc(fb, ox + 16 * s, oy + 12 * s, 1.0f * s, col);
      break;
    default: /* About: circle + i */
      xmb_aa_ring(fb, ox + 12 * s, oy + 12 * s, 9 * s, sw, col);
      xmb_aa_seg(fb, ox + 12 * s, oy + 11 * s, ox + 12 * s, oy + 16 * s, sw, col);
      xmb_aa_disc(fb, ox + 12 * s, oy + 8 * s, 1.0f * s, col);
      break;
  }
}

/* Exact PlayStation ○ / × footer badge (34x34 disc #1F2023 + #D0D6E0 stroke) */
static void xmb_draw_ps_btn(uint32_t *fb, float x, float y, int is_cross) {
  float cx = x + 17.0f;
  float cy = y + 17.0f;
  xmb_aa_disc(fb, cx, cy, 16.0f, xmb_argb(255, 31, 32, 35));
  uint32_t stroke = xmb_argb(255, 208, 214, 224);
  if (is_cross) {
    xmb_aa_seg(fb, x + 11.0f, y + 11.0f, x + 23.0f, y + 23.0f, 2.4f, stroke);
    xmb_aa_seg(fb, x + 23.0f, y + 11.0f, x + 11.0f, y + 23.0f, 2.4f, stroke);
  } else {
    xmb_aa_ring(fb, cx, cy, 7.0f, 2.4f, stroke);
  }
}

/* ============================================================================
 * Cached TrueType Font Engine (stb_truetype + Inter Regular / Inter SemiBold)
 * ============================================================================ */

enum {
  XMB_FONT_SB_28 = 0,
  XMB_FONT_SB_24 = 1,
  XMB_FONT_SB_20 = 2,
  XMB_FONT_REG_22 = 3,
  XMB_FONT_REG_20 = 4,
  XMB_FONT_REG_16 = 5,
  XMB_FONT_SB_40 = 6,
  XMB_FONT_SB_36 = 7,
  XMB_FONT_SB_64 = 8,
  XMB_FONT_COUNT = 9
};

#define XMB_GLYPH_MAX 104

typedef struct {
  uint32_t cp;
  int w, h, xoff, yoff;
  float adv;
  uint8_t *bmp;
} xmb_glyph_t;

typedef struct {
  float px_size;
  int ascent;
  int descent;
  int line_h;
  xmb_glyph_t glyphs[XMB_GLYPH_MAX];
  int count;
} xmb_font_face_t;

typedef struct {
  unsigned char *reg_ttf;
  unsigned char *sb_ttf;
  xmb_font_face_t faces[XMB_FONT_COUNT];
  int ready;
} xmb_fonts_t;

static unsigned char *xmb_load_file(const char *path, size_t *out_len) {
  FILE *f = fopen(path, "rb");
  if (!f) return NULL;
  if (fseek(f, 0, SEEK_END) != 0) {
    fclose(f);
    return NULL;
  }
  long sz = ftell(f);
  if (sz <= 0 || sz > 4 * 1024 * 1024 || fseek(f, 0, SEEK_SET) != 0) {
    fclose(f);
    return NULL;
  }
  unsigned char *buf = (unsigned char *)malloc((size_t)sz);
  if (!buf) {
    fclose(f);
    return NULL;
  }
  size_t got = fread(buf, 1, (size_t)sz, f);
  fclose(f);
  if (got != (size_t)sz) {
    free(buf);
    return NULL;
  }
  if (out_len) *out_len = got;
  return buf;
}

static int xmb_bake_face(xmb_font_face_t *face, const unsigned char *ttf, float px_size) {
  stbtt_fontinfo info;
  if (!stbtt_InitFont(&info, ttf, 0)) return -1;
  float scale = stbtt_ScaleForPixelHeight(&info, px_size);
  int asc = 0, desc = 0, gap = 0;
  stbtt_GetFontVMetrics(&info, &asc, &desc, &gap);
  face->px_size = px_size;
  face->ascent = (int)roundf(asc * scale);
  face->descent = (int)roundf(desc * scale);
  face->line_h = (int)roundf((asc - desc + gap) * scale);
  face->count = 0;

  static const uint32_t extras[] = {0x00B7, 0x2014, 0x2022, 0x2026, 0x203A};
  for (uint32_t cp = 0x20; cp <= 0x7E && face->count < XMB_GLYPH_MAX; cp++) {
    xmb_glyph_t *g = &face->glyphs[face->count++];
    g->cp = cp;
    int adv = 0, lsb = 0;
    stbtt_GetCodepointHMetrics(&info, (int)cp, &adv, &lsb);
    g->adv = adv * scale;
    g->bmp = stbtt_GetCodepointBitmap(&info, 0.0f, scale, (int)cp, &g->w, &g->h, &g->xoff, &g->yoff);
  }
  for (size_t i = 0; i < sizeof(extras) / sizeof(extras[0]) && face->count < XMB_GLYPH_MAX; i++) {
    uint32_t cp = extras[i];
    xmb_glyph_t *g = &face->glyphs[face->count++];
    g->cp = cp;
    int adv = 0, lsb = 0;
    stbtt_GetCodepointHMetrics(&info, (int)cp, &adv, &lsb);
    g->adv = adv * scale;
    g->bmp = stbtt_GetCodepointBitmap(&info, 0.0f, scale, (int)cp, &g->w, &g->h, &g->xoff, &g->yoff);
  }
  return 0;
}

static int xmb_fonts_init(xmb_fonts_t *ft, const char *reg_path, const char *sb_path) {
  memset(ft, 0, sizeof(*ft));
  ft->reg_ttf = xmb_load_file(reg_path, NULL);
  ft->sb_ttf = xmb_load_file(sb_path, NULL);
  if (!ft->reg_ttf || !ft->sb_ttf) return -1;
  static const struct {
    int id;
    int semibold;
    float px;
  } specs[XMB_FONT_COUNT] = {
      {XMB_FONT_SB_28, 1, 28.0f},
      {XMB_FONT_SB_24, 1, 24.0f},
      {XMB_FONT_SB_20, 1, 20.0f},
      {XMB_FONT_REG_22, 0, 22.0f},
      {XMB_FONT_REG_20, 0, 20.0f},
      {XMB_FONT_REG_16, 0, 16.0f},
      {XMB_FONT_SB_40, 1, 40.0f},
      {XMB_FONT_SB_36, 1, 36.0f},
      {XMB_FONT_SB_64, 1, 64.0f},
  };
  for (int i = 0; i < XMB_FONT_COUNT; i++) {
    const unsigned char *ttf = specs[i].semibold ? ft->sb_ttf : ft->reg_ttf;
    if (xmb_bake_face(&ft->faces[specs[i].id], ttf, specs[i].px) != 0) return -1;
  }
  ft->ready = 1;
  return 0;
}

static uint32_t xmb_utf8_next(const char **sp) {
  const unsigned char *s = (const unsigned char *)(*sp);
  if (*s == 0) return 0;
  if (*s < 0x80) {
    (*sp)++;
    return *s;
  }
  if ((*s & 0xE0) == 0xC0 && s[1]) {
    uint32_t cp = ((uint32_t)(s[0] & 0x1F) << 6) | (uint32_t)(s[1] & 0x3F);
    *sp += 2;
    return cp;
  }
  if ((*s & 0xF0) == 0xE0 && s[1] && s[2]) {
    uint32_t cp = ((uint32_t)(s[0] & 0x0F) << 12) | ((uint32_t)(s[1] & 0x3F) << 6) | (uint32_t)(s[2] & 0x3F);
    *sp += 3;
    return cp;
  }
  (*sp)++;
  return '?';
}

static const xmb_glyph_t *xmb_find_glyph(const xmb_font_face_t *face, uint32_t cp) {
  if (cp >= 0x20 && cp <= 0x7E) return &face->glyphs[cp - 0x20];
  for (int i = 95; i < face->count; i++) {
    if (face->glyphs[i].cp == cp) return &face->glyphs[i];
  }
  return &face->glyphs['?' - 0x20];
}

static float xmb_measure_text(const xmb_fonts_t *ft, int font_id, const char *text) {
  if (!ft || !ft->ready || !text) return 0.0f;
  const xmb_font_face_t *face = &ft->faces[font_id];
  float w = 0.0f;
  const char *p = text;
  while (*p) {
    uint32_t cp = xmb_utf8_next(&p);
    w += xmb_find_glyph(face, cp)->adv;
  }
  return w;
}

static float xmb_measure_text_tracked(const xmb_fonts_t *ft, int font_id, const char *text, float tracking) {
  if (!ft || !ft->ready || !text) return 0.0f;
  const xmb_font_face_t *face = &ft->faces[font_id];
  float w = 0.0f;
  const char *p = text;
  while (*p) {
    uint32_t cp = xmb_utf8_next(&p);
    w += xmb_find_glyph(face, cp)->adv + (*p ? tracking : 0.0f);
  }
  return w;
}

/* Draw anti-aliased UTF-8 text; y is the TOP of the text box (baseline = y + ascent). */
static void xmb_draw_text_tracked(uint32_t *fb, const xmb_fonts_t *ft, int font_id,
                                  float x, float y, uint32_t col, const char *text,
                                  float max_w, float tracking) {
  if (!ft || !ft->ready || !text) return;
  const xmb_font_face_t *face = &ft->faces[font_id];
  uint8_t ca = (uint8_t)((col >> 24) & 0xFFu);
  uint8_t cr = (uint8_t)((col >> 16) & 0xFFu);
  uint8_t cg = (uint8_t)((col >> 8) & 0xFFu);
  uint8_t cb = (uint8_t)(col & 0xFFu);
  if (ca == 0) return;

  float pen_x = x;
  int baseline = (int)roundf(y) + face->ascent;
  const char *p = text;
  while (*p) {
    uint32_t cp = xmb_utf8_next(&p);
    const xmb_glyph_t *g = xmb_find_glyph(face, cp);
    if (max_w > 0.0f && (pen_x - x) + g->adv > max_w) break;
    if (g->bmp && g->w > 0 && g->h > 0) {
      int gx0 = (int)roundf(pen_x) + g->xoff;
      int gy0 = baseline + g->yoff;
      for (int row = 0; row < g->h; row++) {
        int dy = gy0 + row;
        if ((unsigned)dy >= XMB_H) continue;
        uint32_t *dst_row = &fb[dy * XMB_W];
        const uint8_t *src_row = &g->bmp[row * g->w];
        for (int col_i = 0; col_i < g->w; col_i++) {
          uint8_t gv = src_row[col_i];
          if (gv == 0) continue;
          int dx = gx0 + col_i;
          if ((unsigned)dx >= XMB_W) continue;
          uint8_t a = (ca == 255) ? gv : (uint8_t)((gv * ca + 127u) / 255u);
          xmb_blend_px(&dst_row[dx], cr, cg, cb, a);
        }
      }
    }
    pen_x += g->adv + tracking;
  }
}

static void xmb_draw_text(uint32_t *fb, const xmb_fonts_t *ft, int font_id,
                          float x, float y, uint32_t col, const char *text, float max_w) {
  xmb_draw_text_tracked(fb, ft, font_id, x, y, col, text, max_w, 0.0f);
}

/* ============================================================================
 * Compact Offline ISO/IEC 18004 QR Encoder (Versions 2 & 3, ECC-M, <=42 bytes)
 * Ported directly from web/app.html
 * ============================================================================ */

typedef struct {
  int size; /* 25 or 29, 0 if invalid */
  uint8_t mod[29][29];
} xmb_qr_t;

static int xmb_qr_encode(const char *text, xmb_qr_t *out) {
  memset(out, 0, sizeof(*out));
  if (!text) return -1;
  size_t len = strlen(text);
  if (len == 0 || len > 42) return -1;
  for (size_t i = 0; i < len; i++) {
    if ((unsigned char)text[i] > 127) return -1;
  }
  int ver = (len <= 26) ? 2 : 3;
  int size = (ver == 2) ? 25 : 29;
  int dc = (ver == 2) ? 28 : 44;
  int ec = (ver == 2) ? 16 : 26;
  int ap = (ver == 2) ? 18 : 22;

  uint8_t exp_t[512], log_t[256];
  int v = 1;
  for (int i = 0; i < 255; i++) {
    exp_t[i] = (uint8_t)v;
    log_t[v] = (uint8_t)i;
    v = (v << 1) ^ ((v & 128) ? 0x11d : 0);
  }
  for (int i = 255; i < 512; i++) exp_t[i] = exp_t[i - 255];

  uint8_t gen[32] = {1};
  int glen = 1;
  for (int i = 0; i < ec; i++) {
    uint8_t ng[32];
    memset(ng, 0, sizeof(ng));
    for (int j = 0; j < glen; j++) {
      ng[j] ^= gen[j];
      if (gen[j]) ng[j + 1] ^= exp_t[log_t[gen[j]] + i];
    }
    memcpy(gen, ng, (size_t)(glen + 1));
    glen++;
  }

  uint8_t bits[512];
  int blen = 0;
  #define QR_PUSH(val, n) do { for (int _b = (n) - 1; _b >= 0; _b--) bits[blen++] = (uint8_t)(((val) >> _b) & 1); } while (0)
  QR_PUSH(4, 4);
  QR_PUSH((int)len, 8);
  for (size_t i = 0; i < len; i++) QR_PUSH((unsigned char)text[i], 8);
  for (int i = 0; i < 4 && blen < dc * 8; i++) bits[blen++] = 0;
  while (blen & 7) bits[blen++] = 0;
  #undef QR_PUSH

  uint8_t cw[80];
  int dlen = 0;
  for (int i = 0; i < blen; i += 8) {
    uint8_t b = 0;
    for (int j = 0; j < 8; j++) b = (uint8_t)((b << 1) | bits[i + j]);
    cw[dlen++] = b;
  }
  static const uint8_t pad[2] = {0xec, 0x11};
  for (int i = 0; dlen < dc; i++) cw[dlen++] = pad[i & 1];

  uint8_t rem[32];
  memset(rem, 0, sizeof(rem));
  for (int i = 0; i < dc; i++) {
    uint8_t f = cw[i] ^ rem[0];
    for (int j = 0; j < ec - 1; j++) rem[j] = rem[j + 1];
    rem[ec - 1] = 0;
    if (f) {
      for (int j = 0; j < ec; j++) {
        if (gen[j + 1]) rem[j] ^= exp_t[log_t[f] + log_t[gen[j + 1]]];
      }
    }
  }
  for (int i = 0; i < ec; i++) cw[dc + i] = rem[i];

  uint8_t base[29][29], res[29][29];
  memset(base, 0, sizeof(base));
  memset(res, 0, sizeof(res));

  #define QR_SET(r, c, val) do { if ((r) >= 0 && (r) < size && (c) >= 0 && (c) < size) { base[r][c] = (uint8_t)((val) ? 1 : 0); res[r][c] = 1; } } while (0)
  int finders[3][2] = {{0, 0}, {0, size - 7}, {size - 7, 0}};
  for (int f = 0; f < 3; f++) {
    for (int dr = -1; dr <= 7; dr++) {
      for (int dc0 = -1; dc0 <= 7; dc0++) {
        int d = abs(dr - 3) > abs(dc0 - 3) ? abs(dr - 3) : abs(dc0 - 3);
        QR_SET(finders[f][0] + dr, finders[f][1] + dc0, d != 2 && d != 4);
      }
    }
  }
  for (int dr = -2; dr <= 2; dr++) {
    for (int dc0 = -2; dc0 <= 2; dc0++) {
      int d = abs(dr) > abs(dc0) ? abs(dr) : abs(dc0);
      QR_SET(ap + dr, ap + dc0, d != 1);
    }
  }
  for (int i = 8; i < size - 8; i++) {
    QR_SET(6, i, !(i & 1));
    QR_SET(i, 6, !(i & 1));
  }
  QR_SET(size - 8, 8, 1);
  #undef QR_SET

  for (int i = 0; i < 9; i++) {
    if (i != 6) {
      res[8][i] = 1;
      res[i][8] = 1;
    }
  }
  for (int i = 0; i < 8; i++) {
    res[8][size - 1 - i] = 1;
    res[size - 1 - i][8] = 1;
  }

  int bi = 0, dir = -1;
  for (int col = size - 1; col > 0; col -= 2) {
    if (col == 6) col--;
    for (int step = 0; step < size; step++) {
      int row = dir < 0 ? size - 1 - step : step;
      for (int k = 0; k < 2; k++) {
        int cc = col - k;
        if (!res[row][cc]) {
          base[row][cc] = (uint8_t)((cw[bi >> 3] >> (7 - (bi & 7))) & 1);
          bi++;
        }
      }
    }
    dir = -dir;
  }

  int best_score = 1000000000;
  for (int mask = 0; mask < 8; mask++) {
    uint8_t m[29][29];
    for (int i = 0; i < size; i++) {
      for (int j = 0; j < size; j++) {
        int inv = 0;
        if (!res[i][j]) {
          if (mask == 0) inv = !((i + j) % 2);
          else if (mask == 1) inv = !(i % 2);
          else if (mask == 2) inv = !(j % 3);
          else if (mask == 3) inv = !((i + j) % 3);
          else if (mask == 4) inv = !(((i >> 1) + (j / 3)) % 2);
          else if (mask == 5) inv = ((i * j) % 2 + (i * j) % 3) == 0;
          else if (mask == 6) inv = !(((i * j) % 2 + (i * j) % 3) % 2);
          else inv = !(((i + j) % 2 + (i * j) % 3) % 2);
        }
        m[i][j] = (uint8_t)(base[i][j] ^ inv);
      }
    }
    int r0 = mask << 10;
    for (int i = 14; i >= 10; i--) {
      if ((r0 >> i) & 1) r0 ^= 0x537 << (i - 10);
    }
    int fmt = ((mask << 10) | r0) ^ 0x5412;
    for (int i = 0; i < 6; i++) m[i][8] = (uint8_t)((fmt >> i) & 1);
    m[7][8] = (uint8_t)((fmt >> 6) & 1);
    m[8][8] = (uint8_t)((fmt >> 7) & 1);
    m[8][7] = (uint8_t)((fmt >> 8) & 1);
    for (int i = 9; i < 15; i++) m[8][14 - i] = (uint8_t)((fmt >> i) & 1);
    for (int i = 0; i < 8; i++) m[8][size - 1 - i] = (uint8_t)((fmt >> i) & 1);
    for (int i = 8; i < 15; i++) m[size - 15 + i][8] = (uint8_t)((fmt >> i) & 1);

    int sc = 0, dark = 0;
    for (int i = 0; i < size; i++) {
      int r_run = 1, c_run = 1;
      for (int j = 0; j < size; j++) {
        dark += m[i][j];
        if (j) {
          if (m[i][j] == m[i][j - 1]) {
            r_run++;
            if (r_run == 5) sc += 3;
            else if (r_run > 5) sc++;
          } else {
            r_run = 1;
          }
          if (m[j][i] == m[j - 1][i]) {
            c_run++;
            if (c_run == 5) sc += 3;
            else if (c_run > 5) sc++;
          } else {
            c_run = 1;
          }
        }
        if (i && j && m[i][j] == m[i - 1][j] && m[i][j] == m[i][j - 1] && m[i][j] == m[i - 1][j - 1]) sc += 3;
      }
    }
    sc += (abs(dark * 20 - size * size * 10) / (size * size)) * 10;
    if (sc < best_score) {
      best_score = sc;
      memcpy(out->mod, m, sizeof(m));
    }
  }
  out->size = size;
  return 0;
}

static void xmb_draw_qr(uint32_t *fb, const xmb_qr_t *qr, int box_x, int box_y, int box_size) {
  if (!qr || qr->size <= 0) return;
  int pad = 12;
  int inner = box_size - pad * 2;
  int cell = inner / (qr->size + 2);
  if (cell < 2) cell = 2;
  int grid = cell * qr->size;
  int ox = box_x + (box_size - grid) / 2;
  int oy = box_y + (box_size - grid) / 2;
  uint32_t dark = xmb_rgb(8, 9, 10);
  for (int r = 0; r < qr->size; r++) {
    for (int c = 0; c < qr->size; c++) {
      if (!qr->mod[r][c]) continue;
      int y0 = oy + r * cell;
      int x0 = ox + c * cell;
      for (int y = y0; y < y0 + cell; y++) {
        if ((unsigned)y >= XMB_H) continue;
        uint32_t *row = &fb[y * XMB_W];
        for (int x = x0; x < x0 + cell; x++) {
          if ((unsigned)x < XMB_W) row[x] = dark;
        }
      }
    }
  }
}

#endif
