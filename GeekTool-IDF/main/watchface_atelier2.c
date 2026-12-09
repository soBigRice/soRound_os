#include "watchface_atelier2.h"
#include "watchface_px.h"
#include "watchface_studio_draw.h"
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define A2_TAU 6.2831853071795864769f
#define A2_PI  3.14159265358979323846f
#define A2_DEG 0.017453292519943295f
#define A2_RED 0xe53935
#define A2_GREEN 0x30d158

static const char *const k_a2_days[] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
static const char *const k_a2_months[] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN",
                                          "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};

/* ==================== PSRAM Static Backdrop Cache (466px & 233px) ==================== */
typedef struct {
    int kind, size;
    bool swapped, aod, wifi;
    int hour, min, mday, mon, wday, batt_key, temp_key;
} a2_key_t;

typedef struct {
    uint16_t *pixels;
    int alloc_size;
    a2_key_t key;
    bool valid;
    lv_image_dsc_t dsc;
} a2_cache_t;

typedef struct {
    uint16_t *pixels;
    int alloc_w, alloc_h;
    int size;
    bool swapped;
    uint32_t anim_ms;
    int hour, min;
    bool valid;
    lv_image_dsc_t dsc;
} a2_wave_cache_t;

static a2_cache_t s_cache[2];        // [0]=466px full, [1]=233px preview
static a2_wave_cache_t s_wave[2];    // Dynamic glowing CRT wave strip for face_oscillo

static void *a2_psram_alloc(size_t bytes) {
#ifdef ESP_PLATFORM
    void *p = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : malloc(bytes);
#else
    return malloc(bytes);
#endif
}

static void a2_psram_free(void *p) {
    if (!p) return;
#ifdef ESP_PLATFORM
    heap_caps_free(p);
#else
    free(p);
#endif
}

void watchface_atelier2_release(void) {
    for (int i = 0; i < 2; ++i) {
        a2_psram_free(s_cache[i].pixels);
        memset(&s_cache[i], 0, sizeof s_cache[i]);
        a2_psram_free(s_wave[i].pixels);
        memset(&s_wave[i], 0, sizeof s_wave[i]);
    }
}

static bool a2_is_swapped(const wfs_draw_t *d) {
    return d->layer && d->layer->draw_buf &&
           d->layer->draw_buf->header.cf == LV_COLOR_FORMAT_RGB565_SWAPPED;
}

static a2_key_t a2_make_key(int kind, const wfs_draw_t *d, const watchface_data_t *data) {
    bool swapped = a2_is_swapped(d);
    int bkey = data->battery_valid ? (data->charging ? 1000 + data->battery : data->battery) : -1;
    int tkey = data->weather_valid ? data->temperature : -999;
    // Only faces that bake HH:MM or hour-dependent moon phase into the backdrop need hour/min in key.
    bool bake_hm = (kind == 0 || kind == 3 || kind == 8);
    return (a2_key_t){
        .kind = kind, .size = d->size, .swapped = swapped, .aod = data->aod, .wifi = data->wifi,
        .hour = bake_hm ? (data->time.tm_hour % 24) : 0,
        .min  = (kind == 0) ? (data->time.tm_min % 60) : 0,
        .mday = data->time.tm_mday, .mon = data->time.tm_mon, .wday = data->time.tm_wday,
        .batt_key = bkey, .temp_key = tkey,
    };
}

static bool a2_key_eq(const a2_key_t *a, const a2_key_t *b) {
    return memcmp(a, b, sizeof *a) == 0;
}

static a2_cache_t *a2_acquire_cache(int kind, const wfs_draw_t *d, const watchface_data_t *data,
                                    bool *needs_build) {
    int slot = (d->size <= 233) ? 1 : 0;
    a2_cache_t *c = &s_cache[slot];
    a2_key_t key = a2_make_key(kind, d, data);
    if (c->valid && c->pixels && c->alloc_size == d->size && a2_key_eq(&c->key, &key)) {
        *needs_build = false;
        return c;
    }
    if (!c->pixels || c->alloc_size != d->size) {
        a2_psram_free(c->pixels);
        c->pixels = a2_psram_alloc((size_t)d->size * (size_t)d->size * sizeof(uint16_t));
        c->alloc_size = c->pixels ? d->size : 0;
    }
    if (!c->pixels) {
        c->valid = false;
        *needs_build = false;
        return NULL;
    }
    c->key = key;
    c->valid = true;
    c->dsc = (lv_image_dsc_t){
        .header = {
            .magic = LV_IMAGE_HEADER_MAGIC,
            .cf = key.swapped ? LV_COLOR_FORMAT_RGB565_SWAPPED : LV_COLOR_FORMAT_RGB565,
            .w = (uint32_t)d->size,
            .h = (uint32_t)d->size,
            .stride = (uint32_t)(d->size * 2),
        },
        .data_size = (uint32_t)(d->size * d->size * 2),
        .data = (const uint8_t *)c->pixels,
    };
    *needs_build = true;
    return c;
}

static void a2_blit_cache(const wfs_draw_t *d, const a2_cache_t *c) {
    if (!c || !c->valid || !c->pixels) return;
    lv_draw_image_dsc_t idsc;
    lv_draw_image_dsc_init(&idsc);
    idsc.src = &c->dsc;
    lv_area_t area = { d->x, d->y, d->x + d->size - 1, d->y + d->size - 1 };
    lv_draw_image(d->layer, &idsc, &area);
}

/* ==================== Shared Geometry & Fast Native LVGL Helpers ==================== */
static inline bool a2_clip_y(const wfs_draw_t *d, float y1, float y2) {
    float scale = d->size / 466.0f;
    const lv_area_t *clip = &d->layer->_clip_area;
    int top = d->y + (int)floorf(y1 * scale) - 3;
    int bot = d->y + (int)ceilf(y2 * scale) + 3;
    return !(bot < clip->y1 || top > clip->y2);
}

static wfs_point_t a2_polar(float cx, float cy, float r, float turn) {
    float a = turn * A2_TAU;
    return (wfs_point_t){cx + sinf(a) * r, cy - cosf(a) * r};
}

static wfs_point_t a2_deg_pt(float cx, float cy, float r, float deg) {
    float a = deg * A2_DEG;
    return (wfs_point_t){cx + cosf(a) * r, cy + sinf(a) * r};
}

static void a2_lv_arc_opa(const wfs_draw_t *d, float cx, float cy, float r,
                          float start_deg, float end_deg, float width,
                          uint32_t col, lv_opa_t opa, bool rounded) {
    if (end_deg <= start_deg || opa == 0) return;
    int pcx = d->x + wfs_scaled(d, cx), pcy = d->y + wfs_scaled(d, cy);
    int outer_r = LV_MAX(1, wfs_scaled(d, r + width * 0.5f));
    int pw = LV_MAX(1, wfs_scaled(d, width));
    const lv_area_t *c = &d->layer->_clip_area;
    if (pcx + outer_r + 2 < c->x1 || pcx - outer_r - 2 > c->x2 ||
        pcy + outer_r + 2 < c->y1 || pcy - outer_r - 2 > c->y2) return;
    lv_draw_arc_dsc_t a;
    lv_draw_arc_dsc_init(&a);
    a.center = (lv_point_t){pcx, pcy};
    a.radius = outer_r;
    a.width = pw;
    a.color = lv_color_hex(col);
    a.opa = opa;
    bool full = (end_deg - start_deg) >= 359.5f;
    a.start_angle = full ? 0.0f : fmodf(start_deg + 720.0f, 360.0f);
    a.end_angle = full ? 360.0f : fmodf(end_deg + 720.0f, 360.0f);
    a.rounded = rounded ? 1 : 0;
    lv_draw_arc(d->layer, &a);
}

static void a2_taper_hand(const wfs_draw_t *d, float cx, float cy, float turn,
                          float len, float tail, float w_base, float w_tip, uint32_t col) {
    float a = turn * A2_TAU, s = sinf(a), c = -cosf(a), nx = -c, ny = s;
    float bx = cx - s * tail, by = cy - c * tail, tx = cx + s * len, ty = cy + c * len;
    const wfs_point_t pts[4] = {
        {bx - nx * w_base * 0.5f, by - ny * w_base * 0.5f},
        {tx - nx * w_tip * 0.5f,  ty - ny * w_tip * 0.5f},
        {tx + nx * w_tip * 0.5f,  ty + ny * w_tip * 0.5f},
        {bx + nx * w_base * 0.5f, by + ny * w_base * 0.5f},
    };
    wfs_poly(d, pts, 4, col);
}

static void a2_smooth_turns(const watchface_data_t *data, float *h_t, float *m_t, float *s_t) {
    float sec = data->aod ? 0.0f : ((data->time.tm_sec % 60) + data->msec * 0.001f) / 60.0f;
    float min = ((data->time.tm_min % 60) + sec) / 60.0f;
    float hr  = ((data->time.tm_hour % 12) + min) / 12.0f;
    *h_t = hr;
    *m_t = min;
    *s_t = sec;
}

static uint32_t a2_batt_col(const watchface_data_t *data, uint32_t normal) {
    if (!data->battery_valid) return 0x5c6475;
    if (data->charging) return A2_GREEN;
    if (data->battery <= 20) return A2_RED;
    return normal;
}

static float a2_moon_age_days(const struct tm *t) {
    int y = t->tm_year + 1900, m = t->tm_mon + 1, day = t->tm_mday;
    int a = (14 - m) / 12;
    int y2 = y + 4800 - a;
    int m2 = m + 12 * a - 3;
    long jdn = day + (153L * m2 + 2) / 5 + 365L * y2 + y2 / 4 - y2 / 100 + y2 / 400 - 32045;
    double days_since = (double)(jdn - 2451550L) + (t->tm_hour - 18.0) / 24.0;
    double age = fmod(days_since, 29.53058867);
    if (age < 0.0) age += 29.53058867;
    return (float)age;
}

