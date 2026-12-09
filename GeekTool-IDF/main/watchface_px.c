#include "watchface_px.h"
#include <math.h>
#include <string.h>

#define WFP_PI 3.14159265358979323846f
#define WFP_DEG 0.017453292519943295f

static inline uint16_t wfp_pack(uint8_t r, uint8_t g, uint8_t b, bool swapped) {
    uint16_t p = (uint16_t)(((r & 0xf8u) << 8) | ((g & 0xfcu) << 3) | (b >> 3));
    return swapped ? (uint16_t)((p >> 8) | (p << 8)) : p;
}

static inline void wfp_unpack(uint16_t p, bool swapped, uint8_t *r, uint8_t *g, uint8_t *b) {
    if (swapped) p = (uint16_t)((p >> 8) | (p << 8));
    *r = (uint8_t)((p >> 8) & 0xf8u);
    *g = (uint8_t)((p >> 3) & 0xfcu);
    *b = (uint8_t)((p << 3) & 0xf8u);
}

static inline float wfp_clamp01(float v) {
    return v <= 0.0f ? 0.0f : (v >= 1.0f ? 1.0f : v);
}

static inline bool wfp_in_circle(const wfp_canvas_t *c, int x, int y) {
    if (x < 0 || y < 0 || x >= c->size || y >= c->size) return false;
    float half = c->size * 0.5f - 0.5f;
    float dx = x - half, dy = y - half;
    float r = 232.0f * c->scale;
    return dx * dx + dy * dy <= r * r;
}

void wfp_clear(wfp_canvas_t *c) {
    if (!c || !c->pixels) return;
    memset(c->pixels, 0, (size_t)c->size * (size_t)c->size * sizeof(uint16_t));
}

void wfp_blend_px(wfp_canvas_t *c, int x, int y, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (a == 0 || !wfp_in_circle(c, x, y)) return;
    uint16_t *dst = &c->pixels[y * c->size + x];
    if (a >= 254) {
        *dst = wfp_pack(r, g, b, c->swapped);
        return;
    }
    uint8_t dr, dg, db;
    wfp_unpack(*dst, c->swapped, &dr, &dg, &db);
    uint32_t inv = 255u - a;
    uint8_t nr = (uint8_t)((r * a + dr * inv + 127u) / 255u);
    uint8_t ng = (uint8_t)((g * a + dg * inv + 127u) / 255u);
    uint8_t nb = (uint8_t)((b * a + db * inv + 127u) / 255u);
    *dst = wfp_pack(nr, ng, nb, c->swapped);
}

void wfp_add_px(wfp_canvas_t *c, int x, int y, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (a == 0 || !wfp_in_circle(c, x, y)) return;
    uint16_t *dst = &c->pixels[y * c->size + x];
    uint8_t dr, dg, db;
    wfp_unpack(*dst, c->swapped, &dr, &dg, &db);
    uint32_t nr = dr + ((uint32_t)r * a + 127u) / 255u;
    uint32_t ng = dg + ((uint32_t)g * a + 127u) / 255u;
    uint32_t nb = db + ((uint32_t)b * a + 127u) / 255u;
    *dst = wfp_pack((uint8_t)(nr > 255u ? 255u : nr),
                    (uint8_t)(ng > 255u ? 255u : ng),
                    (uint8_t)(nb > 255u ? 255u : nb), c->swapped);
}

void wfp_glow(wfp_canvas_t *c, float cx, float cy, float r_in, float r_out, uint32_t rgb, float peak_opa) {
    if (r_out <= 0.0f || peak_opa <= 0.001f) return;
    float sc = c->scale;
    float sx = cx * sc, sy = cy * sc, rin = r_in * sc, rout = r_out * sc;
    float span = fmaxf(0.5f, rout - rin);
    int x0 = LV_MAX(0, (int)floorf(sx - rout)), x1 = LV_MIN(c->size - 1, (int)ceilf(sx + rout));
    int y0 = LV_MAX(0, (int)floorf(sy - rout)), y1 = LV_MIN(c->size - 1, (int)ceilf(sy + rout));
    uint8_t r = (rgb >> 16) & 255, g = (rgb >> 8) & 255, b = rgb & 255;
    float rout2 = rout * rout;
    for (int y = y0; y <= y1; ++y) {
        float dy = (float)y - sy, dy2 = dy * dy;
        for (int x = x0; x <= x1; ++x) {
            float dx = (float)x - sx;
            float d2 = dx * dx + dy2;
            if (d2 >= rout2) continue;
            float d = sqrtf(d2);
            float t = (d <= rin) ? 1.0f : (1.0f - (d - rin) / span);
            float a = peak_opa * t * t;
            uint8_t a8 = (uint8_t)lroundf(wfp_clamp01(a) * 255.0f);
            if (a8) wfp_add_px(c, x, y, r, g, b, a8);
        }
    }
}

