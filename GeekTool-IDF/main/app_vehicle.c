#include "app.h"
#include "imu.h"
#include "tools_ui.h"
#include "ui_update.h"
#include "vehicle_dial.h"
#include "weather_location_ui.h"

#include <math.h>
#include <stdlib.h>

#define ZERO_SAMPLES 8
#define FAST_ZERO_SAMPLES 4
#define ZERO_TIMEOUT_MS 3500
#define DEGREES 57.2957795f

typedef struct {
    float x, y, z;
} vector_t;

typedef enum {
    DEMO_OFF,
    DEMO_RIDE,
    DEMO_PARK,
    DEMO_LOST,
} demo_state_t;

typedef enum {
    ZERO_REQUIRED,
    ZERO_SAMPLING,
    ZERO_READY,
    ZERO_RETRY,
    ZERO_BAD_MOUNT,
} zero_state_t;

typedef struct {
    lv_obj_t *menu, *list, *detail, *face, *status_chip, *status, *action;
    lv_obj_t *menu_back, *menu_title, *skin_bar;
    lv_obj_t *skin_btns[VEHICLE_SKIN_COUNT];
    lv_obj_t *skin_lbls[VEHICLE_SKIN_COUNT];
    lv_obj_t *card_btns[VEHICLE_DIAL_COUNT];
    lv_obj_t *card_bars[VEHICLE_DIAL_COUNT];
    lv_obj_t *card_badges[VEHICLE_DIAL_COUNT];
    lv_obj_t *card_titles[VEHICLE_DIAL_COUNT];
    lv_obj_t *card_srcs[VEHICLE_DIAL_COUNT];
    lv_obj_t *card_chevrons[VEHICLE_DIAL_COUNT];
    vehicle_dial_t dial;
    vehicle_skin_t skin;
    demo_state_t demo;
    vehicle_readings_t readings;
    bool detail_open;
    struct {
        vector_t up, right, fore, filtered, zero_start;
        unsigned count;
        bool filtering;
        zero_state_t zero;
        uint32_t zero_began;
    } attitude;
} vehicle_app_t;

static vehicle_app_t view;
static vehicle_skin_t saved_skin = VEHICLE_SKIN_GT;

static bool is_imu_dial(vehicle_dial_t dial) {
    return dial == VEHICLE_HORIZON || dial == VEHICLE_GFORCE || dial == VEHICLE_LEAN;
}

