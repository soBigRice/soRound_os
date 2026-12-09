#include "vehicle_dial.h"
#include "tools_ui.h"
#include "watchface_studio_fonts.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define CENTER 233
#define MOTO_Y 226
#define AUTO_Y 224
#define HORIZON_Y 198
#define HORIZON_RADIUS 112
#define GFORCE_Y 196
#define GFORCE_RADIUS 118
#define RAD (3.14159265358979323846f / 180.f)

static const vehicle_theme_t k_themes[VEHICLE_SKIN_COUNT] = {
    [VEHICLE_SKIN_GT] = {
        .bg = 0x000000, .ring = 0x242933, .card_bg = 0x0c0f14, .card_border = 0x232934,
        .txt = 0xf4f6f9, .muted = 0x8c96a6, .dock_bg = 0x12161e, .dock_border = 0x2a3140,
        .moto_low = 0xffaa3b, .moto_mid = 0xff6b2b, .moto_red = 0xff2e3b,
        .moto_off = 0x1b1d22, .moto_red_off = 0x3d1519,
        .moto_gear_bg = 0x1c120b, .moto_gear_border = 0xff8a3d, .moto_gear_txt = 0xffb86c,
        .auto_track = 0x1c2833, .auto_tick = 0x7d97ab, .auto_major = 0xdcebf5,
        .auto_red = 0xff3b30, .auto_sweep = 0x11364c,
        .auto_needle = 0xff3b30, .auto_needle_core = 0xffffff, .auto_accent = 0x7dd3fc,
        .hor_sky = 0x0b2239, .hor_ground = 0x24170e, .hor_line = 0xf8fafc,
        .hor_ladder = 0xb7d4e8, .hor_wing = 0xfacc15, .hor_accent = 0x38f2d8, .hor_roll_arc = 0x475569,
        .live = 0x38f2d8, .warn = 0xff2e3b, .gold = 0xfacc15,
        .menu_accents = { 0xff5733, 0x38bdf8, 0x38f2d8, 0xff9f0a, 0x34d399 },
    },
    [VEHICLE_SKIN_MONO] = {
        .bg = 0x000000, .ring = 0x22242a, .card_bg = 0x0a0b0e, .card_border = 0x242730,
        .txt = 0xf5f5f7, .muted = 0x7e8594, .dock_bg = 0x0d0f13, .dock_border = 0x2a2f3a,
        .moto_low = 0xe8eaef, .moto_mid = 0xf5f5f7, .moto_red = 0xe53935,
        .moto_off = 0x191b20, .moto_red_off = 0x3a1416,
        .moto_gear_bg = 0x180d0e, .moto_gear_border = 0xe53935, .moto_gear_txt = 0xff524f,
        .auto_track = 0x22252c, .auto_tick = 0x646b78, .auto_major = 0xf2f4f8,
        .auto_red = 0xe53935, .auto_sweep = 0x2e1214,
        .auto_needle = 0xe53935, .auto_needle_core = 0xffffff, .auto_accent = 0xf5f5f7,
        .hor_sky = 0x0f1218, .hor_ground = 0x1d1615, .hor_line = 0xf5f5f7,
        .hor_ladder = 0x8e96a6, .hor_wing = 0xe53935, .hor_accent = 0xf5f5f7, .hor_roll_arc = 0x3f4552,
        .live = 0xf5f5f7, .warn = 0xe53935, .gold = 0xe53935,
        .menu_accents = { 0xe53935, 0xf5f5f7, 0xe53935, 0xf5f5f7, 0xe53935 },
    },
    [VEHICLE_SKIN_HUD] = {
        .bg = 0x000000, .ring = 0x122938, .card_bg = 0x050c12, .card_border = 0x153447,
        .txt = 0xecfeff, .muted = 0x5f8799, .dock_bg = 0x07141d, .dock_border = 0x194057,
        .moto_low = 0x00e5ff, .moto_mid = 0x38bdf8, .moto_red = 0xff2a5f,
        .moto_off = 0x0b1e28, .moto_red_off = 0x360c1a,
        .moto_gear_bg = 0x061c26, .moto_gear_border = 0x00e5ff, .moto_gear_txt = 0x00e5ff,
        .auto_track = 0x0d2633, .auto_tick = 0x2b6b84, .auto_major = 0xa5f3fc,
        .auto_red = 0xff2a5f, .auto_sweep = 0x083545,
        .auto_needle = 0x00e5ff, .auto_needle_core = 0xffffff, .auto_accent = 0x22d3ee,
        .hor_sky = 0x041a18, .hor_ground = 0x100c1f, .hor_line = 0x22e584,
        .hor_ladder = 0x159957, .hor_wing = 0x00e5ff, .hor_accent = 0x22e584, .hor_roll_arc = 0x145338,
        .live = 0x22e584, .warn = 0xff2a5f, .gold = 0x00e5ff,
        .menu_accents = { 0xff2a5f, 0x00e5ff, 0x22e584, 0x00e5ff, 0x22e584 },
    },
};