/* ==================== 01 (68). 辉光管 · Nixie Tube ==================== */
// Authentic cubic-Bezier curved IN-18 cathode wire digits rendered with genuine additive neon bloom!
static void a2_nixie_bezier_digit(wfp_canvas_t *c, int d, float x, float y, float w, float h,
                                  float wg, uint32_t cg, float og, float wm, uint32_t cm,
                                  float wc, uint32_t cc) {
    #define B(u0,v0,u1,v1,u2,v2,u3,v3,st) \
        wfp_bezier_glow(c, x+(u0)*w, y+(v0)*h, x+(u1)*w, y+(v1)*h, \
                        x+(u2)*w, y+(v2)*h, x+(u3)*w, y+(v3)*h, st, wg, cg, og, wm, cm, wc, cc)
    switch (d % 10) {
        case 0:
            B(0.50f,0.06f, 0.96f,0.06f, 0.96f,0.94f, 0.50f,0.94f, 16);
            B(0.50f,0.94f, 0.04f,0.94f, 0.04f,0.06f, 0.50f,0.06f, 16);
            break;
        case 1:
            B(0.28f,0.24f, 0.40f,0.16f, 0.48f,0.10f, 0.54f,0.08f, 6);
            B(0.54f,0.08f, 0.54f,0.36f, 0.54f,0.64f, 0.54f,0.92f, 10);
            B(0.28f,0.92f, 0.46f,0.92f, 0.62f,0.92f, 0.80f,0.92f, 6);
            break;
        case 2:
            B(0.16f,0.28f, 0.16f,0.02f, 0.84f,0.02f, 0.84f,0.28f, 14);
            B(0.84f,0.28f, 0.84f,0.52f, 0.36f,0.68f, 0.14f,0.92f, 12);
            B(0.14f,0.92f, 0.38f,0.92f, 0.64f,0.92f, 0.86f,0.92f, 8);
            break;
        case 3:
            B(0.18f,0.12f, 0.42f,0.12f, 0.62f,0.12f, 0.82f,0.12f, 8);
            B(0.82f,0.12f, 0.68f,0.26f, 0.56f,0.36f, 0.44f,0.44f, 8);
            B(0.44f,0.44f, 0.94f,0.44f, 0.94f,0.94f, 0.46f,0.94f, 16);
            B(0.46f,0.94f, 0.26f,0.94f, 0.16f,0.84f, 0.14f,0.74f, 8);
            break;
        case 4:
            B(0.68f,0.92f, 0.68f,0.64f, 0.68f,0.36f, 0.68f,0.08f, 10);
            B(0.68f,0.08f, 0.50f,0.28f, 0.30f,0.48f, 0.12f,0.66f, 10);
            B(0.12f,0.66f, 0.38f,0.66f, 0.64f,0.66f, 0.88f,0.66f, 8);
            break;
        case 5:
            B(0.82f,0.10f, 0.60f,0.10f, 0.40f,0.10f, 0.24f,0.10f, 8);
            B(0.24f,0.10f, 0.22f,0.22f, 0.20f,0.34f, 0.18f,0.46f, 8);
            B(0.18f,0.46f, 0.46f,0.32f, 0.90f,0.44f, 0.86f,0.72f, 14);
            B(0.86f,0.72f, 0.82f,0.96f, 0.30f,0.98f, 0.14f,0.80f, 12);
            break;
        case 6:
            B(0.76f,0.09f, 0.26f,0.12f, 0.14f,0.46f, 0.16f,0.70f, 14);
            B(0.16f,0.70f, 0.18f,0.98f, 0.84f,0.98f, 0.84f,0.68f, 14);
            B(0.84f,0.68f, 0.84f,0.38f, 0.22f,0.38f, 0.16f,0.66f, 14);
            break;
        case 7:
            B(0.14f,0.11f, 0.38f,0.11f, 0.62f,0.11f, 0.86f,0.11f, 8);
            B(0.86f,0.11f, 0.68f,0.36f, 0.48f,0.64f, 0.36f,0.92f, 12);
            break;
        case 8:
            B(0.50f,0.07f, 0.88f,0.07f, 0.88f,0.48f, 0.50f,0.48f, 14);
            B(0.50f,0.48f, 0.12f,0.48f, 0.12f,0.07f, 0.50f,0.07f, 14);
            B(0.50f,0.48f, 0.96f,0.48f, 0.96f,0.94f, 0.50f,0.94f, 14);
            B(0.50f,0.94f, 0.04f,0.94f, 0.04f,0.48f, 0.50f,0.48f, 14);
            break;
        case 9:
            B(0.24f,0.91f, 0.74f,0.88f, 0.86f,0.54f, 0.84f,0.30f, 14);
            B(0.84f,0.30f, 0.82f,0.02f, 0.16f,0.02f, 0.16f,0.32f, 14);
            B(0.16f,0.32f, 0.16f,0.62f, 0.78f,0.62f, 0.84f,0.34f, 14);
            break;
    }
    #undef B
}

static void build_nixie_bg(wfp_canvas_t *c, const watchface_data_t *data) {
    bool dim = data->aod;
    wfp_clear(c);
    wfp_ring(c, 233, 233, 222, 1.4f, dim ? 0x1e120c : 0x382115, 1.0f);

    if (!dim) {
        wfp_arc(c, 233, 233, 198, -132, -48, 5.0f, 0x22150e, 1.0f, true);
        if (data->battery_valid && data->battery > 0) {
            float b_end = -132.0f + 84.0f * (data->battery / 100.0f);
            uint32_t bcol = a2_batt_col(data, 0xff7b1c);
            wfp_arc(c, 233, 233, 198, -132, b_end, 5.0f, bcol, 1.0f, true);
        }
        for (int i = 0; i <= 8; ++i) {
            float deg = -132.0f + i * 10.5f;
            wfs_point_t p1 = a2_deg_pt(233, 233, 184, deg), p2 = a2_deg_pt(233, 233, 191, deg);
            wfp_seg(c, p1.x, p1.y, p2.x, p2.y, 1.3f, (i % 4 == 0) ? 0x9c623d : 0x4a2e1d, 1.0f, false);
        }
        wfp_seg(c, 48, 226, 418, 226, 1.4f, 0x2e1a10, 0.9f, false);
    }

    int h = data->time.tm_hour % 24, m = data->time.tm_min % 60;
    const float xs[4] = {56.0f, 138.0f, 254.0f, 336.0f};
    const int digs[4] = {h / 10, h % 10, m / 10, m % 10};
    for (int i = 0; i < 4; ++i) {
        float x = xs[i], y = 150.0f, w = 74.0f, h_t = 152.0f;
        if (!dim) {
            // Sculpted rounded vacuum glass tube with warm inner neon ambient glow
            wfp_rrect(c, x, y, w, h_t, 30.0f, 0x1a0d07, 0x0d0705, 0x6b3e24, 0.65f, 0.08f);
            wfp_glow(c, x + w * 0.5f, y + h_t * 0.52f, 6.0f, 54.0f, 0xff5a08, 0.24f);
            // Delicate copper anode mesh
            for (int gx = 16; gx < 62; gx += 12)
                wfp_seg(c, x + gx, y + 18, x + gx, y + h_t - 18, 0.8f, 0x5c341d, 0.22f, false);
            for (int gy = 26; gy < 130; gy += 16)
                wfp_seg(c, x + 10, y + gy, x + w - 10, y + gy, 0.8f, 0x5c341d, 0.18f, false);
            // Ceramic pin base
            wfp_seg(c, x + 18, y + h_t + 6, x + w - 18, y + h_t + 6, 2.8f, 0x4f2e1d, 1.0f, false);
            // Blazing curved cubic-Bezier Nixie filament + additive bloom!
            a2_nixie_bezier_digit(c, digs[i], x + 11.0f, y + 22.0f, 52.0f, 108.0f,
                                  13.0f, 0xff5508, 0.28f, 4.6f, 0xff8024, 2.0f, 0xfff1c9);
        } else {
            wfp_rrect(c, x, y, w, h_t, 30.0f, 0x000000, 0x000000, 0x3b1e0e, 0.55f, 0.0f);
            a2_nixie_bezier_digit(c, digs[i], x + 11.0f, y + 22.0f, 52.0f, 108.0f,
                                  7.0f, 0x993608, 0.20f, 2.8f, 0xd46722, 0.0f, 0);
        }
    }

    if (!dim) {
        // Mini auxiliary seconds glass capsule & bottom track
        wfp_rrect(c, 187, 324, 92, 54, 18.0f, 0x180b06, 0x0c0604, 0x61371f, 0.65f, 0.06f);
        wfp_glow(c, 233, 351, 4.0f, 38.0f, 0xff5a08, 0.20f);
        wfp_arc(c, 233, 233, 206, 56, 124, 3.0f, 0x24150e, 1.0f, true);
    }
}

static void draw_nixie_fg(const wfs_draw_t *d, const watchface_data_t *data) {
    bool dim = data->aod;
    int wd = LV_CLAMP(0, data->time.tm_wday, 6);
    if (!dim && a2_clip_y(d, 66, 98)) {
        char top[28];
        if (data->battery_valid) snprintf(top, sizeof top, "IN-18 · BAT %d%%", data->battery);
        else snprintf(top, sizeof top, "IN-18 · NIXIE");
        wfs_text(d, top, 233, 84, 14, 0xd4966a, 1.0f);
    }

    // 20fps silky sine-wave breathing neon colon capsules!
    float t = dim ? 0.0f : (data->anim_ms * 0.001f);
    float pulse = dim ? 0.45f : (0.42f + 0.58f * 0.5f * (1.0f + cosf(t * A2_PI)));
    if (a2_clip_y(d, 194, 260)) {
        for (int k = 0; k < 2; ++k) {
            float cy = k ? 246.0f : 206.0f;
            if (!dim) {
                wfs_ring_opa(d, 233, cy, 8.5f, 0, 0xff5a0a, 0.34f * pulse, true);
                wfs_ring_opa(d, 233, cy, 4.8f, 0, 0xff8024, 0.72f * pulse + 0.20f, true);
                wfs_ring_opa(d, 233, cy, 2.2f, 0, 0xfff1c9, 0.85f * pulse + 0.15f, true);
            } else {
                wfs_disc(d, 233, cy, 2.8f, 0x994819);
            }
        }
    }

    char date_s[16];
    snprintf(date_s, sizeof date_s, "%s %02d", k_a2_days[wd], data->time.tm_mday);
    if (!dim && a2_clip_y(d, 320, 384)) {
        char ss[4];
        snprintf(ss, sizeof ss, "%02d", data->time.tm_sec % 60);
        wfs_text(d, ss, 233, 362, 30, 0xffd79a, 2.0f);
        wfs_text(d, date_s, 132, 356, 14, 0xc48a60, 0.8f);
        char right_s[16];
        if (data->weather_valid) snprintf(right_s, sizeof right_s, "%dC", data->temperature);
        else snprintf(right_s, sizeof right_s, "%s", k_a2_months[LV_CLAMP(0, data->time.tm_mon, 11)]);
        wfs_text(d, right_s, 334, 356, 14, 0xc48a60, 0.8f);
    } else if (dim && a2_clip_y(d, 330, 360)) {
        wfs_text(d, date_s, 233, 346, 14, 0x733f20, 1.2f);
    }

    if (!dim && a2_clip_y(d, 386, 448)) {
        float s_f = ((data->time.tm_sec % 60) + data->msec * 0.001f) / 60.0f;
        if (s_f > 0.005f) {
            a2_lv_arc_opa(d, 233, 233, 206, 56, 56.0f + 68.0f * s_f, 3.4f, 0xff7b1c, LV_OPA_COVER, true);
        }
    }
}

/* ==================== 02 (69). 深海夜光 · Abyssal Diver ==================== */
static void build_diver_bg(wfp_canvas_t *c, const watchface_data_t *data) {
    bool dim = data->aod;
    wfp_clear(c);
    uint32_t lume = dim ? 0x26bfa9 : 0x62fae5;
    uint32_t glow_c = 0x2de8cf;

    if (!dim) {
        // Ceramic unidirectional 60-min dive bezel
        wfp_ring(c, 233, 233, 211, 32, 0x0e131b, 1.0f);
        wfp_ring(c, 233, 233, 227, 1.5f, 0x2b3442, 1.0f);
        wfp_ring(c, 233, 233, 194, 1.4f, 0x262f3c, 1.0f);
        wfp_arc(c, 233, 233, 224, -90, 0, 3.6f, 0x38f2d8, 1.0f, false);
        for (int i = 1; i < 60; ++i) {
            float turn = i / 60.0f;
            if ((i % 10) != 0 && (i <= 15 || (i % 5) == 0)) {
                wfs_point_t a = a2_polar(233, 233, (i % 5 == 0) ? 202 : 207, turn);
                wfs_point_t b = a2_polar(233, 233, 220, turn);
                wfp_seg(c, a.x, a.y, b.x, b.y, (i % 5 == 0) ? 2.6f : 1.5f,
                        i <= 15 ? 0x58f8e2 : 0x6e7d91, 1.0f, false);
            }
        }
        for (int i = 0; i < 60; ++i) {
            float turn = i / 60.0f;
            wfs_point_t a = a2_polar(233, 233, (i % 5 == 0) ? 182 : 185, turn);
            wfs_point_t b = a2_polar(233, 233, 190, turn);
            wfp_seg(c, a.x, a.y, b.x, b.y, (i % 5 == 0) ? 1.8f : 1.0f,
                    (i % 5 == 0) ? 0x828fa2 : 0x323b47, 1.0f, false);
        }
        // 3 o'clock cyclops date frame
        wfp_rrect(c, 369, 217, 36, 32, 7.0f, 0x161e28, 0x0c1118, 0x627287, 0.9f, 0.10f);
        // Bottom reserve arc
        wfp_arc(c, 233, 233, 122, 62, 118, 3.5f, 0x132026, 1.0f, true);
        if (data->battery_valid && data->battery > 0) {
            wfp_arc(c, 233, 233, 122, 62, 62.0f + 56.0f * (data->battery / 100.0f),
                    3.5f, a2_batt_col(data, 0x38f2d8), 1.0f, true);
        }
    }

    // 12 o'clock bezel triangle + BGW9 glowing pearl pip
    wfp_glow(c, 233, 21, 3.0f, 18.0f, glow_c, dim ? 0.25f : 0.45f);
    const float tri12[6] = {233, 35, 221, 13, 245, 13};
    wfp_poly(c, tri12, 3, dim ? 0x154d46 : 0x1d2a36, 1.0f);
    wfp_disc(c, 233, 21, 4.4f, lume, 1.0f);

    // Applied BGW9 Super-LumiNova Hour Plots WITH GENUINE SOFT CYAN BLOOM HALOS!
    for (int h = 0; h < 12; ++h) {
        if (h == 3) continue;
        float turn = h / 12.0f;
        wfs_point_t p = a2_polar(233, 233, 162, turn);
        wfp_glow(c, p.x, p.y, 6.0f, dim ? 20.0f : 28.0f, glow_c, dim ? 0.22f : 0.42f);
        if (h == 0) {
            const float t0[6] = {233, 86, 220, 60, 246, 60};
            const float ti[6] = {233, 82, 223, 62, 243, 62};
            wfp_poly(c, t0, 3, dim ? 0x1b7a6d : 0xe2e8f0, 1.0f);
            wfp_poly(c, ti, 3, lume, 1.0f);
        } else if (h == 6 || h == 9) {
            float bx = (h == 6) ? 227.0f : 58.0f, by = (h == 6) ? 382.0f : 227.0f;
            float bw = (h == 6) ? 12.0f : 26.0f, bh = (h == 6) ? 26.0f : 12.0f;
            wfp_rrect(c, bx, by, bw, bh, 3.0f, lume, lume, dim ? 0x1b7a6d : 0xe2e8f0, 1.0f, 0.0f);
        } else {
            wfp_disc(c, p.x, p.y, 9.6f, dim ? 0x1b7a6d : 0xe2e8f0, 1.0f);
            wfp_disc(c, p.x, p.y, 7.6f, lume, 1.0f);
        }
    }
}

