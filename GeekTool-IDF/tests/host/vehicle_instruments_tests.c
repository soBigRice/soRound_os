#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "app.h"
#include "src/misc/lv_text_private.h"

static unsigned language, home_calls, sensor_reads;
static bool fullscreen, sensor_ok = true;
static float accel_x, accel_y, accel_z = 1.f;

uint8_t settings_lang(void) { return language; }
void launcher_set_app_fullscreen(bool enabled) { fullscreen = enabled; }
void go_home(void) { ++home_calls; }
bool imu_read_accel(float *x, float *y, float *z) {
    ++sensor_reads;
    *x = accel_x; *y = accel_y; *z = accel_z;
    return sensor_ok;
}

#include "../../main/app_vehicle.c"

#define WIDTH 466
_Alignas(LV_DRAW_BUF_ALIGN) static uint16_t tiles[WIDTH * 40];
static uint16_t pixels[WIDTH * WIDTH];
static lv_indev_t *input;
static lv_indev_data_t touch;

static void pointer_read(lv_indev_t *device, lv_indev_data_t *data) {
    (void)device;
    *data = touch;
}

static void tap(int x, int y) {
    lv_obj_update_layout(lv_screen_active());
    touch.point = (lv_point_t){x, y};
    touch.state = LV_INDEV_STATE_PRESSED;
    lv_tick_inc(20);
    lv_indev_read(input);
    touch.state = LV_INDEV_STATE_RELEASED;
    lv_tick_inc(20);
    lv_indev_read(input);
}

static void flush(lv_display_t *display, const lv_area_t *area, uint8_t *source) {
    for (int y = area->y1; y <= area->y2; ++y) {
        for (int x = area->x1; x <= area->x2; ++x) {
            pixels[y * WIDTH + x] = ((uint16_t)source[0] << 8) | source[1];
            source += 2;
        }
    }
    lv_display_flush_ready(display);
}

static void capture(const char *name) {
    lv_refr_now(lv_display_get_default());
    const char *dir = getenv("VEHICLE_CAPTURE_DIR");
    if (!dir) return;
    char output[1024];
    int size = snprintf(output, sizeof output, "%s/%s-%s.ppm", dir, name, language ? "zh" : "en");
    assert(size > 0 && size < (int)sizeof output);
    FILE *file = fopen(output, "wb");
    assert(file);
    fprintf(file, "P6\n466 466\n255\n");
    for (unsigned i = 0; i < WIDTH * WIDTH; ++i) {
        uint16_t p = pixels[i];
        unsigned char rgb[] = { ((p >> 11) & 31) * 255 / 31, ((p >> 5) & 63) * 255 / 63, (p & 31) * 255 / 31 };
        assert(fwrite(rgb, 1, 3, file) == 3);
    }
    assert(fclose(file) == 0);
}

static void assert_glyphs(const lv_font_t *font, const char *text) {
    uint32_t at = 0;
    while (text[at]) {
        uint32_t ch = lv_text_encoded_next(text, &at);
        lv_font_glyph_dsc_t glyph;
        bool ok = lv_font_get_glyph_dsc(font, &glyph, ch, 0);
        if (!ok || glyph.is_placeholder) {
            fprintf(stderr, "Missing glyph U+%04X in %s\n", (unsigned)ch, text);
            assert(false);
        }
    }
}

static void ticks(unsigned count) {
    while (count--) {
        lv_tick_inc(50);
        app_vehicle.tick();
    }
}