const vehicle_theme_t *vehicle_theme_get(vehicle_skin_t skin) {
    if ((unsigned)skin >= VEHICLE_SKIN_COUNT) skin = VEHICLE_SKIN_GT;
    return &k_themes[skin];
}

static lv_point_t polar(int x, int y, float radius, float deg) {
    return (lv_point_t){x + lroundf(radius * cosf(deg * RAD)),
                        y + lroundf(radius * sinf(deg * RAD))};
}

static void arc_at(lv_layer_t *layer, int cx, int cy, int radius, float start, float end,
                   int width, uint32_t color) {
    if (end <= start) return;
    const lv_area_t *clip = &layer->_clip_area;
    int r = radius + 2;
    if (cx + r < clip->x1 || cx - r > clip->x2 || cy + r < clip->y1 || cy - r > clip->y2) return;
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.center = (lv_point_t){cx, cy};
    d.radius = radius;
    d.width = width;
    d.color = lv_color_hex(color);
    d.start_angle = fmodf(start + 720.f, 360.f);
    d.end_angle = fmodf(end + 720.f, 360.f);
    lv_draw_arc(layer, &d);
}

static void arc(lv_layer_t *layer, int y, int radius, float start, float end,
                int width, uint32_t color) {
    arc_at(layer, CENTER, y, radius, start, end, width, color);
}

static void card_box(lv_layer_t *layer, int x, int y, int w, int h, int radius,
                     uint32_t fill, uint32_t border, int border_w) {
    const lv_area_t *clip = &layer->_clip_area;
    lv_area_t area = {x, y, x + w - 1, y + h - 1};
    if (area.x2 < clip->x1 || area.x1 > clip->x2 || area.y2 < clip->y1 || area.y1 > clip->y2) return;
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_hex(fill);
    d.bg_opa = LV_OPA_COVER;
    d.border_color = lv_color_hex(border);
    d.border_width = border_w;
    d.border_opa = LV_OPA_COVER;
    d.radius = radius;
    lv_draw_rect(layer, &d, &area);
}

static void triangle(lv_layer_t *layer, lv_point_t a, lv_point_t b, lv_point_t c, uint32_t color) {
    const lv_area_t *clip = &layer->_clip_area;
    int x1 = LV_MIN(a.x, LV_MIN(b.x, c.x)), x2 = LV_MAX(a.x, LV_MAX(b.x, c.x));
    int y1 = LV_MIN(a.y, LV_MIN(b.y, c.y)), y2 = LV_MAX(a.y, LV_MAX(b.y, c.y));
    if (x2 + 1 < clip->x1 || x1 - 1 > clip->x2 || y2 + 1 < clip->y1 || y1 - 1 > clip->y2) return;
    lv_draw_triangle_dsc_t d;
    lv_draw_triangle_dsc_init(&d);
    d.p[0] = (lv_point_precise_t){a.x, a.y};
    d.p[1] = (lv_point_precise_t){b.x, b.y};
    d.p[2] = (lv_point_precise_t){c.x, c.y};
    d.color = lv_color_hex(color);
    lv_draw_triangle(layer, &d);
}

static void label(lv_layer_t *layer, const char *text, int x, int y, const lv_font_t *font,
                  uint32_t color) {
    if (!text || !text[0]) return;
    const lv_area_t *clip = &layer->_clip_area;
    int half_h = font->line_height / 2 + 4;
    if (y + half_h < clip->y1 || y - half_h > clip->y2) return;
    lv_point_t size;
    lv_text_get_size(&size, text, font, 0, 0, 466, LV_TEXT_FLAG_NONE);
    lv_area_t area = {x - size.x / 2, y - size.y / 2,
                      x - size.x / 2 + size.x - 1, y - size.y / 2 + size.y - 1};
    if (area.x2 < clip->x1 || area.x1 > clip->x2 || area.y2 < clip->y1 || area.y1 > clip->y2) return;
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.text = text;
    d.text_local = true;
    d.font = font;
    d.color = lv_color_hex(color);
    lv_draw_label(layer, &d, &area);
}