static void a2_snowflake_hand(const wfs_draw_t *d, float turn, float len, float tail,
                              float w, uint32_t body, uint32_t lume) {
    float a = turn * A2_TAU, s = sinf(a), c = -cosf(a), nx = -c, ny = s;
    float p_tail_x = 233 - s * tail, p_tail_y = 233 - c * tail;
    float p_neck_x = 233 + s * (len * 0.62f), p_neck_y = 233 + c * (len * 0.62f);
    float p_mid_x = 233 + s * (len * 0.76f), p_mid_y = 233 + c * (len * 0.76f);
    float p_tip_x = 233 + s * len, p_tip_y = 233 + c * len;
    const wfs_point_t shaft[4] = {
        {p_tail_x - nx * w * 0.45f, p_tail_y - ny * w * 0.45f},
        {p_neck_x - nx * w * 0.45f, p_neck_y - ny * w * 0.45f},
        {p_neck_x + nx * w * 0.45f, p_neck_y + ny * w * 0.45f},
        {p_tail_x + nx * w * 0.45f, p_tail_y + ny * w * 0.45f},
    };
    const wfs_point_t head[4] = {
        {p_neck_x, p_neck_y},
        {p_mid_x - nx * w * 1.15f, p_mid_y - ny * w * 1.15f},
        {p_tip_x, p_tip_y},
        {p_mid_x + nx * w * 1.15f, p_mid_y + ny * w * 1.15f},
    };
    wfs_poly(d, shaft, 4, body);
    wfs_poly(d, head, 4, body);
    const wfs_point_t head_lume[4] = {
        {233 + s * (len * 0.65f), 233 + c * (len * 0.65f)},
        {p_mid_x - nx * w * 0.78f, p_mid_y - ny * w * 0.78f},
        {233 + s * (len * 0.90f), 233 + c * (len * 0.90f)},
        {p_mid_x + nx * w * 0.78f, p_mid_y + ny * w * 0.78f},
    };
    wfs_poly(d, head_lume, 4, lume);
    wfs_bar(d, 233 + s * 16.0f, 233 + c * 16.0f, p_neck_x, p_neck_y, w * 0.44f, lume);
}

static void draw_diver_fg(const wfs_draw_t *d, const watchface_data_t *data) {
    bool dim = data->aod;
    float h_t, m_t, s_t;
    a2_smooth_turns(data, &h_t, &m_t, &s_t);
    uint32_t lume = dim ? 0x26bfa9 : 0x62fae5;

    if (!dim) {
        for (int i = 10; i <= 50; i += 10) {
            char num[4];
            snprintf(num, sizeof num, "%d", i);
            wfs_point_t pt = a2_polar(233, 233, 211, i / 60.0f);
            wfs_heavy_text(d, num, pt.x, pt.y + 5, 14, i <= 15 ? 0x9ffcf0 : 0x94a3b8, 0);
        }
        if (a2_clip_y(d, 114, 154)) {
            wfs_heavy_text(d, "ABYSSAL", 233, 128, 13, 0x94a3b8, 1.6f);
            wfs_text(d, "300M · BGW9", 233, 146, 11, 0x58f8e2, 0.8f);
        }
        if (a2_clip_y(d, 218, 250)) {
            char day_s[4];
            snprintf(day_s, sizeof day_s, "%02d", data->time.tm_mday);
            wfs_heavy_text(d, day_s, 387, 239, 14, 0xf8fafc, 0);
        }
        if (a2_clip_y(d, 320, 348)) {
            char bot[24];
            if (data->weather_valid && data->battery_valid)
                snprintf(bot, sizeof bot, "%dC · %d%%", data->temperature, data->battery);
            else if (data->battery_valid) snprintf(bot, sizeof bot, "BAT %d%%", data->battery);
            else snprintf(bot, sizeof bot, "DIVE");
            wfs_text(d, bot, 233, 336, 13, 0x94a3b8, 0.8f);
        }
    }

    a2_snowflake_hand(d, h_t, 108, 22, 13.0f, dim ? 0x14453f : 0xcbd5e1, lume);
    a2_taper_hand(d, 233, 233, m_t, 160, 24, 10.6f, 3.2f, dim ? 0x14453f : 0xcbd5e1);
    a2_taper_hand(d, 233, 233, m_t, 150, -14, 5.2f, 2.0f, lume);

    if (!dim) {
        // Silky 20fps mechanical sweep seconds with glowing BGW9 lollipop!
        wfs_point_t st = a2_polar(233, 233, 174, s_t);
        wfs_point_t sb = a2_polar(233, 233, -34, s_t);
        wfs_point_t sl = a2_polar(233, 233, 128, s_t);
        wfs_bar(d, sb.x, sb.y, st.x, st.y, 1.9f, 0xe2e8f0);
        wfs_ring_opa(d, sl.x, sl.y, 12.0f, 0, 0x38f2d8, 0.30f, true);
        wfs_disc(d, sl.x, sl.y, 7.2f, 0xe2e8f0);
        wfs_disc(d, sl.x, sl.y, 5.4f, lume);
    }
    wfs_disc(d, 233, 233, 8.2f, dim ? 0x154d46 : 0xcbd5e1);
    wfs_disc(d, 233, 233, 3.4f, 0x000000);
}

/* ==================== 03 (70). 翻页机械 · Split-Flap ==================== */
static void build_braun_bg(wfp_canvas_t *c, const watchface_data_t *data) {
    bool dim = data->aod;
    wfp_clear(c);
    wfp_ring(c, 233, 233, 222, 1.3f, dim ? 0x16181e : 0x242934, 1.0f);

    if (!dim) {
        wfp_glow(c, 134, 88, 3.0f, 12.0f, 0xff5a1f, 0.35f);
        wfp_disc(c, 134, 88, 4.5f, 0xff5a1f, 1.0f);
        wfp_seg(c, 130, 114, 336, 114, 1.0f, 0x262b36, 1.0f, false);

        // Two sculpted 3D vertical-gradient rounded split-flap cards (neutral monochrome charcoal, zero green cast!)
        const float cx[2] = {55.0f, 240.0f};
        for (int i = 0; i < 2; ++i) {
            wfp_rrect(c, cx[i], 138, 171, 174, 22.0f, 0x242428, 0x0f0f12, 0x3f4048, 0.95f, 0.08f);
            // Metallic brushed side hinge tabs
            wfp_rrect(c, cx[i] - 3, 213, 8, 24, 3.0f, 0x4c4e56, 0x28292e, 0x646770, 0.75f, 0.0f);
            wfp_rrect(c, cx[i] + 166, 213, 8, 24, 3.0f, 0x4c4e56, 0x28292e, 0x646770, 0.75f, 0.0f);
        }

        // Bottom battery track & fill
        wfp_rrect(c, 189, 376, 88, 6, 3.0f, 0x1f232b, 0x181b22, 0x2c3240, 0.7f, 0.0f);
        if (data->battery_valid && data->battery > 0) {
            float bw = fmaxf(6.0f, 88.0f * (data->battery / 100.0f));
            uint32_t bc = a2_batt_col(data, 0xfacc15);
            wfp_rrect(c, 189, 376, bw, 6, 3.0f, bc, bc, bc, 0.0f, 0.0f);
        }
    } else {
        wfp_rrect(c, 55, 138, 171, 174, 22.0f, 0x000000, 0x000000, 0x262a34, 0.85f, 0.0f);
        wfp_rrect(c, 240, 138, 171, 174, 22.0f, 0x000000, 0x000000, 0x262a34, 0.85f, 0.0f);
    }
}

static void draw_braun_fg(const wfs_draw_t *d, const watchface_data_t *data) {
    bool dim = data->aod;
    int wd = LV_CLAMP(0, data->time.tm_wday, 6), mo = LV_CLAMP(0, data->time.tm_mon, 11);
    char hdr[28];
    snprintf(hdr, sizeof hdr, "%s %02d %s", k_a2_days[wd], data->time.tm_mday, k_a2_months[mo]);

    if (!dim && a2_clip_y(d, 74, 108)) {
        wfs_text(d, hdr, 224, 93, 15, 0xd4d4d8, 1.0f);
        if (data->weather_valid) {
            char t_s[12];
            snprintf(t_s, sizeof t_s, "%dC", data->temperature);
            wfs_text(d, t_s, 318, 93, 15, 0x9ca3af, 0);
        }
    }

    if (a2_clip_y(d, 136, 314)) {
        char hh[4], mm[4], ss[6];
        snprintf(hh, sizeof hh, "%02d", data->time.tm_hour % 24);
        snprintf(mm, sizeof mm, "%02d", data->time.tm_min % 60);
        snprintf(ss, sizeof ss, ":%02d", data->time.tm_sec % 60);
        // Sculpted oversized condensed numerals filling the split-flap cards
        wfs_heavy_text(d, hh, 55.0f + 85.5f, 260.0f, 96, dim ? 0x9ca3af : 0xf4f3ee, 0);
        wfs_heavy_text(d, mm, 240.0f + 85.5f, 260.0f, 96, dim ? 0x9ca3af : 0xf4f3ee, 0);

        // Realistic 3D lower-half shadow + crisp 4px black mechanical split crease
        if (!dim) {
            wfs_rect_opa(d, 57, 225, 167, 85, 18, 0x000000, 0.16f);
            wfs_rect_opa(d, 242, 225, 167, 85, 18, 0x000000, 0.16f);
        }
        wfs_rect(d, 56, 223, 169, 4, 0, 0x000000);
        wfs_rect(d, 241, 223, 169, 4, 0, 0x000000);
        if (!dim) {
            wfs_bar(d, 64, 228, 218, 228, 1.0f, 0x2b313e);
            wfs_bar(d, 249, 228, 403, 228, 1.0f, 0x2b313e);
            // Authentic 350ms split-flap shade sweep animation when a new minute flips!
            if (data->time.tm_sec == 0 && data->msec < 350u) {
                float p = (float)data->msec / 350.0f;
                float flap_h = fabsf(0.5f - p) * 160.0f;
                float fy = (p < 0.5f) ? (225.0f - flap_h) : 225.0f;
                wfs_rect_opa(d, 244, fy, 163, fmaxf(4.0f, flap_h), 10, 0x000000, 0.52f * (1.0f - p));
            }
            wfs_text(d, "24H", 78, 159, 11, 0x71717a, 0.5f);
            wfs_heavy_text(d, ss, 386, 159, 12, 0xff5a1f, 0);
        }
    }

    if (!dim && a2_clip_y(d, 334, 434)) {
        float s_f = ((data->time.tm_sec % 60) + data->msec * 0.001f) / 60.0f;
        for (int i = 0; i <= 30; ++i) {
            float frac = i / 30.0f;
            float deg = 142.0f - 104.0f * frac;
            bool maj = (i % 5) == 0;
            wfs_point_t p1 = a2_deg_pt(233, 233, maj ? 174 : 178, deg);
            wfs_point_t p2 = a2_deg_pt(233, 233, 186, deg);
            wfs_bar(d, p1.x, p1.y, p2.x, p2.y, maj ? 2.2f : 1.2f,
                    (frac <= s_f) ? 0xff5a1f : 0x2d323d);
        }
        wfs_point_t cur = a2_deg_pt(233, 233, 195, 142.0f - 104.0f * s_f);
        wfs_ring_opa(d, cur.x, cur.y, 9.0f, 0, 0xff5a1f, 0.34f, true);
        wfs_disc(d, cur.x, cur.y, 4.8f, 0xff6b2b);

        char pwr[16];
        if (data->battery_valid) snprintf(pwr, sizeof pwr, "PWR %d%%", data->battery);
        else snprintf(pwr, sizeof pwr, "PWR --");
        wfs_text(d, pwr, 233, 364, 13, 0xa1a1aa, 0.8f);
    } else if (dim && a2_clip_y(d, 336, 366)) {
        wfs_text(d, hdr, 233, 352, 13, 0x52525b, 1.0f);
    }
}