void wfp_disc(wfp_canvas_t *c, float cx, float cy, float r, uint32_t rgb, float opa) {
    if (r <= 0.0f || opa <= 0.001f) return;
    float sc = c->scale;
    float sx = cx * sc, sy = cy * sc, sr = r * sc;
    int x0 = LV_MAX(0, (int)floorf(sx - sr - 1.5f)), x1 = LV_MIN(c->size - 1, (int)ceilf(sx + sr + 1.5f));
    int y0 = LV_MAX(0, (int)floorf(sy - sr - 1.5f)), y1 = LV_MIN(c->size - 1, (int)ceilf(sy + sr + 1.5f));
    uint8_t cr = (rgb >> 16) & 255, cg = (rgb >> 8) & 255, cb = rgb & 255;
    float max_r2 = (sr + 1.2f) * (sr + 1.2f);
    for (int y = y0; y <= y1; ++y) {
        float dy = (float)y - sy, dy2 = dy * dy;
        for (int x = x0; x <= x1; ++x) {
            float dx = (float)x - sx;
            float d2 = dx * dx + dy2;
            if (d2 > max_r2) continue;
            float cov = wfp_clamp01(0.5f + sr - sqrtf(d2));
            uint8_t a8 = (uint8_t)lroundf(cov * opa * 255.0f);
            if (a8) wfp_blend_px(c, x, y, cr, cg, cb, a8);
        }
    }
}

void wfp_ring(wfp_canvas_t *c, float cx, float cy, float r, float w, uint32_t rgb, float opa) {
    if (r <= 0.0f || w <= 0.0f || opa <= 0.001f) return;
    float sc = c->scale;
    float sx = cx * sc, sy = cy * sc, sr = r * sc, hw = fmaxf(0.45f, w * sc * 0.5f);
    float rout = sr + hw + 1.2f, rin = fmaxf(0.0f, sr - hw - 1.2f);
    float rout2 = rout * rout, rin2 = rin * rin;
    int x0 = LV_MAX(0, (int)floorf(sx - rout)), x1 = LV_MIN(c->size - 1, (int)ceilf(sx + rout));
    int y0 = LV_MAX(0, (int)floorf(sy - rout)), y1 = LV_MIN(c->size - 1, (int)ceilf(sy + rout));
    uint8_t cr = (rgb >> 16) & 255, cg = (rgb >> 8) & 255, cb = rgb & 255;
    for (int y = y0; y <= y1; ++y) {
        float dy = (float)y - sy, dy2 = dy * dy;
        for (int x = x0; x <= x1; ++x) {
            float dx = (float)x - sx;
            float d2 = dx * dx + dy2;
            if (d2 > rout2 || d2 < rin2) continue;
            float cov = wfp_clamp01(0.5f + hw - fabsf(sqrtf(d2) - sr));
            uint8_t a8 = (uint8_t)lroundf(cov * opa * 255.0f);
            if (a8) wfp_blend_px(c, x, y, cr, cg, cb, a8);
        }
    }
}