static void mark(lv_layer_t *layer, int y, float angle, int from, int to, int width,
                 uint32_t color) {
    lv_point_t a = polar(CENTER, y, from, angle);
    lv_point_t b = polar(CENTER, y, to, angle);
    tools_line(layer, a.x, a.y, b.x, b.y, width, color);
}

static void tick_number(lv_layer_t *layer, int y, float angle, int radius, unsigned number,
                        uint32_t color) {
    char text[4];
    snprintf(text, sizeof text, "%u", number);
    lv_point_t p = polar(CENTER, y, radius, angle);
    label(layer, text, p.x, p.y, &lv_font_montserrat_14, color);
}

/* ==================== 01. REDLINE (MOTO) ==================== */
static void moto(lv_layer_t *layer, const vehicle_theme_t *t, const vehicle_readings_t *v) {
    const unsigned lit = v->available ? (LV_MIN(v->rpm, 12000u) * 48u + 6000u) / 12000u : 0;
    for (unsigned i = 0; i < 48; ++i) {
        float a = 136.f + 268.f * i / 48.f;
        bool is_red = i >= 38;
        bool is_mid = i >= 24 && i < 38;
        int w = i < lit ? (is_red ? 16 : 13) : 10;
        uint32_t color = i < lit ? (is_red ? t->moto_red : is_mid ? t->moto_mid : t->moto_low)
                                 : (is_red ? t->moto_red_off : t->moto_off);
        arc(layer, MOTO_Y, 208, a, a + 3.6f, w, color);
    }
    for (unsigned i = 0; i <= 12; i += 2) {
        float a = 136.f + 268.f * i / 12.f;
        uint32_t color = i >= 10 ? t->moto_red : t->muted;
        mark(layer, MOTO_Y, a, 182, 190, 2, color);
        tick_number(layer, MOTO_Y, a, 166, i, color);
    }
    label(layer, "x1000 rpm", CENTER, 102, &lv_font_montserrat_14, t->muted);

    char text[16];
    if (v->available) {
        snprintf(text, sizeof text, "%u", v->speed);
        label(layer, text, CENTER, 214, &font_studio_semibold_144, t->txt);
    } else {
        tools_line(layer, 188, 214, 222, 214, 8, 0x3b404c);
        tools_line(layer, 244, 214, 278, 214, 8, 0x3b404c);
    }
    label(layer, "km/h", CENTER, 276, &lv_font_montserrat_20, t->muted);
    tools_line(layer, 118, 298, 348, 298, 1, t->card_border);

    // Left Framed Gear Box (x=134..208, y=310..374)
    card_box(layer, 134, 310, 74, 64, 14,
             v->available ? t->moto_gear_bg : t->card_bg,
             v->available ? t->moto_gear_border : t->card_border, v->available ? 2 : 1);
    label(layer, v->available ? v->gear : "--", 171, 333, &lv_font_montserrat_40,
          v->available ? t->moto_gear_txt : t->muted);
    label(layer, tools_text("GEAR", "档位"), 171, 360, UI_FONT_SYM, t->muted);

    // Right Framed Trip Box (x=220..332, y=310..374)
    card_box(layer, 220, 310, 112, 64, 14, t->card_bg, t->card_border, 1);
    snprintf(text, sizeof text, "%u.%u", v->trip_tenths_km / 10, v->trip_tenths_km % 10);
    label(layer, v->available ? text : "--", 276, 333, &lv_font_montserrat_40,
          v->available ? t->txt : t->muted);
    label(layer, tools_text("TRIP km", "行程 km"), 276, 360, UI_FONT_SYM, t->muted);
}

