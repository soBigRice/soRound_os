#include "app.h"
#include "imu.h"
#include "tools_ui.h"
#include "ui_update.h"
#include "vehicle_dial.h"
#include "weather_location_ui.h"

#include <math.h>

#define ZERO_SAMPLES 8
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
    lv_obj_t *menu, *detail, *face, *status, *action;
    vehicle_dial_t dial;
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

static const uint32_t backgrounds[] = {0x090a09, 0x080c11, 0x09100e};
static const uint32_t accents[] = {0xffb56e, 0xb7e2f6, 0xdcf3b2};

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
                   view.readings.pitch_deg != values.pitch_deg;
    view.readings = values;
    if (view.dial != VEHICLE_HORIZON) {
        lv_obj_invalidate(view.face);
    } else if (changed) {
        // 只提交姿态图、外圈滚转三角指针及读数区域，避免大倾角裁切与全屏刷新。
        // Invalidate the attitude drawing, roll pointer triangle and readouts, not the whole screen.
        lv_area_t moving = {90, 51, 376, 400};
        lv_obj_invalidate_area(view.face, &moving);
    }
}

static void sensor_wait(const char *text) {
    view.attitude.filtering = false;
    set_readings((vehicle_readings_t){0});
    set_status(text);
}

static void read_attitude(void) {
    if (view.attitude.zero != ZERO_SAMPLING && view.attitude.zero != ZERO_READY) {
        const char *prompt = tools_text("Zero while stationary", "静止时校零");
        if (view.attitude.zero == ZERO_RETRY) prompt = tools_text("Hold still and retry", "静止后重试");
        if (view.attitude.zero == ZERO_BAD_MOUNT) prompt = tools_text("Check mount angle", "调整安装角度");
        sensor_wait(prompt);
        return;
    }
    vector_t sample;
    bool ok = imu_read_accel(&sample.x, &sample.y, &sample.z);
    if (!ok) {
        if (view.attitude.zero == ZERO_SAMPLING) view.attitude.zero = ZERO_RETRY;
        sensor_wait(tools_text("IMU unavailable", "传感器不可用"));
        return;
    }

    // 加速度模长异常时收起读数。轻微动态加速度仍可能影响重力估算。
    // Suppress outliers by magnitude; small dynamic accelerations can still bias gravity.
    float norm = sqrtf(dot(sample, sample));
    if (view.attitude.zero == ZERO_SAMPLING && lv_tick_elaps(view.attitude.zero_began) >= ZERO_TIMEOUT_MS) {
        view.attitude.zero = ZERO_RETRY;
        sensor_wait(tools_text("Hold still and retry", "静止后重试"));
        return;
    }
    if (!isfinite(norm) || norm < .87f || norm > 1.13f) {
        view.attitude.count = 0;
        sensor_wait(tools_text("Hold still", "保持静止"));
        return;
    }
    sample = mul(sample, 1.f / norm);

    if (view.attitude.zero == ZERO_SAMPLING) {
        if (!view.attitude.count || dot(view.attitude.zero_start, sample) < .99965f) {
            view.attitude.zero_start = sample;
            view.attitude.count = 0;
        }
        if (++view.attitude.count < ZERO_SAMPLES) {
            sensor_wait(tools_text("Hold still · zeroing", "保持静止 · 校零中"));
            return;
        }
        view.attitude.zero = zero_plane(sample) ? ZERO_READY : ZERO_BAD_MOUNT;
    }
    if (view.attitude.zero != ZERO_READY) {
        const char *prompt = tools_text("Zero while stationary", "静止时校零");
        if (view.attitude.zero == ZERO_RETRY) prompt = tools_text("Hold still and retry", "静止后重试");
        if (view.attitude.zero == ZERO_BAD_MOUNT) prompt = tools_text("Check mount angle", "调整安装角度");
        sensor_wait(prompt);
        return;
    }

    if (view.attitude.filtering) {
        vector_t last = view.attitude.filtered;
        sample = (vector_t){last.x + .24f * (sample.x - last.x),
                            last.y + .24f * (sample.y - last.y),
                            last.z + .24f * (sample.z - last.z)};
    }
    view.attitude.filtered = sample;
    view.attitude.filtering = true;
    float right = dot(sample, view.attitude.right);
    float up = dot(sample, view.attitude.up);
    float fore = dot(sample, view.attitude.fore);
    vehicle_readings_t readings = {
        .available = true,
        .roll_deg = lroundf(DEGREES * atan2f(right, up)),
        .pitch_deg = lroundf(DEGREES * atan2f(-fore, hypotf(up, right))),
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
    if (view.detail_open && view.dial == VEHICLE_HORIZON) read_attitude();
}

static void face_draw(lv_event_t *event) {
    vehicle_dial_draw(lv_event_get_layer(event), view.dial, &view.readings);
}

static lv_obj_t *pill(lv_obj_t *parent, int x, int y, int w, int h) {
    lv_obj_t *button = tools_surface(parent, x, y, w, h);
    ui_obj_set_clickable(button, true);
    lv_obj_set_style_radius(button, h / 2, 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(0x1b231f), 0);
    lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(0x38423b), LV_STATE_PRESSED);
    lv_obj_set_style_border_width(button, 1, 0);
    lv_obj_set_style_border_color(button, lv_color_hex(0x3a443b), 0);
    return button;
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
    if (view.dial != VEHICLE_HORIZON) {
        view.demo = view.demo == DEMO_LOST ? DEMO_OFF : view.demo + 1;
        show_external();
        return;
    }
    view.attitude.zero = ZERO_SAMPLING;
    view.attitude.count = 0;
    view.attitude.zero_began = lv_tick_get();
    sensor_wait(tools_text("Hold still · zeroing", "保持静止 · 校零中"));
}