/* ==================== 04 (71). 天体月相 · Celestial Lunar ==================== */
static void build_lunar_bg(wfp_canvas_t *c, const watchface_data_t *data) {
    bool dim = data->aod;
    wfp_clear(c);
    uint32_t gold = dim ? 0x69593c : 0xd9bc82;
    uint32_t gold_dim = dim ? 0x262016 : 0x3d3524;
    float age = a2_moon_age_days(&data->time);

    wfp_ring(c, 233, 233, 218, 1.2f, gold_dim, 1.0f);
    if (!dim) {
        wfp_ring(c, 233, 233, 206, 0.9f, 0x1c1f28, 1.0f);
        for (int i = 0; i < 12; ++i) {
            wfs_point_t p = a2_polar(233, 233, 218, i / 12.0f);
            if ((i % 3) == 0) wfp_glow(c, p.x, p.y, 1.5f, 8.0f, gold, 0.35f);
            wfp_disc(c, p.x, p.y, (i % 3 == 0) ? 3.2f : 1.7f, (i % 3 == 0) ? gold : 0x6e6249, 1.0f);
        }
        static const float stars[14][3] = {
            {124,112,1.7f}, {156,86,1.2f}, {312,92,1.6f}, {344,124,1.3f}, {108,158,1.3f},
            {358,160,1.6f}, {174,152,1.1f}, {292,148,1.2f}, {136,190,1.3f}, {330,186,1.2f},
            {233,58,1.8f},  {188,68,1.0f}, {278,70,1.1f}, {92,196,1.1f}
        };
        for (int i = 0; i < 14; ++i) {
            wfp_glow(c, stars[i][0], stars[i][1], 0.5f, 4.5f, 0xefe7d6, 0.25f);
            wfp_disc(c, stars[i][0], stars[i][1], stars[i][2], 0xe8dfd0, 0.85f);
        }
        wfp_arc(c, 233, 136, 66, -210, 30, 2.2f, 0x221f18, 1.0f, true);
        wfp_arc(c, 233, 136, 66, -210, -210.0f + 240.0f * (age / 29.53f), 2.5f, gold, 1.0f, true);
    }

    // TRUE PER-PIXEL 3D SHADED ASTRONOMICAL MOON SPHERE!
    wfp_moon_sphere(c, 233, 136, 53, age, dim);
    wfp_seg(c, 74, 224, 392, 224, 1.0f, gold_dim, 1.0f, false);
}

static void draw_lunar_fg(const wfs_draw_t *d, const watchface_data_t *data) {
    bool dim = data->aod;
    uint32_t gold = dim ? 0x69593c : 0xd9bc82;
    float age = a2_moon_age_days(&data->time);

    if (!dim && a2_clip_y(d, 198, 226)) {
        char day_m[16], left_s[12], right_s[12];
        snprintf(day_m, sizeof day_m, "DAY %02d", (int)lroundf(age));
        wfs_text(d, day_m, 233, 214, 12, gold, 1.0f);
        if (data->weather_valid) snprintf(left_s, sizeof left_s, "%dC", data->temperature);
        else snprintf(left_s, sizeof left_s, "LUNAR");
        wfs_text(d, left_s, 108, 214, 12, 0x9aa3b2, 0.5f);
        if (data->battery_valid) snprintf(right_s, sizeof right_s, "%d%%", data->battery);
        else snprintf(right_s, sizeof right_s, "--");
        wfs_text(d, right_s, 360, 214, 12, a2_batt_col(data, 0x9aa3b2), 0.5f);
    }

    if (a2_clip_y(d, 234, 380)) {
        char tm_s[8];
        wfs_time(data, tm_s, sizeof tm_s);
        wfs_text(d, tm_s, 233, 318, 96, dim ? 0xa69d8c : 0xf6f2e9, 0);
        int wd = LV_CLAMP(0, data->time.tm_wday, 6), mo = LV_CLAMP(0, data->time.tm_mon, 11);
        char d_s[24];
        snprintf(d_s, sizeof d_s, "%s · %s %02d", k_a2_days[wd], k_a2_months[mo], data->time.tm_mday);
        wfs_text(d, d_s, 233, 364, 14, gold, 1.2f);
    }

    if (!dim) {
        // 20fps silky orbiting shooting-star comet with smooth multi-layer tail!
        float s_f = ((data->time.tm_sec % 60) + data->msec * 0.001f) / 60.0f;
        float head_deg = s_f * 360.0f - 90.0f;
        for (int k = 0; k < 5; ++k) {
            float a0 = head_deg - (k + 1) * 7.0f;
            float a1 = head_deg - k * 7.0f;
            lv_opa_t op = (lv_opa_t)(160 - k * 30);
            a2_lv_arc_opa(d, 233, 233, 218, a0, a1, 3.0f - k * 0.35f, 0xe8ce94, op, true);
        }
        wfs_point_t st = a2_polar(233, 233, 218, s_f);
        wfs_ring_opa(d, st.x, st.y, 9.5f, 0, 0xd9bc82, 0.34f, true);
        wfs_disc(d, st.x, st.y, 4.8f, 0xfff8e6);
    }
}

/* ==================== 05 (72). 夜视战术 · Phosphor Ops ==================== */
static void build_tactical_bg(wfp_canvas_t *c, const watchface_data_t *data) {
    bool dim = data->aod;
    wfp_clear(c);
    uint32_t grn = dim ? 0x15804a : 0x22e584;
    uint32_t grn_mid = dim ? 0x0b3d24 : 0x10663b;
    uint32_t grn_dim = 0x0a2618;

    if (!dim) {
        // Subtle night-vision phosphor ambient glow behind center readout
        wfp_glow(c, 214, 224, 18.0f, 146.0f, 0x14b868, 0.14f);
        wfp_ring(c, 233, 233, 222, 1.3f, grn_dim, 1.0f);
        wfp_ring(c, 233, 233, 198, 1.0f, grn_dim, 1.0f);
        for (int i = 0; i < 60; ++i) {
            if ((i % 15) == 0) continue;
            bool is5 = (i % 5) == 0;
            wfs_point_t a = a2_polar(233, 233, is5 ? 202 : 208, i / 60.0f);
            wfs_point_t b = a2_polar(233, 233, 217, i / 60.0f);
            wfp_seg(c, a.x, a.y, b.x, b.y, is5 ? 2.0f : 1.0f, is5 ? grn_mid : 0x0d3621, 1.0f, false);
        }
        // Tactical corner brackets
        wfp_seg(c, 82, 146, 100, 146, 1.8f, grn_mid, 1.0f, false);
        wfp_seg(c, 82, 146, 82, 164, 1.8f, grn_mid, 1.0f, false);
        wfp_seg(c, 384, 146, 366, 146, 1.8f, grn_mid, 1.0f, false);
        wfp_seg(c, 384, 146, 384, 164, 1.8f, grn_mid, 1.0f, false);
        wfp_seg(c, 82, 306, 100, 306, 1.8f, grn_mid, 1.0f, false);
        wfp_seg(c, 82, 306, 82, 288, 1.8f, grn_mid, 1.0f, false);
        wfp_seg(c, 384, 306, 366, 306, 1.8f, grn_mid, 1.0f, false);
        wfp_seg(c, 384, 306, 384, 288, 1.8f, grn_mid, 1.0f, false);

        // Sleek rounded framed seconds bay (ZERO square corners!)
        wfp_rrect(c, 328, 188, 54, 64, 10.0f, 0x072114, 0x04140c, 0x167847, 0.95f, 0.05f);
        wfp_seg(c, 100, 286, 366, 286, 1.0f, grn_dim, 1.0f, false);

        // 10-cell illuminated emerald battery gauge
        int lit = data->battery_valid ? (data->battery + 5) / 10 : 0;
        uint32_t bcol = a2_batt_col(data, grn);
        for (int k = 0; k < 10; ++k) {
            wfp_rrect(c, 110 + k * 10, 326, 7.5f, 13.0f, 2.0f,
                      k < lit ? bcol : 0x0c2b1c, k < lit ? bcol : 0x092015, 0, 0.0f, 0.0f);
        }
    } else {
        for (int i = 0; i < 4; ++i) {
            wfs_point_t a = a2_polar(233, 233, 200, i / 4.0f);
            wfs_point_t b = a2_polar(233, 233, 214, i / 4.0f);
            wfp_seg(c, a.x, a.y, b.x, b.y, 2.0f, grn_mid, 1.0f, false);
        }
    }
}

static void draw_tactical_fg(const wfs_draw_t *d, const watchface_data_t *data) {
    bool dim = data->aod;
    uint32_t grn = dim ? 0x15804a : 0x22e584;
    uint32_t grn_mid = dim ? 0x0b3d24 : 0x10663b;

    if (!dim) {
        static const char *const card[4] = {"N", "E", "S", "W"};
        for (int i = 0; i < 4; ++i) {
            wfs_point_t p = a2_polar(233, 233, 210, i / 4.0f);
            wfs_heavy_text(d, card[i], p.x, p.y + 5, 13, i == 0 ? 0xf59e0b : grn, 0);
        }
        // Silky 20fps emerald seconds track & glowing beacon tip!
        float s_f = ((data->time.tm_sec % 60) + data->msec * 0.001f) / 60.0f;
        if (s_f > 0.003f) {
            a2_lv_arc_opa(d, 233, 233, 194, -90, -90.0f + s_f * 360.0f, 3.2f, grn, LV_OPA_COVER, true);
        }
        wfs_point_t sp = a2_polar(233, 233, 194, s_f);
        wfs_ring_opa(d, sp.x, sp.y, 8.5f, 0, grn, 0.36f, true);
        wfs_disc(d, sp.x, sp.y, 4.0f, 0xc6fceb);

        if (a2_clip_y(d, 96, 146)) {
            int wd = LV_CLAMP(0, data->time.tm_wday, 6), mo = LV_CLAMP(0, data->time.tm_mon, 11);
            char hdr[28];
            snprintf(hdr, sizeof hdr, "%s %02d // %s", k_a2_months[mo], data->time.tm_mday, k_a2_days[wd]);
            wfs_heavy_text(d, hdr, 233, 110, 13, grn, 1.0f);
            wfs_text(d, data->wifi ? "LINK · ACTIVE" : "LINK · OFFLINE", 233, 132, 11,
                     data->wifi ? 0x5eead4 : 0x52655d, 0.8f);
        }
    }

    if (a2_clip_y(d, 168, 272)) {
        char tm_s[8];
        wfs_time(data, tm_s, sizeof tm_s);
        wfs_heavy_text(d, tm_s, dim ? 233 : 204, 250, 96, grn, 0);
        if (!dim) {
            char ss[4];
            snprintf(ss, sizeof ss, "%02d", data->time.tm_sec % 60);
            wfs_text(d, ss, 355, 224, 30, 0xa7f3d0, 0);
            wfs_text(d, "SEC", 355, 244, 10, 0x34d399, 0.8f);
        }
    }

    if (!dim && a2_clip_y(d, 298, 390)) {
        char pwr[16], env[16], rng[20];
        if (data->battery_valid) snprintf(pwr, sizeof pwr, "PWR %02d%%", data->battery);
        else snprintf(pwr, sizeof pwr, "PWR --");
        wfs_heavy_text(d, pwr, 158, 316, 13, 0x6ee7b7, 0.6f);
        if (data->weather_valid) {
            snprintf(env, sizeof env, "ENV %dC", data->temperature);
            snprintf(rng, sizeof rng, "L%d / H%d", data->low, data->high);
        } else {
            snprintf(env, sizeof env, "24H OPS");
            snprintf(rng, sizeof rng, "%s %02d", k_a2_months[LV_CLAMP(0, data->time.tm_mon, 11)], data->time.tm_mday);
        }
        wfs_heavy_text(d, env, 312, 316, 13, 0xf59e0b, 0.6f);
        wfs_text(d, rng, 312, 338, 12, 0x64748b, 0.5f);
        wfs_heavy_text(d, "OPS-05 · NIGHT", 233, 378, 12, grn_mid, 1.2f);
    }
}