/* ==================== 02. COLD LIGHT (AUTO) ==================== */
static void auto_dial(lv_layer_t *layer, const vehicle_theme_t *t, const vehicle_readings_t *v) {
    const int start = 152, span = 236;
    const float ratio = v->available ? LV_MIN(v->rpm, 8000u) / 8000.f : 0.f;
    const float angle = start + span * ratio;

    arc(layer, AUTO_Y, 206, start, start + span, 2, t->auto_track);
    arc(layer, AUTO_Y, 193, start, start + span, 1, t->card_border);
    arc(layer, AUTO_Y, 206, start + span * .8125f, start + span, 4, t->auto_red);

    if (v->available && ratio > 0.01f) {
        arc(layer, AUTO_Y, 185, start, angle, 18, t->auto_sweep);
        float safe_end = fminf(angle, start + span * .8125f);
        if (safe_end > start) arc(layer, AUTO_Y, 206, start, safe_end, 3, t->auto_accent);
    }

    for (int i = 0; i <= 40; ++i) {
        float a = start + span * i / 40.f;
        bool major = i % 5 == 0;
        uint32_t color = i >= 33 ? t->auto_red : major ? t->auto_major : t->auto_tick;
        mark(layer, AUTO_Y, a, major ? 176 : 185, 198, major ? 2 : 1, color);
        if (major) tick_number(layer, AUTO_Y, a, 155, i / 5, color);
    }
    label(layer, "x1000 rpm", CENTER, 106, &lv_font_montserrat_14, t->auto_accent);

    if (v->available) {
        lv_point_t left = polar(CENTER, AUTO_Y, 6, angle - 90);
        lv_point_t right = polar(CENTER, AUTO_Y, 6, angle + 90);
        lv_point_t tip = polar(CENTER, AUTO_Y, 182, angle);
        lv_point_t tail = polar(CENTER, AUTO_Y, 22, angle + 180);
        triangle(layer, left, right, tip, t->auto_needle);
        triangle(layer, left, right, tail, t->auto_needle);
        lv_point_t c0 = polar(CENTER, AUTO_Y, 18, angle);
        lv_point_t c1 = polar(CENTER, AUTO_Y, 162, angle);
        tools_line(layer, c0.x, c0.y, c1.x, c1.y, 2, t->auto_needle_core);
    }
    tools_dot(layer, CENTER, AUTO_Y, 34, t->auto_accent);
    tools_dot(layer, CENTER, AUTO_Y, 30, 0x12161e);
    tools_dot(layer, CENTER, AUTO_Y, 14, v->available ? t->txt : 0x3b4250);

    // Digital RPM Pill under pinion
    card_box(layer, 179, 254, 108, 34, 10, t->card_bg, t->card_border, 1);
    char text[16];
    snprintf(text, sizeof text, "%u", v->rpm);
    label(layer, v->available ? text : "--", CENTER, 271, &lv_font_montserrat_20,
          v->available ? t->txt : t->muted);

    // Twin Telemetry Cards: Speed & Coolant
    card_box(layer, 112, 304, 112, 68, 14, t->card_bg, t->card_border, 1);
    snprintf(text, sizeof text, "%u", v->speed);
    label(layer, v->available ? text : "--", 168, 329, &lv_font_montserrat_40,
          v->available ? t->txt : t->muted);
    label(layer, tools_text("SPEED km/h", "车速 km/h"), 168, 357, UI_FONT_SYM, t->muted);

    card_box(layer, 242, 304, 112, 68, 14, t->card_bg, t->card_border, 1);
    snprintf(text, sizeof text, "%u", v->coolant_c);
    uint32_t cool_col = v->coolant_c >= 102 ? t->auto_red : t->auto_accent;
    label(layer, v->available ? text : "--", 298, 329, &lv_font_montserrat_40,
          v->available ? cool_col : t->muted);
    label(layer, tools_text("COOLANT °C", "水温 °C"), 298, 357, UI_FONT_SYM, t->muted);
}

/* ==================== 03. HORIZON (IMU PFD) ==================== */
static lv_point_t horizon_point(float x, float y, float sine, float cosine) {
    return (lv_point_t){CENTER + lroundf(x * cosine - y * sine),
                        HORIZON_Y + lroundf(x * sine + y * cosine)};
}

static void pitch_line(lv_layer_t *layer, float y, int half_width, int weight, float sine,
                       float cosine, uint32_t color) {
    if (fabsf(y) >= HORIZON_RADIUS - 1) return;
    int limit = sqrtf((HORIZON_RADIUS - 1) * (HORIZON_RADIUS - 1) - y * y);
    int width = LV_MIN(limit, half_width);
    lv_point_t a = horizon_point(-width, y, sine, cosine);
    lv_point_t b = horizon_point(width, y, sine, cosine);
    tools_line(layer, a.x, a.y, b.x, b.y, weight, color);
}