void wfp_arc(wfp_canvas_t *c, float cx, float cy, float r, float start_deg, float end_deg,
             float w, uint32_t rgb, float opa, bool rounded) {
    if (end_deg <= start_deg || r <= 0.0f || w <= 0.0f || opa <= 0.001f) return;
    if (end_deg - start_deg >= 359.5f) { wfp_ring(c, cx, cy, r, w, rgb, opa); return; }
    float sc = c->scale;
    float sx = cx * sc, sy = cy * sc, sr = r * sc, hw = fmaxf(0.45f, w * sc * 0.5f);
    float rout = sr + hw + 1.5f, rin = fmaxf(0.0f, sr - hw - 1.5f);
    float rout2 = rout * rout, rin2 = rin * rin;
    int x0 = LV_MAX(0, (int)floorf(sx - rout)), x1 = LV_MIN(c->size - 1, (int)ceilf(sx + rout));
    int y0 = LV_MAX(0, (int)floorf(sy - rout)), y1 = LV_MIN(c->size - 1, (int)ceilf(sy + rout));
    uint8_t cr = (rgb >> 16) & 255, cg = (rgb >> 8) & 255, cb = rgb & 255;

    float span = end_deg - start_deg;
    float s0 = fmodf(start_deg + 720.0f, 360.0f);
    float a0_r = start_deg * WFP_DEG, a1_r = end_deg * WFP_DEG;
    float c0x = sx + cosf(a0_r) * sr, c0y = sy + sinf(a0_r) * sr;
    float c1x = sx + cosf(a1_r) * sr, c1y = sy + sinf(a1_r) * sr;
    float inv_deg_px = 180.0f / (WFP_PI * fmaxf(1.0f, sr));

    for (int y = y0; y <= y1; ++y) {
        float dy = (float)y - sy, dy2 = dy * dy;
        for (int x = x0; x <= x1; ++x) {
            float dx = (float)x - sx;
            float d2 = dx * dx + dy2;
            if (d2 > rout2 || d2 < rin2) continue;
            float ang = atan2f(dy, dx) * (180.0f / WFP_PI);
            if (ang < 0.0f) ang += 360.0f;
            float rel = ang - s0;
            if (rel < 0.0f) rel += 360.0f;
            float cov = 0.0f;
            if (rel <= span) {
                float d = sqrtf(d2);
                cov = wfp_clamp01(0.5f + hw - fabsf(d - sr));
                if (!rounded) {
                    float edge_deg = fminf(rel, span - rel);
                    cov *= wfp_clamp01(0.5f + edge_deg / inv_deg_px);
                }
            } else if (rounded) {
                float dc0 = hypotf((float)x - c0x, (float)y - c0y);
                float dc1 = hypotf((float)x - c1x, (float)y - c1y);
                cov = wfp_clamp01(0.5f + hw - fminf(dc0, dc1));
            }
            uint8_t a8 = (uint8_t)lroundf(cov * opa * 255.0f);
            if (a8) wfp_blend_px(c, x, y, cr, cg, cb, a8);
        }
    }
}

void wfp_seg(wfp_canvas_t *c, float x1, float y1, float x2, float y2, float w,
             uint32_t rgb, float opa, bool additive) {
    if (w <= 0.0f || opa <= 0.001f) return;
    float sc = c->scale;
    float ax = x1 * sc, ay = y1 * sc, bx = x2 * sc, by = y2 * sc;
    float hr = fmaxf(0.45f, w * sc * 0.5f);
    int minx = LV_MAX(0, (int)floorf(fminf(ax, bx) - hr - 1.5f));
    int maxx = LV_MIN(c->size - 1, (int)ceilf(fmaxf(ax, bx) + hr + 1.5f));
    int miny = LV_MAX(0, (int)floorf(fminf(ay, by) - hr - 1.5f));
    int maxy = LV_MIN(c->size - 1, (int)ceilf(fmaxf(ay, by) + hr + 1.5f));
    float dx = bx - ax, dy = by - ay, len2 = dx * dx + dy * dy;
    float inv_len2 = len2 > 1e-6f ? 1.0f / len2 : 0.0f;
    uint8_t cr = (rgb >> 16) & 255, cg = (rgb >> 8) & 255, cb = rgb & 255;
    float max_d2 = (hr + 1.2f) * (hr + 1.2f);
    for (int y = miny; y <= maxy; ++y) {
        float py = (float)y - ay;
        for (int x = minx; x <= maxx; ++x) {
            float px = (float)x - ax;
            float t = wfp_clamp01((px * dx + py * dy) * inv_len2);
            float ex = px - dx * t, ey = py - dy * t;
            float d2 = ex * ex + ey * ey;
            if (d2 > max_d2) continue;
            float d = sqrtf(d2);
            float cov = additive ? powf(wfp_clamp01(1.0f - d / (hr + 0.5f)), 1.7f)
                                 : wfp_clamp01(0.5f + hr - d);
            uint8_t a8 = (uint8_t)lroundf(cov * opa * 255.0f);
            if (!a8) continue;
            if (additive) wfp_add_px(c, x, y, cr, cg, cb, a8);
            else wfp_blend_px(c, x, y, cr, cg, cb, a8);
        }
    }
}

