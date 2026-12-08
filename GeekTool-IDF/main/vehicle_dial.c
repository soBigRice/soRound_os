#include "vehicle_dial.h"
#include "tools_ui.h"
#include "watchface_studio_fonts.h"

#include <math.h>
#include <stdio.h>

#define CENTER 233
#define MOTO_Y 231
#define AUTO_Y 228
#define HORIZON_Y 215
#define HORIZON_RADIUS 130
#define RAD (3.14159265358979323846f / 180.f)

#define AMBER 0xffb56e
#define ICE 0xb7e2f6
#define MINT 0xdcf3b2
#define IVORY 0xfff2dd
#define CLOUD 0xeffaff
#define MUTED 0xabb4ad

static lv_point_t polar(int x, int y, float radius, float deg) {
    return (lv_point_t){x + lroundf(radius * cosf(deg * RAD)),
                        y + lroundf(radius * sinf(deg * RAD))};
}

static void arc(lv_layer_t *layer, int y, int radius, float start, float end,
                int width, uint32_t color) {
    const lv_area_t *clip = &layer->_clip_area;
    int r = radius + 2;
    if (CENTER + r < clip->x1 || CENTER - r > clip->x2 || y + r < clip->y1 || y - r > clip->y2) return;
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.center = (lv_point_t){CENTER, y};
    d.radius = radius;
    d.width = width;
    d.color = lv_color_hex(color);
    d.start_angle = fmodf(start + 360.f, 360.f);
    d.end_angle = fmodf(end + 360.f, 360.f);
    lv_draw_arc(layer, &d);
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

static void readout(lv_layer_t *layer, const char *value, const char *name, int x, int y,
                    uint32_t color) {
    label(layer, value, x, y, &lv_font_montserrat_40, color);
    label(layer, name, x, y + 25, UI_FONT_SYM, MUTED);
}

static void moto(lv_layer_t *layer, const vehicle_readings_t *v) {
    const unsigned lit = v->available ? (LV_MIN(v->rpm, 12000u) * 48u + 6000u) / 12000u : 0;
    for (unsigned i = 0; i < 48; ++i) {
        float a = 136.f + 274.f * i / 48.f;
        uint32_t color = i < lit ? (i >= 38 ? 0xff4c39 : i > 20 ? 0xff9156 : AMBER)
                                 : (i >= 38 ? 0x662c24 : 0x2a2b26);
        arc(layer, MOTO_Y, 210, a, a + 4.f, 14, color);
    }
    for (unsigned i = 0; i <= 12; i += 2) {
        float a = 136.f + 274.f * i / 12.f;
        uint32_t color = i >= 10 ? 0xff846a : 0xb4aa98;
        mark(layer, MOTO_Y, a, 182, 189, 2, color);
        tick_number(layer, MOTO_Y, a, 164, i, color);
    }
    label(layer, "x1000 rpm", CENTER, 112, &lv_font_montserrat_14, 0xb9a795);
    tools_line(layer, 205, 137, 261, 137, 2, 0xff6941);
    char text[12];
    if (v->available) {
        snprintf(text, sizeof text, "%u", v->speed);
        label(layer, text, CENTER, 221, &font_studio_semibold_144, IVORY);
    } else {
        tools_line(layer, 194, 224, 272, 224, 10, 0x818681);
    }
    label(layer, "km/h", CENTER, 294, &lv_font_montserrat_20, 0xd5bda5);
    tools_line(layer, 144, 320, 322, 320, 1, 0x574638);
    tools_line(layer, CENTER, 334, CENTER, 378, 1, 0x574638);
    readout(layer, v->available ? v->gear : "--", tools_text("GEAR", "档位"), 181, 349, AMBER);
    snprintf(text, sizeof text, "%u.%u", v->trip_tenths_km / 10, v->trip_tenths_km % 10);
    readout(layer, v->available ? text : "--", tools_text("TRIP km", "行程 km"), 283, 349, IVORY);
}

static void auto_dial(lv_layer_t *layer, const vehicle_readings_t *v) {
    const int start = 154, span = 232;
    arc(layer, AUTO_Y, 203, start, start + span, 2, 0x344854);
    arc(layer, AUTO_Y, 194, start, start + span, 1, 0x1c2d38);
    arc(layer, AUTO_Y, 203, start + span * .82f, start + span, 3, 0xe17e65);
    for (int i = 0; i <= 40; ++i) {
        float a = start + span * i / 40.f;
        bool major = i % 5 == 0;
        uint32_t color = i >= 34 ? 0xf39478 : major ? 0xc3d6df : 0x647b88;
        mark(layer, AUTO_Y, a, major ? 178 : 186, 196, major ? 2 : 1, color);
        if (major) tick_number(layer, AUTO_Y, a, 156, i / 5, color);
    }
    label(layer, "x1000 rpm", CENTER, 112, &lv_font_montserrat_14, ICE);
    if (v->available) {
        float angle = start + span * LV_MIN(v->rpm, 8000u) / 8000.f;
        lv_point_t left = polar(CENTER, AUTO_Y, 7, angle - 90);
        lv_point_t right = polar(CENTER, AUTO_Y, 7, angle + 90);
        triangle(layer, left, right, polar(CENTER, AUTO_Y, 174, angle), ICE);
        triangle(layer, left, right, polar(CENTER, AUTO_Y, 19, angle + 180), ICE);
    }
    tools_dot(layer, CENTER, AUTO_Y, 26, 0x506a79);
    tools_dot(layer, CENTER, AUTO_Y, 16, v->available ? 0xdce9f1 : 0x343d45);
    char text[12];
    snprintf(text, sizeof text, "%u", v->rpm);
    label(layer, v->available ? text : "--", CENTER, 278, &lv_font_montserrat_40, CLOUD);
    tools_line(layer, 122, 313, 344, 313, 1, 0x415664);
    tools_line(layer, CENTER, 330, CENTER, 378, 1, 0x415664);
    snprintf(text, sizeof text, "%u", v->speed);
    readout(layer, v->available ? text : "--", tools_text("SPEED km/h", "车速 km/h"), 166, 347, CLOUD);
    snprintf(text, sizeof text, "%u", v->coolant_c);
    readout(layer, v->available ? text : "--", tools_text("COOLANT °C", "水温 °C"), 299, 347, ICE);
}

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

static void horizon_fill(lv_layer_t *layer, float roll, float offset) {
    const uint32_t sky = 0x385753, ground = 0x56432b;
    bool ground_segment = offset >= 0;
    uint32_t base = ground_segment ? sky : ground;
    tools_dot(layer, CENTER, HORIZON_Y, 2 * HORIZON_RADIUS, base);
    if (fabsf(offset) >= HORIZON_RADIUS - 1) return;

    // 圆扇形扣掉三角形得到圆弓，两道图元就能裁出地平线。
    // A sector minus its chord triangle clips the horizon without a canvas buffer.
    float normal = (ground_segment ? 90.f : 270.f) - roll;
    float spread = acosf(fabsf(offset) / HORIZON_RADIUS) / RAD;
    arc(layer, HORIZON_Y, HORIZON_RADIUS, normal - spread, normal + spread,
        HORIZON_RADIUS, ground_segment ? ground : sky);
    if (fabsf(offset) > .5f) {
        // 扇形的径向边也有抗锯齿，三角形顶点向外让出覆盖量。
        // Extend the apex to cover antialiasing along the sector's radial edges.
        triangle(layer, polar(CENTER, HORIZON_Y, 7, normal + 180.f),
                 polar(CENTER, HORIZON_Y, HORIZON_RADIUS, normal - spread),
                 polar(CENTER, HORIZON_Y, HORIZON_RADIUS, normal + spread), base);
    }
}

static void horizon(lv_layer_t *layer, const vehicle_readings_t *v) {
    arc(layer, HORIZON_Y, 179, 208, 332, 2, 0x677568);
    for (int i = -60; i <= 60; i += 15) {
        bool major = i % 30 == 0;
        uint32_t color = major ? 0xc7d4b6 : 0x839475;
        mark(layer, HORIZON_Y, 270 + i, major ? 163 : 172, 178, 2, color);
        if (i == -30 || i == 30) tick_number(layer, HORIZON_Y, 270 + i, 150, 30, color);
    }
    if (v->available) {
        float a = 270.f - LV_CLAMP(-60, v->roll_deg, 60);
        triangle(layer, polar(CENTER, HORIZON_Y, 162, a),
                 polar(CENTER, HORIZON_Y, 151, a - 2.6f),
                 polar(CENTER, HORIZON_Y, 151, a + 2.6f), MINT);
        float sine = sinf(-v->roll_deg * RAD), cosine = cosf(-v->roll_deg * RAD);
        float offset = v->pitch_deg * 5.4f;
        horizon_fill(layer, v->roll_deg, offset);
        pitch_line(layer, offset, HORIZON_RADIUS, 2, sine, cosine, 0xf0ecc4);
        for (int i = -3; i <= 3; ++i) {
            if (!i) continue;
            float y = offset + i * 27.f;
            pitch_line(layer, y, (i % 2) ? 22 : 34, 1, sine, cosine, 0xc5c6a6);
            if (i % 2 || fabsf(y) > 110.f) continue;
            lv_point_t left = horizon_point(-51, y, sine, cosine);
            lv_point_t right = horizon_point(51, y, sine, cosine);
            label(layer, "10", left.x, left.y, &lv_font_montserrat_14, 0xc5c6a6);
            label(layer, "10", right.x, right.y, &lv_font_montserrat_14, 0xc5c6a6);
        }
    } else {
        tools_dot(layer, CENTER, HORIZON_Y, 2 * HORIZON_RADIUS, 0x192622);
    }
    tools_circle(layer, CENTER, HORIZON_Y, HORIZON_RADIUS, 1, 0xacbd9d);
    tools_line(layer, 130, HORIZON_Y, 178, HORIZON_Y, 4, MINT);
    tools_line(layer, 178, HORIZON_Y, 191, HORIZON_Y + 11, 4, MINT);
    tools_line(layer, 336, HORIZON_Y, 288, HORIZON_Y, 4, MINT);
    tools_line(layer, 288, HORIZON_Y, 275, HORIZON_Y + 11, 4, MINT);
    tools_dot(layer, CENTER, HORIZON_Y, 9, MINT);
    tools_line(layer, CENTER, 353, CENTER, 389, 1, 0x4a5545);
    char text[12];
    snprintf(text, sizeof text, v->roll_deg ? "%+d°" : "%d°", v->roll_deg);
    readout(layer, v->available ? text : "--", tools_text("ROLL", "横滚"), 165, 365, MINT);
    snprintf(text, sizeof text, v->pitch_deg ? "%+d°" : "%d°", v->pitch_deg);
    readout(layer, v->available ? text : "--", tools_text("PITCH", "俯仰"), 301, 365, 0xeff6e6);
}

void vehicle_dial_draw(lv_layer_t *layer, vehicle_dial_t dial, const vehicle_readings_t *values) {
    tools_circle(layer, CENTER, CENTER, 224, 1, 0x29312c);
    switch (dial) {
        case VEHICLE_MOTO: moto(layer, values); break;
        case VEHICLE_AUTO: auto_dial(layer, values); break;
        case VEHICLE_HORIZON: horizon(layer, values); break;
        default: break;
    }
}