static void horizon_fill(lv_layer_t *layer, const vehicle_theme_t *t, float roll, float offset) {
    bool ground_segment = offset >= 0;
    uint32_t base = ground_segment ? t->hor_sky : t->hor_ground;
    tools_dot(layer, CENTER, HORIZON_Y, 2 * HORIZON_RADIUS, base);
    if (fabsf(offset) >= HORIZON_RADIUS - 1) return;

    float normal = (ground_segment ? 90.f : 270.f) - roll;
    float spread = acosf(fabsf(offset) / HORIZON_RADIUS) / RAD;
    arc(layer, HORIZON_Y, HORIZON_RADIUS, normal - spread, normal + spread,
        HORIZON_RADIUS, ground_segment ? t->hor_ground : t->hor_sky);
    if (fabsf(offset) > .5f) {
        triangle(layer, polar(CENTER, HORIZON_Y, 7, normal + 180.f),
                 polar(CENTER, HORIZON_Y, HORIZON_RADIUS, normal - spread),
                 polar(CENTER, HORIZON_Y, HORIZON_RADIUS, normal + spread), base);
    }
}

static void horizon(lv_layer_t *layer, const vehicle_theme_t *t, const vehicle_readings_t *v) {
    // Top Bank-Angle Arc (-60°..+60°) at r=160
    arc(layer, HORIZON_Y, 160, 210, 330, 2, t->hor_roll_arc);
    for (int i = -60; i <= 60; i += 15) {
        bool major = i % 30 == 0;
        uint32_t color = i == 0 ? t->hor_wing : major ? t->txt : t->muted;
        mark(layer, HORIZON_Y, 270 + i, i == 0 ? 144 : major ? 148 : 153, 160, i == 0 ? 3 : 2, color);
        if (i == -30 || i == 30) tick_number(layer, HORIZON_Y, 270 + i, 134, 30, t->muted);
    }
    if (v->available) {
        float a = 270.f - LV_CLAMP(-60, v->roll_deg, 60);
        triangle(layer, polar(CENTER, HORIZON_Y, 146, a),
                 polar(CENTER, HORIZON_Y, 135, a - 3.0f),
                 polar(CENTER, HORIZON_Y, 135, a + 3.0f), t->hor_accent);
        float sine = sinf(-v->roll_deg * RAD), cosine = cosf(-v->roll_deg * RAD);
        float offset = v->pitch_deg * 4.4f;
        horizon_fill(layer, t, v->roll_deg, offset);
        pitch_line(layer, offset, HORIZON_RADIUS, 2, sine, cosine, t->hor_line);
        for (int i = -3; i <= 3; ++i) {
            if (!i) continue;
            float y = offset + i * 22.f;
            pitch_line(layer, y, (i % 2) ? 18 : 32, (i % 2) ? 1 : 2, sine, cosine, t->hor_ladder);
            if (i % 2 || fabsf(y) > 92.f) continue;
            lv_point_t left = horizon_point(-48, y, sine, cosine);
            lv_point_t right = horizon_point(48, y, sine, cosine);
            label(layer, "10", left.x, left.y, &lv_font_montserrat_14, t->hor_ladder);
            label(layer, "10", right.x, right.y, &lv_font_montserrat_14, t->hor_ladder);
        }
    } else {
        tools_dot(layer, CENTER, HORIZON_Y, 2 * HORIZON_RADIUS, t->card_bg);
    }
    tools_circle(layer, CENTER, HORIZON_Y, HORIZON_RADIUS, 2, t->card_border);
    tools_circle(layer, CENTER, HORIZON_Y, HORIZON_RADIUS + 3, 1, t->ring);

    // Fixed Aircraft Gull-Wing Boresight
    tools_line(layer, 148, HORIZON_Y, 194, HORIZON_Y, 4, t->hor_wing);
    tools_line(layer, 194, HORIZON_Y, 205, HORIZON_Y + 10, 4, t->hor_wing);
    tools_line(layer, 318, HORIZON_Y, 272, HORIZON_Y, 4, t->hor_wing);
    tools_line(layer, 272, HORIZON_Y, 261, HORIZON_Y + 10, 4, t->hor_wing);
    tools_dot(layer, CENTER, HORIZON_Y, 9, t->hor_wing);

    // Bottom Dual Readout Cards (y=320..382 — zero overlap with dock at y=392!)
    char text[16];
    card_box(layer, 112, 320, 112, 62, 13, t->card_bg, t->card_border, 1);
    snprintf(text, sizeof text, v->roll_deg ? "%+d°" : "%d°", v->roll_deg);
    label(layer, v->available ? text : "--", 168, 342, &lv_font_montserrat_20,
          v->available ? t->hor_accent : t->muted);
    label(layer, tools_text("ROLL", "横滚"), 168, 367, UI_FONT_SYM, t->muted);

    card_box(layer, 242, 320, 112, 62, 13, t->card_bg, t->card_border, 1);
    snprintf(text, sizeof text, v->pitch_deg ? "%+d°" : "%d°", v->pitch_deg);
    label(layer, v->available ? text : "--", 298, 342, &lv_font_montserrat_20,
          v->available ? t->txt : t->muted);
    label(layer, tools_text("PITCH", "俯仰"), 298, 367, UI_FONT_SYM, t->muted);
}