void wfp_poly(wfp_canvas_t *c, const float *xy, int count, uint32_t rgb, float opa) {
    if (count < 3 || count > 16 || opa <= 0.001f) return;
    float sc = c->scale;
    float px[16], py[16];
    float minx = 466, maxx = 0, miny = 466, maxy = 0;
    for (int i = 0; i < count; ++i) {
        px[i] = xy[i * 2] * sc;
        py[i] = xy[i * 2 + 1] * sc;
        if (px[i] < minx) minx = px[i];
        if (px[i] > maxx) maxx = px[i];
        if (py[i] < miny) miny = py[i];
        if (py[i] > maxy) maxy = py[i];
    }
    int x0 = LV_MAX(0, (int)floorf(minx) - 1), x1 = LV_MIN(c->size - 1, (int)ceilf(maxx) + 1);
    int y0 = LV_MAX(0, (int)floorf(miny) - 1), y1 = LV_MIN(c->size - 1, (int)ceilf(maxy) + 1);
    uint8_t cr = (rgb >> 16) & 255, cg = (rgb >> 8) & 255, cb = rgb & 255;
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            int hits = 0;
            for (int sy = 0; sy < 2; ++sy) {
                float fy = y + 0.25f + sy * 0.5f;
                for (int sx = 0; sx < 2; ++sx) {
                    float fx = x + 0.25f + sx * 0.5f;
                    bool inside = false;
                    for (int i = 0, j = count - 1; i < count; j = i++) {
                        if (((py[i] > fy) != (py[j] > fy)) &&
                            (fx < (px[j] - px[i]) * (fy - py[i]) / (py[j] - py[i]) + px[i])) {
                            inside = !inside;
                        }
                    }
                    if (inside) ++hits;
                }
            }
            if (hits) {
                uint8_t a8 = (uint8_t)lroundf((hits * 0.25f) * opa * 255.0f);
                if (a8) wfp_blend_px(c, x, y, cr, cg, cb, a8);
            }
        }
    }
}

static inline uint8_t wfp_clamp8(int v) { return (uint8_t)(v < 0 ? 0 : (v > 255 ? 255 : v)); }
static inline int wfp_bayer2(int x, int y) {
    static const int8_t b[4] = {-3, 2, 3, -2};
    return b[((y & 1) << 1) | (x & 1)];
}