/* ==================== 06 (73). 禅意单针 · Zen Single-Hand ==================== */
static void build_single_hand_bg(wfp_canvas_t *c, const watchface_data_t *data) {
    bool dim = data->aod;
    wfp_clear(c);
    uint32_t ivory = dim ? 0x8c8880 : 0xece7dd;
    uint32_t verm = dim ? 0x87241b : 0xd93829;

    // 144 crisp SDF anti-aliased 5-minute horological ticks!
    for (int i = 0; i < 144; ++i) {
        bool is_h = (i % 12) == 0;
        bool is_half = (i % 6) == 0 && !is_h;
        bool is_q = (i % 3) == 0 && !is_h && !is_half;
        if (dim && !is_h) continue;
        float turn = i / 144.0f;
        float rin = is_h ? 194.0f : (is_half ? 201.0f : (is_q ? 206.0f : 210.0f));
        wfs_point_t a = a2_polar(233, 233, rin, turn);
        wfs_point_t b = a2_polar(233, 233, 218.0f, turn);
        wfp_seg(c, a.x, a.y, b.x, b.y, is_h ? 2.4f : (is_half ? 1.5f : 1.0f),
                is_h ? ivory : (is_half ? 0x6d6b66 : 0x363840), 1.0f, false);
    }

    if (!dim) {
        wfp_ring(c, 233, 233, 142, 1.0f, 0x1d1f26, 1.0f);
        // Sculpted Vermilion Hanko Seal with soft warm crimson glow
        wfp_glow(c, 233, 320, 8.0f, 34.0f, verm, 0.28f);
        wfp_rrect(c, 215, 302, 36, 36, 6.0f, 0xe64132, 0xc22a1d, 0xf26457, 0.45f, 0.08f);
        wfp_arc(c, 233, 233, 142, 72, 108, 2.4f, 0x17181d, 1.0f, true);
        if (data->battery_valid && data->battery > 0) {
            wfp_arc(c, 233, 233, 142, 72, 72.0f + 36.0f * (data->battery / 100.0f),
                    2.4f, a2_batt_col(data, 0x6d6a63), 1.0f, true);
        }
    }
}

static void draw_single_hand_fg(const wfs_draw_t *d, const watchface_data_t *data) {
    bool dim = data->aod;
    uint32_t ivory = dim ? 0x8c8880 : 0xece7dd;
    uint32_t verm = dim ? 0x87241b : 0xd93829;
    float h_t, m_t, s_t;
    a2_smooth_turns(data, &h_t, &m_t, &s_t);

    char tm_s[8];
    wfs_time(data, tm_s, sizeof tm_s);
    if (!dim) {
        for (int h = 1; h <= 12; ++h) {
            char hs[4];
            snprintf(hs, sizeof hs, "%02d", h);
            wfs_point_t p = a2_polar(233, 233, 168.0f, (h % 12) / 12.0f);
            wfs_text(d, hs, p.x, p.y + 6.0f, 15, ivory, 0);
        }
        // Silky 20fps orbiting vermilion breath pearl + trailing zen arc along r=142
        float head_deg = s_t * 360.0f - 90.0f;
        for (int k = 0; k < 4; ++k) {
            a2_lv_arc_opa(d, 233, 233, 142, head_deg - (k + 1) * 9.0f, head_deg - k * 9.0f,
                          2.2f, verm, (lv_opa_t)(135 - k * 30), true);
        }
        wfs_point_t sp = a2_polar(233, 233, 142.0f, s_t);
        wfs_ring_opa(d, sp.x, sp.y, 7.5f, 0, verm, 0.34f, true);
        wfs_disc(d, sp.x, sp.y, 3.8f, 0xff5a4f);

        if (a2_clip_y(d, 120, 144)) wfs_text(d, "KYOTO · ONE HAND", 233, 134, 11, 0x615f59, 1.4f);
        if (a2_clip_y(d, 304, 370)) {
            char ds[4], whisper[24];
            snprintf(ds, sizeof ds, "%02d", data->time.tm_mday);
            wfs_heavy_text(d, ds, 233, 326, 14, 0xfaf8f5, 0);
            if (data->weather_valid) snprintf(whisper, sizeof whisper, "%s · %dC", tm_s, data->temperature);
            else snprintf(whisper, sizeof whisper, "%s", tm_s);
            wfs_text(d, whisper, 233, 358, 12, 0x6b6862, 0.8f);
        }
    } else if (a2_clip_y(d, 328, 356)) {
        wfs_text(d, tm_s, 233, 344, 14, 0x4f4d48, 1.2f);
    }

    a2_taper_hand(d, 233, 233, h_t, 206, 42, 8.2f, 2.4f, ivory);
    wfs_point_t cw = a2_polar(233, 233, -50.0f, h_t);
    wfs_disc(d, cw.x, cw.y, 10.2f, verm);
    wfs_disc(d, cw.x, cw.y, 6.2f, 0x000000);
    wfs_disc(d, 233, 233, 8.4f, ivory);
    wfs_disc(d, 233, 233, 3.6f, verm);
}

/* ==================== 07 (74). 陀飞轮镂空 · Tourbillon ==================== */
static void build_tourbillon_bg(wfp_canvas_t *c, const watchface_data_t *data) {
    bool dim = data->aod;
    wfp_clear(c);
    uint32_t gold = dim ? 0x7a5d3e : 0xe0b07a;
    uint32_t gold_hi = dim ? 0x967652 : 0xf7dec0;

    wfp_ring(c, 233, 233, 222, 1.5f, dim ? 0x221a12 : 0x4a3825, 1.0f);
    if (!dim) {
        wfp_ring(c, 233, 233, 206, 1.0f, 0x2b2218, 1.0f);
        for (int i = 0; i < 60; ++i) {
            bool maj = (i % 5) == 0;
            wfs_point_t a = a2_polar(233, 233, maj ? 206 : 211, i / 60.0f);
            wfs_point_t b = a2_polar(233, 233, 219, i / 60.0f);
            wfp_seg(c, a.x, a.y, b.x, b.y, maj ? 2.0f : 1.0f, maj ? gold : 0x4a3c2c, 1.0f, false);
        }
        // Sculpted chamfered dark skeletal bridge + glossy blued-steel slotted screws
        wfp_arc(c, 233, 233, 128, -155, -25, 11.0f, 0x14171f, 1.0f, true);
        wfp_arc(c, 233, 233, 133.5f, -155, -25, 1.1f, 0x45392a, 1.0f, false);
        wfp_arc(c, 233, 233, 122.5f, -155, -25, 1.0f, 0x29231c, 1.0f, false);
        static const float screw_deg[5] = {-145, -90, -35, 25, 155};
        for (int i = 0; i < 5; ++i) {
            wfs_point_t sp = a2_deg_pt(233, 233, 128, screw_deg[i]);
            wfp_glow(c, sp.x, sp.y, 1.0f, 9.0f, 0x3b82f6, 0.30f);
            wfp_disc(c, sp.x, sp.y, 4.4f, 0x3b82f6, 1.0f);
            wfp_seg(c, sp.x - 2.6f, sp.y - 1.3f, sp.x + 2.6f, sp.y + 1.3f, 1.1f, 0x0b1526, 1.0f, false);
        }
        // 12 o'clock power-reserve fan arc
        wfp_arc(c, 233, 152, 34, -155, -25, 3.2f, 0x211b15, 1.0f, true);
        if (data->battery_valid && data->battery > 0) {
            wfp_arc(c, 233, 152, 34, -155, -155.0f + 130.0f * (data->battery / 100.0f),
                    3.2f, a2_batt_col(data, gold), 1.0f, true);
        }
    }

    // Faceted rose-gold baton hour indices
    for (int h = 0; h < 12; ++h) {
        if (h == 6) continue;
        float turn = h / 12.0f;
        if (h == 0) {
            wfp_seg(c, 228.5f, 33, 228.5f, 63, 3.8f, gold_hi, 1.0f, false);
            wfp_seg(c, 237.5f, 33, 237.5f, 63, 3.8f, gold_hi, 1.0f, false);
        } else {
            wfs_point_t a = a2_polar(233, 233, 178, turn), b = a2_polar(233, 233, 200, turn);
            wfp_seg(c, a.x, a.y, b.x, b.y, (h % 3 == 0) ? 4.2f : 2.6f, gold, 1.0f, false);
        }
    }

    // 6 o'clock recessed tourbillon well with warm golden depth glow & rose-gold bezel
    float ty = 324.0f, tr = 56.0f;
    if (!dim) wfp_glow(c, 233, ty, 12.0f, tr + 14.0f, 0xc69358, 0.20f);
    wfp_disc(c, 233, ty, tr, 0x06070a, 1.0f);
    wfp_ring(c, 233, ty, tr, 2.4f, dim ? 0x3a2b1c : gold, 1.0f);
    if (!dim) {
        wfp_ring(c, 233, ty, tr - 5, 1.0f, 0x362d23, 1.0f);
        for (int i = 0; i < 12; ++i) {
            wfs_point_t a = a2_polar(233, ty, tr - 5, i / 12.0f);
            wfs_point_t b = a2_polar(233, ty, tr - 1, i / 12.0f);
            wfp_seg(c, a.x, a.y, b.x, b.y, 1.2f, gold_hi, 1.0f, false);
        }
    }
}

static void a2_open_hand(const wfs_draw_t *d, float turn, float len, float w, uint32_t col) {
    a2_taper_hand(d, 233, 233, turn, len, 22, w * 2.0f, w * 1.1f, col);
    a2_taper_hand(d, 233, 233, turn, len * 0.72f, 14, w * 1.1f, w * 0.55f, 0x060709);
    wfs_point_t ring = a2_polar(233, 233, len * 0.78f, turn);
    wfs_disc(d, ring.x, ring.y, w * 1.35f, col);
    wfs_disc(d, ring.x, ring.y, w * 0.72f, 0x000000);
}