/* ==================== 04. G-FORCE FRICTION CIRCLE (LIVE IMU) ==================== */
static void gforce(lv_layer_t *layer, const vehicle_theme_t *t, const vehicle_readings_t *v) {
    // Concentric 0.5G / 1.0G / 1.5G Friction Circles
    tools_circle(layer, CENTER, GFORCE_Y, GFORCE_RADIUS / 3, 1, t->ring);
    tools_circle(layer, CENTER, GFORCE_Y, (GFORCE_RADIUS * 2) / 3, 1, t->ring);
    tools_circle(layer, CENTER, GFORCE_Y, GFORCE_RADIUS, 2, t->card_border);

    tools_line(layer, CENTER - GFORCE_RADIUS, GFORCE_Y, CENTER + GFORCE_RADIUS, GFORCE_Y, 1, t->ring);
    tools_line(layer, CENTER, GFORCE_Y - GFORCE_RADIUS, CENTER, GFORCE_Y + GFORCE_RADIUS, 1, t->ring);

    label(layer, "0.5", CENTER + GFORCE_RADIUS / 3, GFORCE_Y - 10, &lv_font_montserrat_14, t->muted);
    label(layer, "1.0", CENTER + (GFORCE_RADIUS * 2) / 3, GFORCE_Y - 10, &lv_font_montserrat_14, t->muted);
    label(layer, "1.5G", CENTER + GFORCE_RADIUS - 14, GFORCE_Y + 13, &lv_font_montserrat_14, t->muted);

    if (v->available) {
        // Motion trail history
        for (unsigned i = 0; i < v->trail_count; ++i) {
            float tx = v->trail[i].x, ty = v->trail[i].y;
            float m = hypotf(tx, ty);
            if (m > 1.5f) { tx = tx * 1.5f / m; ty = ty * 1.5f / m; }
            int px = CENTER + lroundf((tx / 1.5f) * GFORCE_RADIUS);
            int py = GFORCE_Y + lroundf((ty / 1.5f) * GFORCE_RADIUS);
            int diam = 4 + (int)((i + 1) * 6 / LV_MAX(1u, v->trail_count));
            tools_dot(layer, px, py, diam, t->card_border);
        }

        // Current live G vector & glowing puck
        float gx = v->lat_g, gy = v->long_g;
        float mag = hypotf(gx, gy);
        float draw_x = gx, draw_y = gy;
        if (mag > 1.5f) { draw_x = gx * 1.5f / mag; draw_y = gy * 1.5f / mag; }
        int bx = CENTER + lroundf((draw_x / 1.5f) * GFORCE_RADIUS);
        int by = GFORCE_Y + lroundf((draw_y / 1.5f) * GFORCE_RADIUS);
        uint32_t puck_col = mag >= 1.0f ? t->warn : t->menu_accents[VEHICLE_GFORCE];
        tools_line(layer, CENTER, GFORCE_Y, bx, by, 2, puck_col);
        tools_dot(layer, bx, by, 20, puck_col);
        tools_dot(layer, bx, by, 8, 0xffffff);
    } else {
        tools_dot(layer, CENTER, GFORCE_Y, 10, t->card_border);
    }

    // Bottom 3 Telemetry Cards: LAT | PEAK | LONG (y=324..382)
    char buf[16];
    card_box(layer, 96, 324, 86, 58, 12, t->card_bg, t->card_border, 1);
    snprintf(buf, sizeof buf, "%+.2f", v->lat_g);
    label(layer, v->available ? buf : "--", 139, 344, &lv_font_montserrat_20,
          v->available ? t->txt : t->muted);
    label(layer, tools_text("LAT", "侧向"), 139, 368, UI_FONT_SYM, t->muted);

    card_box(layer, 190, 324, 86, 58, 12, t->card_bg, t->menu_accents[VEHICLE_GFORCE], 1);
    snprintf(buf, sizeof buf, "%.2fG", v->peak_g);
    label(layer, v->available ? buf : "--", 233, 344, &lv_font_montserrat_20,
          v->available ? t->menu_accents[VEHICLE_GFORCE] : t->muted);
    label(layer, tools_text("MAX", "最大"), 233, 368, UI_FONT_SYM, t->muted);

    card_box(layer, 284, 324, 86, 58, 12, t->card_bg, t->card_border, 1);
    snprintf(buf, sizeof buf, "%+.2f", v->long_g);
    label(layer, v->available ? buf : "--", 327, 344, &lv_font_montserrat_20,
          v->available ? t->txt : t->muted);
    label(layer, tools_text("LONG", "纵向"), 327, 368, UI_FONT_SYM, t->muted);
}