static float dot(vector_t a, vector_t b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

static vector_t mul(vector_t v, float scale) {
    return (vector_t){v.x * scale, v.y * scale, v.z * scale};
}

static vector_t subtract(vector_t a, vector_t b) {
    return (vector_t){a.x - b.x, a.y - b.y, a.z - b.z};
}

static bool zero_plane(vector_t gravity) {
    // 芯片 +Y 对应屏幕右。把它投影到校零平面，兼顾平放和斜装。
    // Chip +Y points to screen right. Project it into the calibrated horizontal plane.
    vector_t right = subtract((vector_t){0, 1, 0}, mul(gravity, gravity.y));
    float length = sqrtf(dot(right, right));
    if (length < .3f) return false;
    view.attitude.right = mul(right, 1.f / length);
    right = view.attitude.right;
    view.attitude.up = gravity;
    view.attitude.fore = (vector_t){gravity.y * right.z - gravity.z * right.y,
                                    gravity.z * right.x - gravity.x * right.z,
                                    gravity.x * right.y - gravity.y * right.x};
    return true;
}

static void set_status(const char *text) {
    ui_text(view.status, text);
}

static void set_readings(vehicle_readings_t values) {
    bool changed = view.readings.available != values.available ||
                   view.readings.roll_deg != values.roll_deg ||
                   view.readings.pitch_deg != values.pitch_deg ||
                   view.readings.lean_deg != values.lean_deg ||
                   fabsf(view.readings.lat_g - values.lat_g) > 0.004f ||
                   fabsf(view.readings.long_g - values.long_g) > 0.004f ||
                   view.readings.trail_count != values.trail_count;
    view.readings = values;
    if (!view.face) return;
    if (view.dial == VEHICLE_HORIZON) {
        if (changed) {
            lv_area_t moving = {90, 36, 376, 386};
            lv_obj_invalidate_area(view.face, &moving);
        }
    } else if (view.dial == VEHICLE_GFORCE || view.dial == VEHICLE_LEAN) {
        if (changed) {
            lv_area_t moving = {30, 34, 436, 386};
            lv_obj_invalidate_area(view.face, &moving);
        }
    } else {
        lv_obj_invalidate(view.face);
    }
}

static void sensor_wait(const char *text) {
    view.attitude.filtering = false;
    set_readings((vehicle_readings_t){0});
    set_status(text);
}

static void read_imu_dial(void) {
    unsigned needed = (view.dial == VEHICLE_HORIZON) ? ZERO_SAMPLES : FAST_ZERO_SAMPLES;
    if (view.attitude.zero != ZERO_SAMPLING && view.attitude.zero != ZERO_READY) {
        const char *prompt = tools_text("Zero while stationary", "静止时校零");
        if (view.attitude.zero == ZERO_RETRY) prompt = tools_text("Hold still and retry", "静止后重试");
        if (view.attitude.zero == ZERO_BAD_MOUNT) prompt = tools_text("Check mount angle", "调整安装角度");
        sensor_wait(prompt);
        return;
    }
    vector_t raw;
    bool ok = imu_read_accel(&raw.x, &raw.y, &raw.z);
    if (!ok) {
        if (view.attitude.zero == ZERO_SAMPLING) view.attitude.zero = ZERO_RETRY;
        sensor_wait(tools_text("IMU unavailable", "传感器不可用"));
        return;
    }

    float norm = sqrtf(dot(raw, raw));
    if (view.attitude.zero == ZERO_SAMPLING && lv_tick_elaps(view.attitude.zero_began) >= ZERO_TIMEOUT_MS) {
        view.attitude.zero = ZERO_RETRY;
        sensor_wait(tools_text("Hold still and retry", "静止后重试"));
        return;
    }

    // 校零阶段与地平线姿态估算均要求加速度模长接近 1g；G-Force 在校零完成后直接采集完整动态 G 值。
    bool check_norm = (view.attitude.zero == ZERO_SAMPLING) || (view.dial == VEHICLE_HORIZON);
    if (!isfinite(norm) || (check_norm && (norm < .87f || norm > 1.13f))) {
        view.attitude.count = 0;
        sensor_wait(tools_text("Hold still", "保持静止"));
        return;
    }

    if (view.attitude.zero == ZERO_SAMPLING) {
        vector_t unit = mul(raw, 1.f / norm);
        if (!view.attitude.count || dot(view.attitude.zero_start, unit) < .99965f) {
            view.attitude.zero_start = unit;
            view.attitude.count = 0;
        }
        if (++view.attitude.count < needed) {
            sensor_wait(tools_text("Hold still · zeroing", "保持静止 · 校零中"));
            return;
        }
        view.attitude.zero = zero_plane(unit) ? ZERO_READY : ZERO_BAD_MOUNT;
    }
    if (view.attitude.zero != ZERO_READY) {
        const char *prompt = tools_text("Zero while stationary", "静止时校零");
        if (view.attitude.zero == ZERO_RETRY) prompt = tools_text("Hold still and retry", "静止后重试");
        if (view.attitude.zero == ZERO_BAD_MOUNT) prompt = tools_text("Check mount angle", "调整安装角度");
        sensor_wait(prompt);
        return;
    }

    if (view.dial == VEHICLE_GFORCE) {
        if (view.attitude.filtering) {
            vector_t last = view.attitude.filtered;
            raw = (vector_t){last.x + .35f * (raw.x - last.x),
                             last.y + .35f * (raw.y - last.y),
                             last.z + .35f * (raw.z - last.z)};
        }
        view.attitude.filtered = raw;
        view.attitude.filtering = true;
        float lat = fmaxf(-1.8f, fminf(1.8f, dot(raw, view.attitude.right)));
        float lon = fmaxf(-1.8f, fminf(1.8f, -dot(raw, view.attitude.fore)));
        float mag = hypotf(lat, lon);
        vehicle_readings_t r = view.readings;
        r.available = true;
        r.lat_g = lat;
        r.long_g = lon;
        if (mag > r.peak_g) r.peak_g = mag;
        if (r.trail_count < VEHICLE_GFORCE_TRAIL_MAX) {
            r.trail[r.trail_count++] = (vehicle_g_point_t){lat, lon};
        } else {
            for (unsigned i = 1; i < VEHICLE_GFORCE_TRAIL_MAX; ++i) r.trail[i - 1] = r.trail[i];
            r.trail[VEHICLE_GFORCE_TRAIL_MAX - 1] = (vehicle_g_point_t){lat, lon};
        }
        set_readings(r);
        set_status(tools_text("IMU · G-Force", "IMU · 重力加速度"));
        return;
    }

    vector_t unit = mul(raw, 1.f / fmaxf(0.1f, norm));
    float alpha = (view.dial == VEHICLE_LEAN) ? .28f : .24f;
    if (view.attitude.filtering) {
        vector_t last = view.attitude.filtered;
        unit = (vector_t){last.x + alpha * (unit.x - last.x),
                          last.y + alpha * (unit.y - last.y),
                          last.z + alpha * (unit.z - last.z)};
    }
    view.attitude.filtered = unit;
    view.attitude.filtering = true;
    float right = dot(unit, view.attitude.right);
    float up = dot(unit, view.attitude.up);
    float fore = dot(unit, view.attitude.fore);
    int roll_deg = (int)lroundf(DEGREES * atan2f(right, up));
    int pitch_deg = (int)lroundf(DEGREES * atan2f(-fore, hypotf(up, right)));

    if (view.dial == VEHICLE_LEAN) {
        vehicle_readings_t r = view.readings;
        r.available = true;
        r.lean_deg = LV_CLAMP(-60, roll_deg, 60);
        if (r.lean_deg < 0 && -r.lean_deg > r.max_left_deg) r.max_left_deg = -r.lean_deg;
        if (r.lean_deg > 0 && r.lean_deg > r.max_right_deg) r.max_right_deg = r.lean_deg;
        set_readings(r);
        set_status(tools_text("IMU · Lean Angle", "IMU · 倾角"));
        return;
    }

    vehicle_readings_t readings = {
        .available = true,
        .roll_deg = roll_deg,
        .pitch_deg = pitch_deg,
    };
    set_readings(readings);
    set_status(tools_text("IMU · estimated", "IMU · 姿态估算"));
}

static void show_external(void) {
    bool riding = view.demo == DEMO_RIDE;
    bool parked = view.demo == DEMO_PARK;
    vehicle_readings_t readings = {0};
    if (riding || parked) {
        if (view.dial == VEHICLE_MOTO) {
            readings = (vehicle_readings_t){
                .available = true, .speed = riding ? 72 : 0, .rpm = riding ? 6850 : 0,
                .gear = riding ? "4" : "N", .trip_tenths_km = 186,
            };
        } else {
            readings = (vehicle_readings_t){
                .available = true, .speed = riding ? 68 : 0, .rpm = riding ? 2840 : 0,
                .coolant_c = riding ? 91 : 87,
            };
        }
    }
    set_readings(readings);

    switch (view.demo) {
        case DEMO_OFF:
            set_status(view.dial == VEHICLE_MOTO ? tools_text("No GNSS / ECU", "未接入 GNSS / ECU")
                                                 : tools_text("No OBD-II", "未接入 OBD-II"));
            ui_text(view.action, tools_text("Demo", "演示"));
            break;
        case DEMO_RIDE:
            set_status(tools_text("DEMO · Driving", "演示 · 行驶"));
            ui_text(view.action, tools_text("Park", "停车"));
            break;
        case DEMO_PARK:
            set_status(tools_text("DEMO · Parked", "演示 · 停车"));
            ui_text(view.action, tools_text("Signal loss", "断连"));
            break;
        case DEMO_LOST:
            set_status(tools_text("DEMO · Signal lost", "演示 · 信号中断"));
            ui_text(view.action, tools_text("End demo", "结束演示"));
            break;
    }
}

static void tick(void) {
    if (view.detail_open && is_imu_dial(view.dial)) read_imu_dial();
}

static void face_draw(lv_event_t *event) {
    vehicle_dial_draw(lv_event_get_layer(event), view.dial, view.skin, &view.readings);
}

static void menu_ring_draw(lv_event_t *event) {
    lv_layer_t *layer = lv_event_get_layer(event);
    const vehicle_theme_t *t = vehicle_theme_get(view.skin);
    tools_circle(layer, 233, 233, 224, 1, t->ring);
    for (int i = -4; i <= 4; ++i) {
        float rad = (-90.f + i * 7.f) * 3.14159265f / 180.f;
        int x1 = 233 + lroundf(cosf(rad) * 214.f), y1 = 233 + lroundf(sinf(rad) * 214.f);
        int x2 = 233 + lroundf(cosf(rad) * 221.f), y2 = 233 + lroundf(sinf(rad) * 221.f);
        tools_line(layer, x1, y1, x2, y2, i == 0 ? 2 : 1, i == 0 ? t->menu_accents[0] : t->ring);
    }
}

static void badge_draw(lv_event_t *event) {
    lv_obj_t *obj = lv_event_get_target_obj(event);
    vehicle_dial_t dial = (vehicle_dial_t)(uintptr_t)lv_event_get_user_data(event);
    lv_area_t coords;
    lv_obj_get_coords(obj, &coords);
    int cx = (coords.x1 + coords.x2) / 2;
    int cy = (coords.y1 + coords.y2) / 2;
    vehicle_menu_badge_draw(lv_event_get_layer(event), cx, cy, dial, view.skin);
}

static lv_obj_t *styled_pill(lv_obj_t *parent, int x, int y, int w, int h,
                             uint32_t bg, uint32_t border) {
    lv_obj_t *button = tools_surface(parent, x, y, w, h);
    ui_obj_set_clickable(button, true);
    lv_obj_set_style_radius(button, h / 2, 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(0x28303d), LV_STATE_PRESSED);
    lv_obj_set_style_border_width(button, 1, 0);
    lv_obj_set_style_border_color(button, lv_color_hex(border), 0);
    return button;
}

static void apply_menu_skin(void) {
    const vehicle_theme_t *t = vehicle_theme_get(view.skin);
    ui_bg_color(view.menu, t->bg);
    lv_obj_set_style_bg_color(view.menu_back, lv_color_hex(t->dock_bg), 0);
    lv_obj_set_style_border_color(view.menu_back, lv_color_hex(t->dock_border), 0);
    lv_obj_set_style_text_color(view.menu_title, lv_color_hex(t->txt), 0);

    lv_obj_set_style_bg_color(view.skin_bar, lv_color_hex(t->card_bg), 0);
    lv_obj_set_style_border_color(view.skin_bar, lv_color_hex(t->card_border), 0);
    for (unsigned s = 0; s < VEHICLE_SKIN_COUNT; ++s) {
        bool active = (s == (unsigned)view.skin);
        uint32_t pill_col = (view.skin == VEHICLE_SKIN_HUD) ? t->auto_needle : t->menu_accents[0];
        lv_obj_set_style_bg_color(view.skin_btns[s], lv_color_hex(active ? pill_col : t->card_bg), 0);
        lv_obj_set_style_bg_opa(view.skin_btns[s], active ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        uint32_t txt_c = active ? ((s == VEHICLE_SKIN_HUD) ? 0x04131c : 0xffffff) : t->muted;
        lv_obj_set_style_text_color(view.skin_lbls[s], lv_color_hex(txt_c), 0);
    }

    for (unsigned i = 0; i < VEHICLE_DIAL_COUNT; ++i) {
        lv_obj_set_style_bg_color(view.card_btns[i], lv_color_hex(t->card_bg), 0);
        lv_obj_set_style_border_color(view.card_btns[i], lv_color_hex(t->card_border), 0);
        lv_obj_set_style_bg_color(view.card_bars[i], lv_color_hex(t->menu_accents[i]), 0);
        lv_obj_set_style_text_color(view.card_titles[i], lv_color_hex(t->txt), 0);
        lv_obj_set_style_text_color(view.card_srcs[i], lv_color_hex(t->muted), 0);
        lv_obj_set_style_text_color(view.card_chevrons[i], lv_color_hex(t->muted), 0);
        lv_obj_invalidate(view.card_badges[i]);
    }
    lv_obj_invalidate(view.menu);
}

static void skin_tap(lv_event_t *event) {
    view.skin = (vehicle_skin_t)(uintptr_t)lv_event_get_user_data(event);
    saved_skin = view.skin;
    apply_menu_skin();
}

static void close_detail(void) {
    view.detail_open = false;
    if (view.attitude.zero == ZERO_SAMPLING) view.attitude.zero = ZERO_REQUIRED;
    view.attitude.filtering = false;
    ui_obj_set_hidden(view.detail, true);
    ui_obj_set_hidden(view.menu, false);
}

static bool back(void) {
    if (!view.detail_open) return false;
    close_detail();
    return true;
}

static void back_tap(lv_event_t *event) {
    (void)event;
    if (!back()) go_home();
}

static void action_tap(lv_event_t *event) {
    (void)event;
    if (!is_imu_dial(view.dial)) {
        view.demo = view.demo == DEMO_LOST ? DEMO_OFF : view.demo + 1;
        show_external();
        return;
    }
    view.readings = (vehicle_readings_t){0};
    view.attitude.zero = ZERO_SAMPLING;
    view.attitude.count = 0;
    view.attitude.zero_began = lv_tick_get();
    sensor_wait(tools_text("Hold still · zeroing", "保持静止 · 校零中"));
}

static void select_dial(lv_event_t *event) {
    view.dial = (vehicle_dial_t)(uintptr_t)lv_event_get_user_data(event);
    view.demo = DEMO_OFF;
    view.readings = (vehicle_readings_t){0};
    view.attitude.filtering = false;
    lv_obj_clean(view.detail);

    const vehicle_theme_t *t = vehicle_theme_get(view.skin);
    uint32_t acc = t->menu_accents[view.dial];

    view.face = tools_surface(view.detail, 0, 0, 466, 466);
    ui_bg_color(view.face, t->bg);
    ui_bg_opa(view.face, LV_OPA_COVER);
    lv_obj_add_event_cb(view.face, face_draw, LV_EVENT_DRAW_MAIN, NULL);

    // Status chip positioned cleanly away from bottom dock and main dial digits
    int chip_y = is_imu_dial(view.dial) ? 20 : 120;
    view.status_chip = tools_surface(view.detail, 133, chip_y, 200, 24);
    lv_obj_set_style_radius(view.status_chip, 12, 0);
    lv_obj_set_style_bg_color(view.status_chip, lv_color_hex(t->dock_bg), 0);
    lv_obj_set_style_bg_opa(view.status_chip, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(view.status_chip, 1, 0);
    lv_obj_set_style_border_color(view.status_chip, lv_color_hex(t->dock_border), 0);
    view.status = tools_label(view.status_chip, "", UI_FONT_SYM, 100, 12, acc, 0);
    lv_obj_set_width(view.status, 192);
    lv_obj_set_style_text_align(view.status, LV_TEXT_ALIGN_CENTER, 0);
    tools_label_center(view.status, 100, 12);

    // Safe-area bottom control dock (y=392..430, max corner radius 217px < 233px -> zero clipping)
    lv_obj_t *return_button = styled_pill(view.detail, 142, 392, 38, 38, t->dock_bg, t->dock_border);
    tools_label(return_button, LV_SYMBOL_LEFT, UI_FONT_SYM, 19, 19, t->txt, 0);
    lv_obj_add_event_cb(return_button, back_tap, LV_EVENT_CLICKED, NULL);

    lv_obj_t *action = styled_pill(view.detail, 190, 392, 134, 38, t->dock_bg, acc);
    view.action = tools_label(action, "", UI_FONT_SYM, 67, 19, t->txt, 0);
    lv_obj_set_width(view.action, 126);
    lv_obj_set_style_text_align(view.action, LV_TEXT_ALIGN_CENTER, 0);
    tools_label_center(view.action, 67, 19);
    lv_obj_add_event_cb(action, action_tap, LV_EVENT_CLICKED, NULL);

    ui_obj_set_hidden(view.menu, true);
    ui_obj_set_hidden(view.detail, false);
    view.detail_open = true;

    if (view.dial == VEHICLE_HORIZON) {
        view.attitude.zero = ZERO_REQUIRED;
        ui_text(view.action, tools_text("Zero", "校零"));
        tick();
    } else if (view.dial == VEHICLE_GFORCE || view.dial == VEHICLE_LEAN) {
        view.attitude.zero = ZERO_SAMPLING;
        view.attitude.count = 0;
        view.attitude.zero_began = lv_tick_get();
        ui_text(view.action, tools_text("Zero", "清零"));
        tick();
    } else {
        show_external();
    }
}

static void enter(lv_obj_t *parent) {
    view = (vehicle_app_t){0};
    view.skin = saved_skin;
    launcher_set_app_fullscreen(true);

    const vehicle_theme_t *t = vehicle_theme_get(view.skin);
    view.menu = tools_surface(parent, 0, 0, 466, 466);
    ui_bg_color(view.menu, t->bg);
    ui_bg_opa(view.menu, LV_OPA_COVER);
    lv_obj_add_event_cb(view.menu, menu_ring_draw, LV_EVENT_DRAW_MAIN, NULL);

    view.detail = tools_surface(parent, 0, 0, 466, 466);
    ui_obj_set_hidden(view.detail, true);

    // Swiss hairline circular back button + centered title (direct children of view.menu)
    view.menu_back = styled_pill(view.menu, 114, 42, 40, 40, t->dock_bg, t->dock_border);
    tools_label(view.menu_back, LV_SYMBOL_LEFT, UI_FONT_SYM, 20, 20, t->txt, 0);
    lv_obj_add_event_cb(view.menu_back, back_tap, LV_EVENT_CLICKED, NULL);
    view.menu_title = tools_label(view.menu, tr_app_name("Instruments"), &font_location_24, 233, 62, t->txt, 1);

    // 3-Skin Segmented Switcher Pill (GT | 精简 | HUD)
    view.skin_bar = tools_surface(view.menu, 123, 92, 220, 32);
    lv_obj_set_style_radius(view.skin_bar, 16, 0);
    lv_obj_set_style_bg_opa(view.skin_bar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(view.skin_bar, 1, 0);
    const char *skin_names[VEHICLE_SKIN_COUNT] = {
        "GT", tools_text("MONO", "精简"), "HUD"
    };
    for (unsigned s = 0; s < VEHICLE_SKIN_COUNT; ++s) {
        lv_obj_t *btn = tools_surface(view.skin_bar, 3 + (int)s * 72, 3, 70, 26);
        ui_obj_set_clickable(btn, true);
        lv_obj_set_style_radius(btn, 13, 0);
        lv_obj_add_event_cb(btn, skin_tap, LV_EVENT_CLICKED, (void *)(uintptr_t)s);
        lv_obj_t *lbl = tools_label(btn, skin_names[s], UI_FONT_SYM, 35, 13, t->txt, 0);
        view.skin_btns[s] = btn;
        view.skin_lbls[s] = lbl;
    }

    // Vertically scrollable safe-chord container holding 4 complete cards + 5th smoothly below
    view.list = tools_surface(view.menu, 82, 132, 302, 266);
    ui_obj_set_scrollable(view.list, true);
    lv_obj_set_scroll_dir(view.list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(view.list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_pad_bottom(view.list, 18, 0);

    const char *names[VEHICLE_DIAL_COUNT] = {
        tools_text("Redline", "红线"),
        tools_text("Cold Light", "冷光"),
        tools_text("Horizon", "地平线"),
        tools_text("G-Force", "重力 G"),
        tools_text("Lean Angle", "LEAN 坡度"),
    };
    const char *sources[VEHICLE_DIAL_COUNT] = {
        "GNSS / ECU",
        "OBD-II",
        tools_text("Onboard IMU", "板载 IMU"),
        tools_text("Onboard IMU · Live", "板载 IMU · 实时"),
        tools_text("Onboard IMU · Lean", "板载 IMU · 倾角"),
    };
    for (unsigned i = 0; i < VEHICLE_DIAL_COUNT; ++i) {
        lv_obj_t *card = styled_pill(view.list, 3, 4 + 64 * (int)i, 296, 56, t->card_bg, t->card_border);
        lv_obj_set_style_radius(card, 18, 0);
        lv_obj_add_event_cb(card, select_dial, LV_EVENT_CLICKED, (void *)(uintptr_t)i);

        // Left vertical accent stripe
        lv_obj_t *bar = tools_surface(card, 7, 14, 4, 28);
        lv_obj_set_style_radius(bar, 2, 0);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
        ui_obj_set_event_bubble(bar, true);

        // Mini real-time vector gauge badge
        lv_obj_t *badge = tools_surface(card, 18, 6, 44, 44);
        ui_obj_set_event_bubble(badge, true);
        lv_obj_add_event_cb(badge, badge_draw, LV_EVENT_DRAW_POST, (void *)(uintptr_t)i);

        // Title & source (direct children of card so click-parent tests stay clean)
        lv_obj_t *title = lv_label_create(card);
        lv_label_set_text(title, names[i]);
        lv_obj_set_style_text_font(title, &font_location_24, 0);
        lv_obj_set_pos(title, 72, 5);

        lv_obj_t *src = lv_label_create(card);
        lv_label_set_text(src, sources[i]);
        lv_obj_set_style_text_font(src, UI_FONT_SYM, 0);
        lv_obj_set_pos(src, 72, 33);

        lv_obj_t *chev = tools_label(card, LV_SYMBOL_RIGHT, UI_FONT_SYM, 276, 28, t->muted, 0);

        view.card_btns[i] = card;
        view.card_bars[i] = bar;
        view.card_badges[i] = badge;
        view.card_titles[i] = title;
        view.card_srcs[i] = src;
        view.card_chevrons[i] = chev;
    }

    apply_menu_skin();
}

static void visibility(bool visible) {
    if (!view.detail_open || !is_imu_dial(view.dial)) return;
    if (!visible) {
        if (view.attitude.zero == ZERO_SAMPLING) view.attitude.zero = ZERO_REQUIRED;
        view.attitude.filtering = false;
        view.readings = (vehicle_readings_t){0};
    } else {
        if (view.face) lv_obj_invalidate(view.face);
        tick();
    }
}

static void exit_app(void) {
    view = (vehicle_app_t){0};
}

const app_t app_vehicle = {
    .name = "Instruments",
    .color = COL_TXT,
    .enter = enter,
    .tick = tick,
    .exit = exit_app,
    .back = back,
    .tick_period_ms = 50,
    .visibility = visibility,
};