static void select_dial(lv_event_t *event) {
    view.dial = (vehicle_dial_t)(uintptr_t)lv_event_get_user_data(event);
    view.demo = DEMO_OFF;
    view.readings = (vehicle_readings_t){0};
    lv_obj_clean(view.detail);

    view.face = tools_surface(view.detail, 0, 0, 466, 466);
    ui_bg_color(view.face, backgrounds[view.dial]);
    ui_bg_opa(view.face, LV_OPA_COVER);
    lv_obj_add_event_cb(view.face, face_draw, LV_EVENT_DRAW_MAIN, NULL);

    lv_obj_t *return_button = pill(view.detail, 136, 397, 41, 41);
    tools_label(return_button, LV_SYMBOL_LEFT, UI_FONT_SYM, 20, 20, 0xe5ece7, 0);
    lv_obj_add_event_cb(return_button, back_tap, LV_EVENT_CLICKED, NULL);

    view.status = tools_label(view.detail, "", UI_FONT_SYM, 246, 405, accents[view.dial], 0);
    lv_obj_set_width(view.status, 208);
    lv_obj_set_style_text_align(view.status, LV_TEXT_ALIGN_CENTER, 0);
    tools_label_center(view.status, 246, 405);
    lv_obj_t *action = pill(view.detail, 188, 418, 116, 37);
    view.action = tools_label(action, "", UI_FONT_SYM, 58, 18, 0xe5ece7, 0);
    lv_obj_set_width(view.action, 114);
    lv_obj_set_style_text_align(view.action, LV_TEXT_ALIGN_CENTER, 0);
    tools_label_center(view.action, 58, 18);
    lv_obj_add_event_cb(action, action_tap, LV_EVENT_CLICKED, NULL);

    ui_obj_set_hidden(view.menu, true);
    ui_obj_set_hidden(view.detail, false);
    view.detail_open = true;
    if (view.dial == VEHICLE_HORIZON) {
        ui_text(view.action, tools_text("Zero", "校零"));
        tick();
    } else {
        show_external();
    }
}

static void enter(lv_obj_t *parent) {
    view = (vehicle_app_t){0};
    launcher_set_app_fullscreen(true);
    view.menu = tools_surface(parent, 0, 0, 466, 466);
    view.detail = tools_surface(parent, 0, 0, 466, 466);
    ui_obj_set_hidden(view.detail, true);
    lv_obj_t *return_button = pill(view.menu, 118, 57, 43, 43);
    tools_label(return_button, LV_SYMBOL_LEFT, UI_FONT_SYM, 21, 21, 0xe5ece7, 0);
    lv_obj_add_event_cb(return_button, back_tap, LV_EVENT_CLICKED, NULL);
    tools_label(view.menu, tr_app_name("Instruments"), &font_location_24, 233, 80, 0xe5ece7, 1);

    const char *names[] = {tools_text("Redline", "红线"), tools_text("Cold Light", "冷光"),
                            tools_text("Horizon", "地平线")};
    const char *sources[] = {"GNSS / ECU", "OBD-II", tools_text("Onboard IMU", "板载 IMU")};
    for (unsigned i = 0; i < VEHICLE_DIAL_COUNT; ++i) {
        lv_obj_t *button = pill(view.menu, 92, 121 + 78 * i, 282, 64);
        lv_obj_set_style_radius(button, 19, 0);
        tools_label(button, names[i], &font_location_24, 141, 21, accents[i], 1);
        tools_label(button, sources[i], UI_FONT_SYM, 141, 45, 0xabb4ad, 0);
        lv_obj_add_event_cb(button, select_dial, LV_EVENT_CLICKED, (void *)(uintptr_t)i);
    }
}

static void visibility(bool visible) {
    if (!view.detail_open || view.dial != VEHICLE_HORIZON) return;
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