static void exercise(void) {
    saved_skin = VEHICLE_SKIN_GT;
    lv_obj_t *screen = lv_screen_active();
    app_vehicle.enter(screen);
    assert(fullscreen && !view.detail_open && view.skin == VEHICLE_SKIN_GT);
    capture("menu-gt");

    assert_glyphs(&font_location_24, tr_app_name(app_vehicle.name));
    assert_glyphs(&font_location_24, "红线冷光地平线重力 G LEAN 坡度");
    assert_glyphs(UI_FONT_SYM, "板载档位行程车速水温横滚俯仰未接入演示行驶停车断连信号中结束传感器不可用静止后重试保持校零调整安装角度姿态估算精简实时倾角重力加速度侧向纵向最大清零左倾右倾水平·°");
    assert_glyphs(&lv_font_montserrat_40, "0123456789.N-+°");

    // Verify 3-skin live switcher (GT -> MONO -> HUD -> GT)
    tap(233, 108);
    assert(view.skin == VEHICLE_SKIN_MONO && saved_skin == VEHICLE_SKIN_MONO);
    capture("menu-mono");
    tap(305, 108);
    assert(view.skin == VEHICLE_SKIN_HUD && saved_skin == VEHICLE_SKIN_HUD);
    capture("menu-hud");
    tap(161, 108);
    assert(view.skin == VEHICLE_SKIN_GT && saved_skin == VEHICLE_SKIN_GT);

    // 1. Redline (Moto) — card 0 at y=136..192 (center 164)
    tap(233, 164);
    assert(view.detail_open && view.dial == VEHICLE_MOTO && !view.readings.available);
    unsigned before = sensor_reads;
    capture("moto-no-source");
    tap(257, 411);
    assert(view.demo == DEMO_RIDE && view.readings.available && view.readings.speed == 72);
    capture("moto-ride");
    tap(257, 411);
    assert(view.demo == DEMO_PARK && view.readings.available && !view.readings.speed);
    capture("moto-park");
    tap(257, 411);
    assert(view.demo == DEMO_LOST && !view.readings.available);
    capture("moto-lost");
    tap(257, 411);
    assert(view.demo == DEMO_OFF && !view.readings.available);
    ticks(3);
    assert(sensor_reads == before);
    tap(161, 411);
    assert(!view.detail_open);

    // 2. Cold Light (Auto) — card 1 at y=200..256 (center 228), test in HUD skin too
    tap(305, 108);
    assert(view.skin == VEHICLE_SKIN_HUD);
    tap(233, 228);
    assert(view.dial == VEHICLE_AUTO && !view.readings.available);
    tap(257, 411);
    assert(view.demo == DEMO_RIDE && view.readings.available && view.readings.rpm == 2840);
    capture("auto-ride-hud");
    tap(257, 411);
    assert(view.demo == DEMO_PARK && view.readings.available && !view.readings.rpm);
    tap(257, 411);
    assert(view.demo == DEMO_LOST && !view.readings.available);
    capture("auto-lost");
    assert(app_vehicle.back() && !view.detail_open);

    // Switch back to GT skin for Horizon
    tap(161, 108);
    assert(view.skin == VEHICLE_SKIN_GT);

    // 3. Horizon (IMU PFD) — card 2 at y=264..320 (center 292)
    accel_x = 0; accel_y = 0; accel_z = 1;
    tap(233, 292);
    assert(view.detail_open && view.dial == VEHICLE_HORIZON && !view.readings.available);
    tap(257, 411);
    ticks(4);
    assert(view.attitude.zero == ZERO_SAMPLING && !view.readings.available);
    app_vehicle.visibility(false);
    assert(view.attitude.zero == ZERO_REQUIRED);
    app_vehicle.visibility(true);
    assert(!view.readings.available);
    tap(257, 411);
    ticks(8);
    assert(view.readings.available && !view.readings.roll_deg && !view.readings.pitch_deg);
    capture("horizon-zero");
    accel_x = .083f; accel_y = .308f; accel_z = .948f;
    ticks(25);
    assert(view.readings.roll_deg == 18 && view.readings.pitch_deg == 5);
    capture("horizon-tilted");
    sensor_ok = false;
    ticks(1);
    assert(!view.readings.available);
    capture("horizon-imu-lost");
    sensor_ok = true;
    ticks(1);
    assert(view.readings.available && view.readings.roll_deg == 18);

    accel_x = .8660254f; accel_y = 0.f; accel_z = .5f;
    tap(257, 411);
    ticks(8);
    assert(view.readings.available && !view.readings.roll_deg && !view.readings.pitch_deg);
    accel_x = 0.f; accel_y = .9f; accel_z = 1.2f;
    ticks(1);
    assert(!view.readings.available);
    tap(257, 411);
    ticks(72);
    accel_y = 0.f; accel_z = 1.f;
    ticks(2);
    assert(view.attitude.zero == ZERO_RETRY && !view.readings.available);
    assert(!strcmp(lv_label_get_text(view.status), tools_text("Hold still and retry", "静止后重试")));
    accel_y = 1.f; accel_z = 0.f;
    tap(257, 411);
    ticks(10);
    assert(view.attitude.zero == ZERO_BAD_MOUNT && !view.readings.available);
    if (language) tap(161, 411);
    else assert(app_vehicle.back());
    assert(!view.detail_open && !app_vehicle.back());

    // 4. G-Force Friction Circle (scroll down to reveal cards 3 & 4)
    accel_x = 0.f; accel_y = 0.f; accel_z = 1.f;
    lv_obj_scroll_to_y(view.list, 140, LV_ANIM_OFF);
    lv_obj_update_layout(view.menu);
    lv_obj_send_event(view.card_btns[VEHICLE_GFORCE], LV_EVENT_CLICKED, NULL);
    assert(view.detail_open && view.dial == VEHICLE_GFORCE);
    ticks(4);
    assert(view.readings.available && view.readings.peak_g < 0.05f);
    accel_x = -0.45f; accel_y = 0.72f; accel_z = 1.0f;
    ticks(12);
    assert(view.readings.available && view.readings.lat_g > 0.65f && view.readings.peak_g > 0.75f);
    assert(view.readings.trail_count >= 10);
    capture("gforce-live");
    // Zero resets peak & re-calibrates
    accel_x = 0.f; accel_y = 0.f; accel_z = 1.f;
    tap(257, 411);
    ticks(4);
    assert(view.readings.available && view.readings.peak_g < 0.05f);
    assert(app_vehicle.back() && !view.detail_open);

    // 5. Lean Angle (MotoGP Peak Memory) — test in MONO skin
    tap(233, 108);
    assert(view.skin == VEHICLE_SKIN_MONO);
    lv_obj_send_event(view.card_btns[VEHICLE_LEAN], LV_EVENT_CLICKED, NULL);
    assert(view.detail_open && view.dial == VEHICLE_LEAN);
    ticks(4);
    assert(view.readings.available && view.readings.lean_deg == 0);
    accel_x = 0.f; accel_y = 0.5736f; accel_z = 0.8192f; // ~+35 deg right lean
    ticks(18);
    assert(view.readings.available && view.readings.lean_deg >= 32 && view.readings.max_right_deg >= 32);
    capture("lean-right-mono");
    accel_x = 0.f; accel_y = -0.4695f; accel_z = 0.8829f; // ~-28 deg left lean
    ticks(18);
    assert(view.readings.lean_deg <= -25 && view.readings.max_left_deg >= 25 && view.readings.max_right_deg >= 32);
    assert(app_vehicle.back() && !view.detail_open);

    // Exit app via top-left circular back button
    tap(134, 62);
    app_vehicle.exit();
    lv_obj_clean(screen);
}

int main(void) {
    lv_init();
    i18n_init();
    lv_display_t *display = lv_display_create(WIDTH, WIDTH);
    lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565_SWAPPED);
    lv_display_set_buffers(display, tiles, NULL, sizeof tiles, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(display, flush);
    lv_obj_set_style_bg_color(lv_screen_active(), lv_color_black(), 0);
    lv_obj_set_style_bg_opa(lv_screen_active(), LV_OPA_COVER, 0);
    input = lv_indev_create();
    lv_indev_set_type(input, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(input, pointer_read);
    for (language = 0; language < 2; ++language) exercise();
    assert(home_calls == 2);
    lv_deinit();
    puts("Vehicle instruments: 3 skins, 5 dials, bilingual RGB565_SWAPPED, touch, demo, G-Force, Lean Angle, gravity zero and sensor recovery passed");
}