/* ==================== 05. MOTOGP LEAN ANGLE (LIVE IMU) ==================== */
static void lean(lv_layer_t *layer, const vehicle_theme_t *t, const vehicle_readings_t *v) {
    // Top Symmetrical -60° .. +60° Lean Arc
    arc(layer, CENTER, 198, 210, 330, 14, t->card_bg);
    if (v->available) {
        if (v->max_left_deg > 0) {
            arc(layer, CENTER, 198, 270 - LV_MIN(60, v->max_left_deg), 270, 5, t->card_border);
        }
        if (v->max_right_deg > 0) {
            arc(layer, CENTER, 198, 270, 270 + LV_MIN(60, v->max_right_deg), 5, t->card_border);
        }
        int abs_l = LV_MIN(60, abs(v->lean_deg));
        uint32_t arc_col = abs_l >= 42 ? t->warn : abs_l >= 25 ? t->moto_mid : t->live;
        if (v->lean_deg < 0 && abs_l > 0) {
            arc(layer, CENTER, 198, 270 - abs_l, 270, 14, arc_col);
        } else if (v->lean_deg > 0 && abs_l > 0) {
            arc(layer, CENTER, 198, 270, 270 + abs_l, 14, arc_col);
        }
    }

    for (int deg = -60; deg <= 60; deg += 15) {
        bool maj = (deg % 30) == 0;
        uint32_t col = deg == 0 ? t->gold : maj ? t->txt : t->muted;
        mark(layer, CENTER, 270 + deg, maj ? 174 : 181, 189, maj ? 2 : 1, col);
        if (maj) tick_number(layer, CENTER, 270 + deg, 159, (unsigned)abs(deg), col);
    }

    // Dynamic Tilted Moto Silhouette Bar at (233, 196)
    int draw_deg = v->available ? LV_CLAMP(-60, v->lean_deg, 60) : 0;
    uint32_t bike_col = !v->available ? t->muted :
        (abs(draw_deg) >= 42 ? t->warn : abs(draw_deg) >= 25 ? t->moto_mid : t->live);
    float s = sinf(draw_deg * RAD), c = cosf(draw_deg * RAD);
    // Tire contact pivot at (233, 216), bike mast extends upward 62px
    int tx = CENTER, ty = 216;
    int top_x = tx + lroundf(s * 62.f), top_y = ty - lroundf(c * 62.f);
    int bar_cx = tx + lroundf(s * 44.f), bar_cy = ty - lroundf(c * 44.f);
    int hdx = lroundf(c * 24.f), hdy = lroundf(s * 24.f);
    tools_line(layer, 134, ty + 4, 332, ty + 4, 1, t->card_border);
    tools_line(layer, tx, ty, top_x, top_y, 5, bike_col);
    tools_line(layer, bar_cx - hdx, bar_cy - hdy, bar_cx + hdx, bar_cy + hdy, 4, t->txt);
    tools_dot(layer, tx, ty, 10, t->gold);

    // Big Live Lean Degree Readout
    char buf[16];
    snprintf(buf, sizeof buf, "%d°", abs(draw_deg));
    label(layer, v->available ? buf : "--", CENTER, 266, &lv_font_montserrat_40,
          v->available ? t->txt : t->muted);
    const char *dir_txt = !v->available ? "--" :
        (v->lean_deg < -2 ? tools_text("LEFT LEAN", "左倾") :
         v->lean_deg > 2  ? tools_text("RIGHT LEAN", "右倾") :
                            tools_text("UPRIGHT", "水平"));
    label(layer, dir_txt, CENTER, 302, UI_FONT_SYM, bike_col);

    // Bottom L MAX / R MAX Peak Memory Cards (y=326..382)
    card_box(layer, 112, 326, 112, 56, 12, t->card_bg, t->card_border, 1);
    snprintf(buf, sizeof buf, "%d°", v->max_left_deg);
    label(layer, v->available ? buf : "--", 168, 345, &lv_font_montserrat_20,
          v->available ? t->txt : t->muted);
    label(layer, tools_text("L MAX", "左最大"), 168, 368, UI_FONT_SYM, t->muted);

    card_box(layer, 242, 326, 112, 56, 12, t->card_bg, t->card_border, 1);
    snprintf(buf, sizeof buf, "%d°", v->max_right_deg);
    label(layer, v->available ? buf : "--", 298, 345, &lv_font_montserrat_20,
          v->available ? t->txt : t->muted);
    label(layer, tools_text("R MAX", "右最大"), 298, 368, UI_FONT_SYM, t->muted);
}