void wfp_rrect(wfp_canvas_t *c, float x, float y, float w, float h, float rad,
               uint32_t top_rgb, uint32_t bot_rgb, uint32_t border_rgb, float border_opa,
               float sheen_opa) {
    float sc = c->scale;
    float sx = x * sc, sy = y * sc, sw = w * sc, sh = h * sc;
    float sr = fminf(rad * sc, fminf(sw * 0.5f, sh * 0.5f));
    float cx = sx + sw * 0.5f, cy = sy + sh * 0.5f;
    float bx = sw * 0.5f - sr, by = sh * 0.5f - sr;
    int x0 = LV_MAX(0, (int)floorf(sx - 1.5f)), x1 = LV_MIN(c->size - 1, (int)ceilf(sx + sw + 1.5f));
    int y0 = LV_MAX(0, (int)floorf(sy - 1.5f)), y1 = LV_MIN(c->size - 1, (int)ceilf(sy + sh + 1.5f));
    uint8_t tr = (top_rgb >> 16) & 255, tg = (top_rgb >> 8) & 255, tb = top_rgb & 255;
    uint8_t br = (bot_rgb >> 16) & 255, bg = (bot_rgb >> 8) & 255, bb = bot_rgb & 255;
    uint8_t er = (border_rgb >> 16) & 255, eg = (border_rgb >> 8) & 255, eb = border_rgb & 255;
    float bw = fmaxf(0.85f, 1.35f * sc);

    for (int py = y0; py <= y1; ++py) {
        float u = wfp_clamp01(((float)py - sy) / fmaxf(1.0f, sh));
        float fr_f = tr + (br - tr) * u;
        float fg_f = tg + (bg - tg) * u;
        float fb_f = tb + (bb - tb) * u;
        float qy = fabsf((float)py - cy) - by;
        for (int px = x0; px <= x1; ++px) {
            float qx = fabsf((float)px - cx) - bx;
            float ox = fmaxf(qx, 0.0f), oy = fmaxf(qy, 0.0f);
            float sdf = sqrtf(ox * ox + oy * oy) + fminf(fmaxf(qx, qy), 0.0f) - sr;
            if (sdf > 1.2f) continue;
            float fill_cov = wfp_clamp01(0.5f - sdf);
            if (fill_cov > 0.0f) {
                uint8_t a8 = (uint8_t)lroundf(fill_cov * 255.0f);
                if (top_rgb || bot_rgb) {
                    int d = wfp_bayer2(px, py);
                    wfp_blend_px(c, px, py, wfp_clamp8((int)lroundf(fr_f) + d),
                                 wfp_clamp8((int)lroundf(fg_f) + (d >> 1)),
                                 wfp_clamp8((int)lroundf(fb_f) + d), a8);
                }
                if (sheen_opa > 0.001f && u < 0.35f) {
                    float sh_a = sheen_opa * (1.0f - u / 0.35f) * fill_cov;
                    wfp_add_px(c, px, py, 255, 255, 255, (uint8_t)lroundf(sh_a * 255.0f));
                }
            }
            if (border_opa > 0.001f) {
                float rim_cov = wfp_clamp01(0.5f + bw * 0.5f - fabsf(sdf + bw * 0.45f));
                uint8_t ba = (uint8_t)lroundf(rim_cov * border_opa * 255.0f);
                if (ba) wfp_blend_px(c, px, py, er, eg, eb, ba);
            }
        }
    }
}

void wfp_bezier_glow(wfp_canvas_t *c, float x0, float y0, float x1, float y1,
                     float x2, float y2, float x3, float y3, int steps,
                     float w_glow, uint32_t c_glow, float opa_glow,
                     float w_mid, uint32_t c_mid, float w_core, uint32_t c_core) {
    if (steps < 2) steps = 2;
    float px = x0, py = y0;
    for (int i = 1; i <= steps; ++i) {
        float t = (float)i / (float)steps;
        float mt = 1.0f - t;
        float nx = mt*mt*mt*x0 + 3.0f*mt*mt*t*x1 + 3.0f*mt*t*t*x2 + t*t*t*x3;
        float ny = mt*mt*mt*y0 + 3.0f*mt*mt*t*y1 + 3.0f*mt*t*t*y2 + t*t*t*y3;
        if (w_glow > 0.0f && opa_glow > 0.001f)
            wfp_seg(c, px, py, nx, ny, w_glow, c_glow, opa_glow, true);
        px = nx;
        py = ny;
    }
    px = x0; py = y0;
    for (int i = 1; i <= steps; ++i) {
        float t = (float)i / (float)steps;
        float mt = 1.0f - t;
        float nx = mt*mt*mt*x0 + 3.0f*mt*mt*t*x1 + 3.0f*mt*t*t*x2 + t*t*t*x3;
        float ny = mt*mt*mt*y0 + 3.0f*mt*mt*t*y1 + 3.0f*mt*t*t*y2 + t*t*t*y3;
        if (w_mid > 0.0f) wfp_seg(c, px, py, nx, ny, w_mid, c_mid, 1.0f, false);
        px = nx;
        py = ny;
    }
    if (w_core > 0.0f) {
        px = x0; py = y0;
        for (int i = 1; i <= steps; ++i) {
            float t = (float)i / (float)steps;
            float mt = 1.0f - t;
            float nx = mt*mt*mt*x0 + 3.0f*mt*mt*t*x1 + 3.0f*mt*t*t*x2 + t*t*t*x3;
            float ny = mt*mt*mt*y0 + 3.0f*mt*mt*t*y1 + 3.0f*mt*t*t*y2 + t*t*t*y3;
            wfp_seg(c, px, py, nx, ny, w_core, c_core, 1.0f, false);
            px = nx;
            py = ny;
        }
    }
}