static void draw_tourbillon_fg(const wfs_draw_t *d, const watchface_data_t *data) {
    bool dim = data->aod;
    float h_t, m_t, s_t;
    a2_smooth_turns(data, &h_t, &m_t, &s_t);
    uint32_t gold = dim ? 0x7a5d3e : 0xe0b07a;
    uint32_t gold_hi = dim ? 0x967652 : 0xf7dec0;

    if (!dim && a2_clip_y(d, 82, 166)) {
        wfs_text(d, "ATELIER · GENEVE", 233, 96, 11, gold, 1.2f);
        char bp[8];
        if (data->battery_valid) snprintf(bp, sizeof bp, "%d%%", data->battery);
        else snprintf(bp, sizeof bp, "--");
        wfs_text(d, bp, 233, 152, 11, 0x9ca3af, 0);
    }

    // 6 o'clock REAL 20fps High-Beat Oscillating Golden Balance Wheel + Continuously Spinning 3-Arm Cage!
    float ty = 324.0f;
    if (a2_clip_y(d, 266, 382)) {
        if (!dim) {
            float t = data->anim_ms * 0.001f;
            // Smooth 2.2Hz mechanical balance wheel harmonic beat (visibly alive at 20fps AND 1Hz host!)
            float osc = sinf(t * 14.2f) * 0.16f;
            a2_lv_arc_opa(d, 233, ty, 32, 0, 360, 3.4f, 0xebb97f, LV_OPA_COVER, false);
            for (int k = 0; k < 3; ++k) {
                wfs_point_t p = a2_polar(233, ty, 32, k / 3.0f + osc);
                wfs_bar(d, 233, ty, p.x, p.y, 2.0f, 0xc9965c);
            }
            a2_lv_arc_opa(d, 233, ty, 15, 0, 360, 1.3f, 0x60a5fa, LV_OPA_90, false);
            a2_lv_arc_opa(d, 233, ty, 21, 0, 360, 1.1f, 0x60a5fa, LV_OPA_60, false);

            // Silky 60-second continuously rotating tourbillon cage
            a2_lv_arc_opa(d, 233, ty, 44, 0, 360, 2.2f, 0xb8c4d4, LV_OPA_COVER, false);
            for (int k = 0; k < 3; ++k) {
                wfs_point_t p = a2_polar(233, ty, 44, s_t + k / 3.0f);
                wfs_bar(d, 233, ty, p.x, p.y, 3.0f, k == 0 ? 0xfff1dc : 0xe2e8f0);
                wfs_disc(d, p.x, p.y, k == 0 ? 4.4f : 2.6f, k == 0 ? A2_RED : 0x3b82f6);
            }
            wfs_ring_opa(d, 233, ty, 11.0f, 0, 0xf43f5e, 0.36f, true);
            wfs_disc(d, 233, ty, 6.6f, 0xe11d48);
            wfs_disc(d, 233, ty, 2.6f, 0xffe4e6);
        } else {
            for (int k = 0; k < 3; ++k) {
                wfs_point_t p = a2_polar(233, ty, 40, k / 3.0f);
                wfs_bar(d, 233, ty, p.x, p.y, 1.5f, 0x4d3a27);
            }
            wfs_disc(d, 233, ty, 4.0f, 0x6b1c2e);
        }
    }

    a2_open_hand(d, h_t, 118, 5.0f, gold_hi);
    a2_open_hand(d, m_t, 168, 4.0f, gold_hi);
    wfs_disc(d, 233, 233, 8.4f, gold);
    wfs_disc(d, 233, 233, 3.4f, 0x000000);
}

/* ==================== 08 (75). 磷光示波器 · Vector CRT ==================== */
static void build_oscillo_bg(wfp_canvas_t *c, const watchface_data_t *data) {
    bool dim = data->aod;
    wfp_clear(c);
    if (!dim) {
        // Subtle Tektronix CRT phosphor vignette glow inside circular bezel
        wfp_glow(c, 233, 233, 40.0f, 224.0f, 0x00a896, 0.14f);
        for (int g = 73; g <= 393; g += 40) {
            float half = sqrtf(fmaxf(0.0f, 220.0f * 220.0f - (float)((g - 233) * (g - 233))));
            wfp_seg(c, (float)g, 233 - half, (float)g, 233 + half, 1.0f, 0x0d3630, 0.85f, false);
            wfp_seg(c, 233 - half, (float)g, 233 + half, (float)g, 1.0f, 0x0d3630, 0.85f, false);
        }
        for (int t = 53; t <= 413; t += 10) {
            wfp_seg(c, (float)t, 239, (float)t, 247, 1.0f, 0x1c7569, 0.9f, false);
        }
        // Keep vertical center scale ticks strictly inside the oscilloscope trace band (never crossing 10:08 or PWR!)
        for (int t = 198; t <= 288; t += 10) {
            wfp_seg(c, 229, (float)t, 237, (float)t, 1.0f, 0x1c7569, 0.9f, false);
        }
    }
    wfp_seg(c, 30, 243, 436, 243, 1.2f, dim ? 0x0d332d : 0x1d7569, 1.0f, false);
    wfp_ring(c, 233, 233, 222, 1.5f, dim ? 0x0a221f : 0x14574e, 1.0f);
    if (!dim) wfp_seg(c, 133, 392, 333, 392, 3.0f, 0x0e302c, 1.0f, false);
}

// Per-pixel glowing dual-channel CRT waveform rendered into compact PSRAM strip (y=192..295) at 20fps!
static void a2_render_crt_strip(const wfs_draw_t *d, const a2_cache_t *bg, const watchface_data_t *data) {
    if (!bg || !bg->valid || !bg->pixels) return;
    int slot = (d->size <= 233) ? 1 : 0;
    int y0_px = wfs_scaled(d, 192.0f);
    int h_px = wfs_scaled(d, 104.0f);
    if (y0_px < 0) y0_px = 0;
    if (y0_px + h_px > d->size) h_px = d->size - y0_px;
    if (h_px <= 0) return;

    a2_wave_cache_t *wc = &s_wave[slot];
    bool swapped = bg->key.swapped;
    bool rebuild = !(wc->valid && wc->pixels && wc->alloc_w == d->size && wc->alloc_h == h_px &&
                     wc->swapped == swapped && wc->anim_ms == data->anim_ms &&
                     wc->hour == data->time.tm_hour && wc->min == data->time.tm_min);
    if (rebuild) {
        if (!wc->pixels || wc->alloc_w != d->size || wc->alloc_h != h_px) {
            a2_psram_free(wc->pixels);
            wc->pixels = a2_psram_alloc((size_t)d->size * (size_t)h_px * sizeof(uint16_t));
            wc->alloc_w = wc->pixels ? d->size : 0;
            wc->alloc_h = wc->pixels ? h_px : 0;
        }
        if (!wc->pixels) return;
        // Start from exact static CRT graticule backdrop slice (<0.3ms memcpy!)
        memcpy(wc->pixels, bg->pixels + (size_t)y0_px * (size_t)d->size,
               (size_t)d->size * (size_t)h_px * sizeof(uint16_t));

        // Draw smooth continuous per-column glowing dual-channel CRT phosphor traces!
        float sc = d->size / 466.0f;
        float phase = (data->anim_ms * 0.001f) * 3.1f;
        int x_lo = wfs_scaled(d, 34.0f), x_hi = wfs_scaled(d, 432.0f);
        float inv_span = 1.0f / fmaxf(1.0f, (float)(x_hi - x_lo));
        float mid_y = 243.0f * sc - (float)y0_px;

        wfp_canvas_t strip = { .pixels = wc->pixels, .size = d->size, .scale = sc, .swapped = swapped };
        (void)strip;
        // Local pixel writer directly into strip (y in 0..h_px-1)
        for (int ch = 0; ch < 2; ++ch) {
            float f1 = ch ? 3.0f : 2.0f, f2 = ch ? 7.0f : 5.0f;
            float amp = (ch ? 43.0f : 31.0f) * sc;
            float ph = ch ? phase : phase * 0.65f;
            int prev_y = (int)lroundf(mid_y);
            int spread = ch ? (d->size > 233 ? 5 : 3) : (d->size > 233 ? 2 : 1);
            for (int x = x_lo; x <= x_hi; ++x) {
                float u = (float)(x - x_lo) * inv_span;
                float env = sinf(u * A2_PI);
                float fy = mid_y + env * amp * (0.68f * sinf(u * A2_TAU * f1 - ph) +
                                                0.32f * sinf(u * A2_TAU * f2 + ph * 1.65f));
                int iy = (int)lroundf(fy);
                int y_a = LV_MIN(prev_y, iy), y_b = LV_MAX(prev_y, iy);
                if (x == x_lo) { y_a = y_b = iy; }
                prev_y = iy;
                for (int y = LV_MAX(0, y_a - spread); y <= LV_MIN(h_px - 1, y_b + spread); ++y) {
                    int dist = (y < y_a) ? (y_a - y) : (y > y_b ? (y - y_b) : 0);
                    uint16_t *dst = &wc->pixels[y * d->size + x];
                    uint16_t raw = swapped ? (uint16_t)((*dst >> 8) | (*dst << 8)) : *dst;
                    uint32_t dr = (raw >> 8) & 0xf8u, dg = (raw >> 3) & 0xfcu, db = (raw << 3) & 0xf8u;
                    uint32_t ar, ag, ab;
                    if (ch == 0) {
                        uint32_t k = (dist == 0) ? 140u : (dist == 1 ? 65u : 25u);
                        ar = 56u * k / 255u; ag = 189u * k / 255u; ab = 248u * k / 255u;
                    } else if (dist == 0) {
                        ar = 215u; ag = 255u; ab = 246u; // incandescent white-cyan CRT core!
                    } else {
                        uint32_t k = (uint32_t)((spread + 1 - dist) * (spread + 1 - dist) * 210 / ((spread + 1) * (spread + 1)));
                        ar = 0u; ag = 245u * k / 255u; ab = 212u * k / 255u;
                    }
                    uint32_t nr = dr + ar; if (nr > 255u) nr = 255u;
                    uint32_t ng = dg + ag; if (ng > 255u) ng = 255u;
                    uint32_t nb = db + ab; if (nb > 255u) nb = 255u;
                    uint16_t out = (uint16_t)(((nr & 0xf8u) << 8) | ((ng & 0xfcu) << 3) | (nb >> 3));
                    *dst = swapped ? (uint16_t)((out >> 8) | (out << 8)) : out;
                }
            }
        }
        wc->size = d->size; wc->swapped = swapped; wc->anim_ms = data->anim_ms;
        wc->hour = data->time.tm_hour; wc->min = data->time.tm_min; wc->valid = true;
        wc->dsc = (lv_image_dsc_t){
            .header = {
                .magic = LV_IMAGE_HEADER_MAGIC,
                .cf = swapped ? LV_COLOR_FORMAT_RGB565_SWAPPED : LV_COLOR_FORMAT_RGB565,
                .w = (uint32_t)d->size,
                .h = (uint32_t)h_px,
                .stride = (uint32_t)(d->size * 2),
            },
            .data_size = (uint32_t)(d->size * h_px * 2),
            .data = (const uint8_t *)wc->pixels,
        };
    }

    lv_draw_image_dsc_t idsc;
    lv_draw_image_dsc_init(&idsc);
    idsc.src = &wc->dsc;
    lv_area_t area = { d->x, d->y + y0_px, d->x + d->size - 1, d->y + y0_px + h_px - 1 };
    lv_draw_image(d->layer, &idsc, &area);
}