void vehicle_dial_draw(lv_layer_t *layer, vehicle_dial_t dial, vehicle_skin_t skin,
                       const vehicle_readings_t *values) {
    const vehicle_theme_t *t = vehicle_theme_get(skin);
    tools_circle(layer, CENTER, CENTER, 225, 1, t->ring);
    switch (dial) {
        case VEHICLE_MOTO:    moto(layer, t, values); break;
        case VEHICLE_AUTO:    auto_dial(layer, t, values); break;
        case VEHICLE_HORIZON: horizon(layer, t, values); break;
        case VEHICLE_GFORCE:  gforce(layer, t, values); break;
        case VEHICLE_LEAN:    lean(layer, t, values); break;
        default: break;
    }
}

void vehicle_menu_badge_draw(lv_layer_t *layer, int cx, int cy, vehicle_dial_t dial,
                             vehicle_skin_t skin) {
    const vehicle_theme_t *t = vehicle_theme_get(skin);
    uint32_t acc = t->menu_accents[(unsigned)dial < VEHICLE_DIAL_COUNT ? dial : 0];
    tools_dot(layer, cx, cy, 40, 0x050608);
    tools_circle(layer, cx, cy, 20, 1, t->card_border);

    switch (dial) {
        case VEHICLE_MOTO:
            arc_at(layer, cx, cy + 2, 13, 140, 400, 3, t->moto_off);
            arc_at(layer, cx, cy + 2, 13, 140, 330, 3, acc);
            arc_at(layer, cx, cy + 2, 13, 340, 400, 3, t->moto_red);
            tools_dot(layer, cx, cy + 2, 5, t->txt);
            break;
        case VEHICLE_AUTO: {
            arc_at(layer, cx, cy + 2, 13, 150, 390, 2, t->auto_track);
            arc_at(layer, cx, cy + 2, 13, 345, 390, 2, t->auto_red);
            lv_point_t np = polar(cx, cy + 2, 11, 295);
            tools_line(layer, cx, cy + 2, np.x, np.y, 2, acc);
            tools_dot(layer, cx, cy + 2, 5, t->txt);
            break;
        }
        case VEHICLE_HORIZON:
            tools_dot(layer, cx, cy, 26, t->hor_sky);
            arc_at(layer, cx, cy, 13, 0, 180, 13, t->hor_ground);
            tools_line(layer, cx - 12, cy, cx + 12, cy, 1, t->hor_line);
            tools_circle(layer, cx, cy, 13, 1, acc);
            tools_dot(layer, cx, cy, 4, t->hor_wing);
            break;
        case VEHICLE_GFORCE:
            tools_circle(layer, cx, cy, 13, 1, t->ring);
            tools_circle(layer, cx, cy, 7, 1, t->ring);
            tools_line(layer, cx - 13, cy, cx + 13, cy, 1, t->ring);
            tools_line(layer, cx, cy - 13, cx, cy + 13, 1, t->ring);
            tools_dot(layer, cx + 5, cy - 4, 7, acc);
            break;
        case VEHICLE_LEAN:
            arc_at(layer, cx, cy + 4, 13, 210, 330, 3, t->ring);
            arc_at(layer, cx, cy + 4, 13, 270, 315, 3, acc);
            tools_line(layer, cx, cy + 10, cx + 7, cy - 6, 2, acc);
            tools_dot(layer, cx, cy + 10, 4, t->gold);
            break;
        default: break;
    }
}