void wfp_moon_sphere(wfp_canvas_t *c, float cx, float cy, float r, float age_days, bool dim) {
    float sc = c->scale;
    float sx = cx * sc, sy = cy * sc, sr = r * sc;
    // Soft atmospheric champagne glow behind the moon
    if (!dim) wfp_glow(c, cx, cy, r * 0.85f, r * 1.48f, 0xd9bc82, 0.24f);

    // Sun direction vector from lunar phase angle (0=new moon, 0.5=full moon)
    float phi = (age_days / 29.53058867f) * 2.0f * WFP_PI;
    float sun_x = sinf(phi), sun_z = -cosf(phi);

    int x0 = LV_MAX(0, (int)floorf(sx - sr - 1.5f)), x1 = LV_MIN(c->size - 1, (int)ceilf(sx + sr + 1.5f));
    int y0 = LV_MAX(0, (int)floorf(sy - sr - 1.5f)), y1 = LV_MIN(c->size - 1, (int)ceilf(sy + sr + 1.5f));
    float max_r2 = (sr + 1.2f) * (sr + 1.2f);
    float inv_r = 1.0f / fmaxf(1.0f, sr);

    static const float maria[5][4] = {
        {-0.26f, -0.22f, 0.27f, 0.24f},
        { 0.20f, -0.16f, 0.23f, 0.20f},
        { 0.10f,  0.24f, 0.28f, 0.19f},
        {-0.32f,  0.18f, 0.18f, 0.16f},
        {-0.04f, -0.04f, 0.16f, 0.14f},
    };

    for (int y = y0; y <= y1; ++y) {
        float dy = (float)y - sy, ny = dy * inv_r;
        for (int x = x0; x <= x1; ++x) {
            float dx = (float)x - sx;
            float d2 = dx * dx + dy * dy;
            if (d2 > max_r2) continue;
            float d = sqrtf(d2);
            float cov = wfp_clamp01(0.5f + sr - d);
            if (cov <= 0.0f) continue;

            float nx = dx * inv_r;
            float nz = sqrtf(fmaxf(0.0f, 1.0f - nx * nx - ny * ny));
            float ndotl = nx * sun_x + nz * sun_z;
            // Crisp yet natural lunar terminator ramp
            float lit = wfp_clamp01((ndotl + 0.08f) * 5.2f);
            float limb = 0.72f + 0.28f * powf(nz, 0.45f);

            float albedo = 1.0f;
            if (!dim) {
                for (int m = 0; m < 5; ++m) {
                    float mdx = nx - maria[m][0], mdy = ny - maria[m][1];
                    float md = sqrtf(mdx * mdx + mdy * mdy);
                    if (md < maria[m][2]) {
                        float k = 1.0f - md / maria[m][2];
                        albedo -= maria[m][3] * k * k;
                    }
                }
            }

            float shade = lit * limb * albedo;
            float base_r = dim ? 10.0f : 14.0f, base_g = dim ? 11.0f : 18.0f, base_b = dim ? 15.0f : 28.0f;
            float lit_r = dim ? 138.0f : 244.0f, lit_g = dim ? 128.0f : 235.0f, lit_b = dim ? 108.0f : 214.0f;
            int dit = wfp_bayer2(x, y);
            uint8_t r8 = wfp_clamp8((int)lroundf(base_r + (lit_r - base_r) * shade) + dit);
            uint8_t g8 = wfp_clamp8((int)lroundf(base_g + (lit_g - base_g) * shade) + (dit >> 1));
            uint8_t b8 = wfp_clamp8((int)lroundf(base_b + (lit_b - base_b) * shade) + dit);
            wfp_blend_px(c, x, y, r8, g8, b8, (uint8_t)lroundf(cov * 255.0f));
        }
    }
    wfp_ring(c, cx, cy, r + 1.2f, 1.3f, dim ? 0x3b3324 : 0xa38b5e, dim ? 0.7f : 0.65f);
}