static void draw_oscillo_fg(const wfs_draw_t *d, const a2_cache_t *bg, const watchface_data_t *data) {
    bool dim = data->aod;
    uint32_t cyan = dim ? 0x0e7469 : 0x00f5d4;

    if (!dim && a2_clip_y(d, 190, 298)) {
        a2_render_crt_strip(d, bg, data);
    }

    if (!dim && a2_clip_y(d, 62, 92)) {
        int wd = LV_CLAMP(0, data->time.tm_wday, 6), mo = LV_CLAMP(0, data->time.tm_mon, 11);
        char hdr[32];
        snprintf(hdr, sizeof hdr, "CH1 2.0V · %s %s %02d", k_a2_days[wd], k_a2_months[mo], data->time.tm_mday);
        wfs_heavy_text(d, hdr, 233, 78, 12, 0x2dd4bf, 0.6f);
    }

    if (a2_clip_y(d, 96, 232)) {
        char tm_s[8];
        wfs_time(data, tm_s, sizeof tm_s);
        wfs_heavy_text(d, tm_s, 233, dim ? 216 : 184, 96, cyan, 0);
    }

    if (!dim && a2_clip_y(d, 306, 404)) {
        char ss[6], bp[8], tp[8];
        snprintf(ss, sizeof ss, ":%02d", data->time.tm_sec % 60);
        if (data->battery_valid) snprintf(bp, sizeof bp, "%d%%", data->battery);
        else snprintf(bp, sizeof bp, "--");
        if (data->weather_valid) snprintf(tp, sizeof tp, "%dC", data->temperature);
        else snprintf(tp, sizeof tp, "24H");

        wfs_text(d, ss, 134, 342, 30, 0x5eead4, 0);
        wfs_heavy_text(d, bp, 233, 336, 14, a2_batt_col(data, 0xfacc15), 0);
        wfs_heavy_text(d, tp, 332, 336, 14, 0x38bdf8, 0);
        wfs_text(d, "SEC", 134, 362, 11, 0x47766f, 0.8f);
        wfs_text(d, "PWR", 233, 362, 11, 0x47766f, 0.8f);
        wfs_text(d, "TEMP", 332, 362, 11, 0x47766f, 0.8f);

        float frac = ((data->time.tm_sec % 60) + data->msec * 0.001f) / 60.0f;
        float bx = 133.0f + 200.0f * frac;
        wfs_bar(d, 133, 392, bx, 392, 3.0f, 0x00f5d4);
        wfs_ring_opa(d, bx, 392, 8.0f, 0, 0x00f5d4, 0.35f, true);
        wfs_disc(d, bx, 392, 4.2f, 0xccfbf1);
    }
}

/* ==================== 09 (76). 环球双时 · Worldtimer GMT ==================== */
static void build_world_gmt_bg(wfp_canvas_t *c, const watchface_data_t *data) {
    bool dim = data->aod;
    wfp_clear(c);
    if (!dim) {
        wfp_ring(c, 233, 233, 224, 1.3f, 0x263144, 1.0f);
        // Sculpted Batman/GMT bi-color cobalt night & warm bronze day 24H bezel ring
        wfp_arc(c, 233, 233, 174, 180, 360, 26.0f, 0x0e284d, 1.0f, false);
        wfp_arc(c, 233, 233, 174, 0, 180, 26.0f, 0x211b14, 1.0f, false);
        wfp_ring(c, 233, 233, 187, 1.3f, 0x354761, 1.0f);
        wfp_ring(c, 233, 233, 161, 1.3f, 0x354761, 1.0f);
        // Subtle meridian globe lines
        wfp_ring(c, 233, 233, 126, 0.9f, 0x171f2c, 1.0f);
        wfp_ring(c, 233, 233, 74, 0.8f, 0x121822, 1.0f);
        wfp_seg(c, 233, 114, 233, 352, 0.9f, 0x171f2c, 1.0f, false);
        wfp_seg(c, 114, 233, 352, 233, 0.9f, 0x171f2c, 1.0f, false);
        // Sleek rounded framed date window
        wfp_rrect(c, 211, 286, 44, 26, 7.0f, 0x18202c, 0x0d121a, 0x45556e, 0.95f, 0.08f);
    }

    for (int i = 0; i < 12; ++i) {
        wfs_point_t a = a2_polar(233, 233, (i % 3 == 0) ? 136 : 142, i / 12.0f);
        wfs_point_t b = a2_polar(233, 233, 154, i / 12.0f);
        wfp_seg(c, a.x, a.y, b.x, b.y, (i % 3 == 0) ? 3.5f : 1.9f, dim ? 0x4b5563 : 0xe2e8f0, 1.0f, false);
    }
}

static void draw_world_gmt_fg(const wfs_draw_t *d, const watchface_data_t *data) {
    bool dim = data->aod;
    float h_t, m_t, s_t;
    a2_smooth_turns(data, &h_t, &m_t, &s_t);
    int utc_h = (data->time.tm_hour + 16) % 24;
    float gmt_t = (utc_h + m_t) / 24.0f;

    if (!dim) {
        static const char *const cities[12] = {
            "BJS","TYO","SYD","NOU","AKL","HNL","LAX","NYC","RIO","LON","PAR","DXB"
        };
        for (int i = 0; i < 12; ++i) {
            wfs_point_t p = a2_polar(233, 233, 209, i / 12.0f);
            wfs_heavy_text(d, cities[i], p.x, p.y + 4.5f, 12, i == 0 ? 0xf97316 : 0x8b9ab0, 0.3f);
        }
        for (int h24 = 0; h24 < 24; h24 += 2) {
            char hs[4];
            snprintf(hs, sizeof hs, "%d", h24 == 0 ? 24 : h24);
            wfs_point_t p = a2_polar(233, 233, 174, h24 / 24.0f);
            wfs_heavy_text(d, hs, p.x, p.y + 4.5f, 12,
                           (h24 >= 18 || h24 <= 6) ? 0x93c5fd : 0xfcd34d, 0);
        }
        if (a2_clip_y(d, 162, 188)) {
            char utc_s[16];
            snprintf(utc_s, sizeof utc_s, "UTC %02d:%02d", utc_h, data->time.tm_min % 60);
            wfs_heavy_text(d, utc_s, 233, 178, 12, 0xf97316, 0.6f);
        }
        if (a2_clip_y(d, 286, 314)) {
            char ds[4];
            snprintf(ds, sizeof ds, "%02d", data->time.tm_mday);
            wfs_heavy_text(d, ds, 233, 304, 14, 0xf8fafc, 0);
        }
    }

    uint32_t gmt_col = dim ? 0x9a4312 : 0xf97316;
    wfs_point_t gp = a2_polar(233, 233, 148, gmt_t);
    wfs_bar(d, 233, 233, gp.x, gp.y, 2.6f, gmt_col);
    float ga = gmt_t * A2_TAU, gs = sinf(ga), gc = -cosf(ga), gnx = -gc, gny = gs;
    const wfs_point_t arrow[3] = {
        {233 + gs * 161, 233 + gc * 161},
        {233 + gs * 141 - gnx * 8.0f, 233 + gc * 141 - gny * 8.0f},
        {233 + gs * 141 + gnx * 8.0f, 233 + gc * 141 + gny * 8.0f},
    };
    wfs_poly(d, arrow, 3, gmt_col);

    a2_taper_hand(d, 233, 233, h_t, 98, 18, 9.2f, 4.8f, dim ? 0x9ca3af : 0xf8fafc);
    a2_taper_hand(d, 233, 233, m_t, 144, 18, 6.8f, 3.2f, dim ? 0x9ca3af : 0xf8fafc);
    if (!dim) {
        wfs_point_t st = a2_polar(233, 233, 156, s_t);
        wfs_point_t sb = a2_polar(233, 233, -28, s_t);
        wfs_bar(d, sb.x, sb.y, st.x, st.y, 1.6f, 0x38bdf8);
    }
    wfs_disc(d, 233, 233, 7.2f, 0xf8fafc);
    wfs_disc(d, 233, 233, 3.0f, 0x000000);
}

/* ==================== 10 (77). 旋盘轮字 · Orbital Discs ==================== */
static void build_disc_wheel_bg(wfp_canvas_t *c, const watchface_data_t *data) {
    bool dim = data->aod;
    wfp_clear(c);
    uint32_t red = dim ? 0x8c2220 : A2_RED;

    // Sculpted concentric mechanical disc tracks
    wfp_ring(c, 233, 233, 224, 1.4f, 0x242832, 1.0f);
    wfp_ring(c, 233, 233, 174, 1.2f, dim ? 0x151820 : 0x2b303d, 1.0f);
    wfp_ring(c, 233, 233, 126, 1.2f, dim ? 0x151820 : 0x2b303d, 1.0f);
    wfp_ring(c, 233, 233, 82, 1.2f, dim ? 0x151820 : 0x242934, 1.0f);

    // Sleek rounded Swiss Red glass reading loupe + central vernier hairline at 12 o'clock
    float lh = dim ? 102.0f : 140.0f;
    if (!dim) wfp_glow(c, 233, 72, 12.0f, 78.0f, A2_RED, 0.14f);
    wfp_rrect(c, 198, 13, 70, lh, 16.0f, 0x1a090b, 0x0d0506, red, 1.0f, 0.06f);
    wfp_seg(c, 233, 18, 233, 13.0f + lh - 6.0f, 1.0f, red, dim ? 0.30f : 0.42f, false);
    const float ptr[6] = {233, 15, 225, 4, 241, 4};
    wfp_poly(c, ptr, 3, red, 1.0f);

    // Central recessed disc with battery reserve arc
    wfp_disc(c, 233, 233, 76, 0x06070a, 1.0f);
    wfp_ring(c, 233, 233, 76, 1.5f, dim ? 0x222630 : 0x353c4c, 1.0f);
    if (!dim) {
        wfp_arc(c, 233, 233, 66, 52, 128, 3.0f, 0x1b2029, 1.0f, true);
        if (data->battery_valid && data->battery > 0) {
            wfp_arc(c, 233, 233, 66, 52, 52.0f + 76.0f * (data->battery / 100.0f),
                    3.0f, a2_batt_col(data, red), 1.0f, true);
        }
    }
}

static void a2_wheel(const wfs_draw_t *d, int count, int step, float r, float cur_val,
                     int sz, bool heavy, uint32_t act_col, uint32_t dim_col, bool aod) {
    for (int v = 0; v < count; v += step) {
        float diff = (v - cur_val) / (float)count;
        float norm = fmodf(diff + 1.5f, 1.0f) - 0.5f;
        bool top = fabsf(norm) < (0.62f * step / (float)count);
        if (aod && !top) continue;
        wfs_point_t p = a2_polar(233, 233, r, norm);
        if (!a2_clip_y(d, p.y - 16, p.y + 16)) continue;
        char lbl[4];
        snprintf(lbl, sizeof lbl, "%02d", (count == 12 && v == 0) ? 12 : v);
        if (heavy) wfs_heavy_text(d, lbl, p.x, p.y + sz * 0.36f, sz, top ? act_col : dim_col, 0);
        else wfs_text(d, lbl, p.x, p.y + sz * 0.36f, sz, top ? act_col : dim_col, 0);
    }
}

static void draw_disc_wheel_fg(const wfs_draw_t *d, const watchface_data_t *data) {
    bool dim = data->aod;
    uint32_t red = dim ? 0x8c2220 : A2_RED;
    float s_val = dim ? 0.0f : ((data->time.tm_sec % 60) + data->msec * 0.001f);
    float m_val = (float)(data->time.tm_min % 60) + s_val / 60.0f;
    float h_val = (float)(data->time.tm_hour % 12) + m_val / 60.0f;

    a2_wheel(d, 12, 1, 199, h_val, 14, true, dim ? 0xcbd5e1 : 0xffffff, 0x525b6e, dim);
    if (!dim) {
        for (int m = 0; m < 60; ++m) {
            if ((m % 5) == 0) continue;
            float norm = fmodf(((m - m_val) / 60.0f) + 1.5f, 1.0f) - 0.5f;
            wfs_point_t a = a2_polar(233, 233, 146, norm);
            wfs_point_t b = a2_polar(233, 233, 154, norm);
            wfs_bar(d, a.x, a.y, b.x, b.y, 1.1f, 0x333a4a);
        }
    }
    a2_wheel(d, 60, 5, 150, m_val, 14, true, dim ? 0xcbd5e1 : 0xf8fafc, 0x5c667a, dim);
    if (!dim) {
        a2_wheel(d, 60, 5, 104, s_val, 12, false, 0xff7875, 0x424a5c, false);
    }

    if (a2_clip_y(d, 200, 274)) {
        char tm_s[8];
        wfs_time(data, tm_s, sizeof tm_s);
        wfs_text(d, tm_s, 233, 234, 30, dim ? 0x94a3b8 : 0xffffff, 0);
        if (!dim) {
            int wd = LV_CLAMP(0, data->time.tm_wday, 6);
            char ds[16];
            snprintf(ds, sizeof ds, "%s %02d", k_a2_days[wd], data->time.tm_mday);
            wfs_heavy_text(d, ds, 233, 260, 12, red, 0.8f);
        }
    }
}