void wfp_outrun_sun(wfp_canvas_t *c, float cx, float cy, float r, float hor_y, bool dim) {
    float sc = c->scale;
    float sx = cx * sc, sy = cy * sc, sr = r * sc, shy = hor_y * sc;

    if (!dim) {
        // Warm sunset sky bloom radiating into pure-black AMOLED space
        wfp_glow(c, cx, cy + 8.0f, r * 0.7f, r * 1.62f, 0xff2e63, 0.32f);
        wfp_glow(c, cx, cy - 20.0f, r * 0.5f, r * 1.25f, 0xff9e3d, 0.20f);
    }

    int x0 = LV_MAX(0, (int)floorf(sx - sr - 1.5f)), x1 = LV_MIN(c->size - 1, (int)ceilf(sx + sr + 1.5f));
    int y0 = LV_MAX(0, (int)floorf(sy - sr - 1.5f)), y1 = LV_MIN(c->size - 1, (int)floorf(shy));
    float max_r2 = (sr + 1.2f) * (sr + 1.2f);
    static const float slices[6][2] = {
        {126.0f, 128.6f}, {140.0f, 143.6f}, {154.5f, 159.2f},
        {170.0f, 175.8f}, {252.0f, 257.5f}, {261.0f, 266.0f}
    };

    if (dim) {
        wfp_arc(c, cx, cy, r, 142.0f, 398.0f, 1.6f, 0x7a213b, 0.9f, false);
        wfp_seg(c, 114, 268, 352, 268, 1.2f, 0x4a1425, 0.9f, false);
        return;
    }

    for (int y = y0; y <= y1; ++y) {
        float ly = (float)y / sc;
        // Smooth anti-aliased horizontal black synthwave scanline cuts
        float cut = 1.0f;
        for (int s = 0; s < 6; ++s) {
            if (ly >= slices[s][0] - 0.8f && ly <= slices[s][1] + 0.8f) {
                float d_in = fminf(ly - slices[s][0], slices[s][1] - ly);
                cut = fminf(cut, wfp_clamp01(0.5f - d_in * sc));
            }
        }
        if (cut <= 0.01f) continue;

        float u = wfp_clamp01((ly - (cy - r)) / (hor_y - (cy - r)));
        float cr, cg, cb;
        if (u < 0.42f) {
            float k = u / 0.42f;
            cr = 255.0f;
            cg = 228.0f + (126.0f - 228.0f) * k;
            cb = 112.0f + (84.0f - 112.0f) * k;
        } else {
            float k = (u - 0.42f) / 0.58f;
            cr = 255.0f + (186.0f - 255.0f) * k;
            cg = 126.0f + (26.0f - 126.0f) * k;
            cb = 84.0f + (98.0f - 84.0f) * k;
        }

        float dy = (float)y - sy, dy2 = dy * dy;
        for (int x = x0; x <= x1; ++x) {
            float dx = (float)x - sx;
            float d2 = dx * dx + dy2;
            if (d2 > max_r2) continue;
            float cov = wfp_clamp01(0.5f + sr - sqrtf(d2)) * cut;
            uint8_t a8 = (uint8_t)lroundf(cov * 255.0f);
            if (a8) {
                int dit = wfp_bayer2(x, y);
                wfp_blend_px(c, x, y, wfp_clamp8((int)cr + dit), wfp_clamp8((int)cg + (dit >> 1)),
                             wfp_clamp8((int)cb + dit), a8);
            }
        }
    }
    // Soft horizontal neon pink horizon bleed
    for (int dy = -6; dy <= 6; ++dy) {
        float y = hor_y + dy;
        float k = 1.0f - fabsf((float)dy) / 7.0f;
        wfp_seg(c, 16, y, 450, y, 1.4f, 0xff2e63, k * k * 0.48f, true);
    }
    wfp_seg(c, 16, hor_y, 450, hor_y, 2.2f, 0xff5c8a, 1.0f, false);
}