/* ==================== 11 (78). 落日合成波 · Synth Horizon ==================== */
static void build_outrun_bg(wfp_canvas_t *c, const watchface_data_t *data) {
    bool dim = data->aod;
    wfp_clear(c);
    // TRUE PER-PIXEL ANTI-ALIASED GLOWING SYNTHWAVE SUNSET with visible iconic horizon slices above time pill!
    wfp_outrun_sun(c, 233, 188, 122, 266, dim);

    if (!dim) {
        // Radiating static perspective magenta highway rails
        for (int i = -6; i <= 6; ++i) {
            wfp_seg(c, 233.0f + i * 24.0f, 267.0f, 233.0f + i * 118.0f, 462.0f,
                    1.2f, 0xff2e63, 0.38f, false);
        }
        // Sleek compact frosted obsidian time pill leaving the upper sunset slices blazing above it!
        wfp_rrect(c, 78, 178, 310, 82, 22.0f, 0x0a0408, 0x050205, 0xff5c8a, 0.42f, 0.05f);
    }
    wfp_ring(c, 233, 233, 224, 1.5f, dim ? 0x261018 : 0x451a2e, 1.0f);
}

static void draw_outrun_fg(const wfs_draw_t *d, const watchface_data_t *data) {
    bool dim = data->aod;
    const float hor_y = 266.0f;

    // REAL 20fps continuously cruising cyan perspective grid lines!
    if (!dim && a2_clip_y(d, hor_y, 462)) {
        float scroll = fmodf((data->anim_ms * 0.001f) * 0.55f, 1.0f);
        for (int k = 0; k < 7; ++k) {
            float u = (k + scroll) / 7.0f;
            float y = hor_y + powf(u, 1.85f) * 192.0f;
            if (!a2_clip_y(d, y - 3, y + 3)) continue;
            float dy = y - 233.0f;
            if (fabsf(dy) >= 224.0f) continue;
            float half = sqrtf(224.0f * 224.0f - dy * dy);
            wfs_bar_opa(d, 233.0f - half, y, 233.0f + half, y, 1.1f + u * 1.1f, 0x00e5ff, 0.16f + u * 0.50f);
        }
    }

    if (a2_clip_y(d, 174, 266)) {
        char tm_s[8];
        wfs_time(data, tm_s, sizeof tm_s);
        wfs_heavy_text(d, tm_s, 233, 246, 96, dim ? 0xcbd5e1 : 0xffffff, 0);
    }

    if (!dim && a2_clip_y(d, 290, 352)) {
        int wd = LV_CLAMP(0, data->time.tm_wday, 6), mo = LV_CLAMP(0, data->time.tm_mon, 11);
        char l1[28], l2[28];
        snprintf(l1, sizeof l1, "%s %s %02d · :%02d", k_a2_days[wd], k_a2_months[mo],
                 data->time.tm_mday, data->time.tm_sec % 60);
        if (data->weather_valid && data->battery_valid)
            snprintf(l2, sizeof l2, "%dC // BAT %d%%", data->temperature, data->battery);
        else if (data->battery_valid) snprintf(l2, sizeof l2, "BAT %d%%", data->battery);
        else snprintf(l2, sizeof l2, "SYNTH 84");
        wfs_heavy_text(d, l1, 233, 306, 13, 0x00e5ff, 0.8f);
        wfs_heavy_text(d, l2, 233, 336, 13, 0xffd166, 0.8f);
    }
}

/* ==================== 12 (79). 深海声呐 · Deep Sonar ==================== */
static void build_sonar_bg(wfp_canvas_t *c, const watchface_data_t *data) {
    bool dim = data->aod;
    wfp_clear(c);
    if (!dim) {
        wfp_glow(c, 233, 233, 92.0f, 224.0f, 0x058c68, 0.14f);
        wfp_seg(c, 233, 14, 233, 452, 0.9f, 0x0b2e25, 1.0f, false);
        wfp_seg(c, 14, 233, 452, 233, 0.9f, 0x0b2e25, 1.0f, false);
        for (int i = 0; i < 60; ++i) {
            wfs_point_t a = a2_polar(233, 233, (i % 5 == 0) ? 210 : 215, i / 60.0f);
            wfs_point_t b = a2_polar(233, 233, 221, i / 60.0f);
            wfp_seg(c, a.x, a.y, b.x, b.y, (i % 5 == 0) ? 1.8f : 1.0f,
                    (i % 5 == 0) ? 0x19785e : 0x0e382c, 1.0f, false);
        }
    }
    wfp_ring(c, 233, 233, 222, 1.5f, dim ? 0x09241d : 0x104235, 1.0f);
    wfp_ring(c, 233, 233, 166, 1.0f, dim ? 0x071a15 : 0x0e3b2f, 1.0f);
    wfp_ring(c, 233, 233, 110, 1.0f, dim ? 0x071a15 : 0x0e3b2f, 1.0f);
    // Recessed pure-black center disc with emerald rim
    wfp_disc(c, 233, 233, 92, 0x000000, 1.0f);
    wfp_ring(c, 233, 233, 92, 1.5f, dim ? 0x0b2d24 : 0x16634d, 1.0f);
}

static void draw_sonar_fg(const wfs_draw_t *d, const watchface_data_t *data) {
    bool dim = data->aod;
    uint32_t teal = dim ? 0x0e6b52 : 0x06d6a0;
    float s_f = dim ? 0.0f : ((data->time.tm_sec % 60) + data->msec * 0.001f) / 60.0f;
    float sweep_deg = s_f * 360.0f - 90.0f;

    if (!dim) {
        // SILKY SEAMLESS NESTED-CUMULATIVE EMERALD RADAR BEAM (ZERO RADIAL SEAMS, ONLY 8 FAST ARCS!)
        static const float spans[8] = {7.0f, 15.0f, 25.0f, 37.0f, 51.0f, 67.0f, 84.0f, 102.0f};
        static const lv_opa_t opas[8] = {38, 30, 24, 18, 14, 11, 8, 6};
        for (int k = 0; k < 8; ++k) {
            a2_lv_arc_opa(d, 233, 233, 155.0f, sweep_deg - spans[k], sweep_deg, 124.0f, 0x06d6a0, opas[k], false);
        }
        // Crisp glowing leading beam line
        wfs_point_t b0 = a2_deg_pt(233, 233, 93, sweep_deg);
        wfs_point_t b1 = a2_deg_pt(233, 233, 218, sweep_deg);
        wfs_bar(d, b0.x, b0.y, b1.x, b1.y, 2.4f, 0x99f6e4);

        // Softly glowing & exponentially decaying contact blips
        static const float blips[5][2] = {
            {38.0f, 148.0f}, {124.0f, 176.0f}, {215.0f, 138.0f}, {296.0f, 184.0f}, {332.0f, 152.0f}
        };
        float cur_deg = s_f * 360.0f;
        for (int i = 0; i < 5; ++i) {
            float lag = fmodf(cur_deg - blips[i][0] + 360.0f, 360.0f);
            float inten = fmaxf(0.10f, expf(-lag / 68.0f));
            wfs_point_t bp = a2_polar(233, 233, blips[i][1], blips[i][0] / 360.0f);
            if (!a2_clip_y(d, bp.y - 14, bp.y + 14)) continue;
            wfs_ring_opa(d, bp.x, bp.y, 4.0f + 7.0f * inten, 0, 0x06d6a0, inten * 0.38f, true);
            wfs_ring_opa(d, bp.x, bp.y, 2.2f + 2.6f * inten, 0, 0xa7f3d0, inten, true);
        }

        if (a2_clip_y(d, 84, 114)) {
            int wd = LV_CLAMP(0, data->time.tm_wday, 6);
            char top[28];
            snprintf(top, sizeof top, "HDG %03d · %s %02d", (int)lroundf(cur_deg) % 360,
                     k_a2_days[wd], data->time.tm_mday);
            wfs_heavy_text(d, top, 233, 100, 12, 0x34d399, 0.8f);
        }
        if (a2_clip_y(d, 350, 380)) {
            char bot[28];
            if (data->weather_valid && data->battery_valid)
                snprintf(bot, sizeof bot, "BAT %d%% · %dC", data->battery, data->temperature);
            else if (data->battery_valid) snprintf(bot, sizeof bot, "BAT %d%%", data->battery);
            else snprintf(bot, sizeof bot, "SONAR ACTIVE");
            wfs_text(d, bot, 233, 366, 12, 0x5eead4, 0.8f);
        }
    }

    if (a2_clip_y(d, 180, 296)) {
        char tm_s[8];
        wfs_time(data, tm_s, sizeof tm_s);
        wfs_text(d, tm_s, 233, dim ? 255 : 247, 72, teal, 0);
        if (!dim) {
            char ss[6];
            snprintf(ss, sizeof ss, ":%02d", data->time.tm_sec % 60);
            wfs_heavy_text(d, ss, 233, 282, 14, 0x6ee7b7, 0.8f);
        }
    }
}

/* ==================== Partial Dirty Rects for Compact 20fps Animations ==================== */
bool watchface_atelier2_anim_dirty(int kind, lv_area_t *out) {
    if (!out) return false;
    switch (kind) {
        case 0:  *out = (lv_area_t){110, 194, 356, 446}; return true; // nixie: breathing colon + bottom sec arc
        case 2:  *out = (lv_area_t){ 48, 136, 418, 434}; return true; // braun-flip: flap fold + bottom cursor
        case 6:  *out = (lv_area_t){170, 260, 296, 388}; return true; // tourbillon: 6 o'clock cage & balance wheel
        case 7:  *out = (lv_area_t){ 24, 190, 442, 404}; return true; // oscillo: CRT wave strip + trigger bar
        case 10: *out = (lv_area_t){ 12, 267, 454, 462}; return true; // outrun-sun: scrolling perspective grid
        default: return false; // full-perimeter rotating motion (PSRAM blit is ~4ms)
    }
}

/* ==================== Unified Dispatcher ==================== */
void watchface_atelier2_render(lv_layer_t *layer, const lv_area_t *area,
                               const watchface_data_t *data, int kind, bool preview) {
    wfs_draw_t d = wfs_make(layer, area, preview);
    bool needs_build = false;
    a2_cache_t *cache = a2_acquire_cache(kind, &d, data, &needs_build);

    if (cache && needs_build) {
        wfp_canvas_t canvas = {
            .pixels = cache->pixels,
            .size = d.size,
            .scale = d.size / 466.0f,
            .swapped = cache->key.swapped,
        };
        switch (kind) {
            case 0:  build_nixie_bg(&canvas, data); break;
            case 1:  build_diver_bg(&canvas, data); break;
            case 2:  build_braun_bg(&canvas, data); break;
            case 3:  build_lunar_bg(&canvas, data); break;
            case 4:  build_tactical_bg(&canvas, data); break;
            case 5:  build_single_hand_bg(&canvas, data); break;
            case 6:  build_tourbillon_bg(&canvas, data); break;
            case 7:  build_oscillo_bg(&canvas, data); break;
            case 8:  build_world_gmt_bg(&canvas, data); break;
            case 9:  build_disc_wheel_bg(&canvas, data); break;
            case 10: build_outrun_bg(&canvas, data); break;
            case 11: build_sonar_bg(&canvas, data); break;
            default: build_nixie_bg(&canvas, data); break;
        }
    }

    a2_blit_cache(&d, cache);

    switch (kind) {
        case 0:  draw_nixie_fg(&d, data); break;
        case 1:  draw_diver_fg(&d, data); break;
        case 2:  draw_braun_fg(&d, data); break;
        case 3:  draw_lunar_fg(&d, data); break;
        case 4:  draw_tactical_fg(&d, data); break;
        case 5:  draw_single_hand_fg(&d, data); break;
        case 6:  draw_tourbillon_fg(&d, data); break;
        case 7:  draw_oscillo_fg(&d, cache, data); break;
        case 8:  draw_world_gmt_fg(&d, data); break;
        case 9:  draw_disc_wheel_fg(&d, data); break;
        case 10: draw_outrun_fg(&d, data); break;
        case 11: draw_sonar_fg(&d, data); break;
        default: draw_nixie_fg(&d, data); break;
    }
}
