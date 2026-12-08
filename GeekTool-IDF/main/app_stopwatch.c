#include "demo_mode.h"
// 正向计时器(秒表)—— 从 0 累加。PWR 实体键=开始/暂停/继续;
// 屏上按钮:运行=计圈(lap),停止=归零(reset)。秒环每分钟扫一圈;中心 MM:SS + 百分秒;顶部最近 3 圈。
#include "app.h"
#include "glyph.h"
#include "ui_update.h"
#include "buttons.h"
#include "esp_timer.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

#define CX      233
#define CY      233
#define RING_R  205
#define RING_N  60
#define RING_DR 3
#define CP      13
#define CDR     5
#define SW_OY   168           // 数字顶行 y
#define MAXLAP  30

/* 5×7 点阵字模在 glyph_font5x7[](glyph.c),各计时/表盘 app 共用 */

static bool      s_run, s_dirty, s_ring_lut_ready;
static int16_t   s_ring_xy[RING_N][2];
static int64_t   s_base_us, s_start_us, s_laps[MAXLAP];
static int       s_nlap, s_last_sec = -1, s_last_ring = -2;
static lv_obj_t *g_ringbox, *g_center, *g_cs, *g_hint, *g_lap, *g_btnl;

static int64_t elapsed_us(void) { return s_run ? s_base_us + (esp_timer_get_time() - s_start_us) : s_base_us; }

static void ring_lut_init(void) {
    if (s_ring_lut_ready) return;
    for (int i = 0; i < RING_N; i++) {
        float a = i / (float)RING_N * 6.2832f - 1.5708f;
        s_ring_xy[i][0] = (int16_t)(CX + (int)(cosf(a) * RING_R));
        s_ring_xy[i][1] = (int16_t)(CY + (int)(sinf(a) * RING_R));
    }
    s_ring_lut_ready = true;
}

static void ring_draw_cb(lv_event_t *e) {
    lv_obj_t *o = lv_event_get_target_obj(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t coords;
    lv_obj_get_coords(o, &coords);
    const lv_area_t *clip = &layer->_clip_area;
    int sec = s_last_ring;
    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    dsc.base.obj = o;
    dsc.radius = LV_RADIUS_CIRCLE;
    for (int i = 0; i < RING_N; i++) {
        int x = coords.x1 + s_ring_xy[i][0];
        int y = coords.y1 + s_ring_xy[i][1];
        lv_area_t a = {x - RING_DR, y - RING_DR, x + RING_DR - 1, y + RING_DR - 1};
        if (a.x2 < clip->x1 || a.x1 > clip->x2 || a.y2 < clip->y1 || a.y1 > clip->y2) continue;
        dsc.bg_color = lv_color_hex(sec >= 0 && i == sec ? COL_RED : COL_TXT);
        dsc.bg_opa = (sec >= 0 && i <= sec) ? LV_OPA_COVER : LV_OPA_20;
        lv_draw_rect(layer, &dsc, &a);
    }
}

static void draw_mmss(int secs) {
    // 有符号余数可能含负号；覆盖“-99:-59”和结尾，不改变已有时间显示规则。
    // Signed remainders may include minus signs; fit "-99:-59" and its terminator without changing display rules.
    char b[8]; snprintf(b, sizeof b, "%02d:%02d", (secs / 60) % 100, secs % 60);
    glyph_digits_set(g_center, b, COL_TXT, COL_RED);
}

static void draw_ring(int old_sec, int sec) {
    if (!g_ringbox) return;
    if (old_sec < -1) { lv_obj_invalidate(g_ringbox); return; }
    lv_area_t coords;
    lv_obj_get_coords(g_ringbox, &coords);
    for (int i = 0; i < RING_N; i++) {
        bool old_red = (old_sec >= 0 && i == old_sec), new_red = (sec >= 0 && i == sec);
        bool old_lit = (old_sec >= 0 && i <= old_sec), new_lit = (sec >= 0 && i <= sec);
        if (old_red == new_red && old_lit == new_lit) continue;
        int x = coords.x1 + s_ring_xy[i][0];
        int y = coords.y1 + s_ring_xy[i][1];
        lv_area_t a = {x - RING_DR, y - RING_DR, x + RING_DR - 1, y + RING_DR - 1};
        lv_obj_invalidate_area(g_ringbox, &a);
    }
}

static void set_hint(const char *t, uint32_t col) {
    ui_text(g_hint, t);
    ui_text_color(g_hint, col);
}
static void update_btn(void) {
    ui_text(g_btnl, tr(s_run ? S_LAP : S_RESET));
    ui_text_color(g_btnl, s_run ? COL_TXT : COL_RED);
}
static void update_laps(void) {
    if (s_nlap == 0) { ui_text(g_lap, ""); return; }
    char buf[112] = "";
    int shown = 0;
    for (int k = s_nlap - 1; k >= 0 && shown < 3; k--, shown++) {     // 最近 3 圈,新的在上
        int64_t split = s_laps[k] - (k > 0 ? s_laps[k - 1] : 0);
        int s = (int)(split / 1000000), cs = (int)((split / 10000) % 100);
        char line[32]; snprintf(line, sizeof line, "%d   %02d:%02d.%02d\n", k + 1, s / 60, s % 60, cs);
        strcat(buf, line);
    }
    ui_text(g_lap, buf);
}

static void toggle_run(void) {             // PWR 键:开始 / 暂停 / 继续
    if (s_run) { s_base_us += esp_timer_get_time() - s_start_us; s_run = false; s_dirty = true; set_hint(tr(S_PAUSED_RESUME), COL_TXT2); }
    else       { s_start_us = esp_timer_get_time(); s_run = true; s_dirty = true; set_hint(tr(S_RUNNING_LAP), COL_TXT2); }
    update_btn();
}
static void btn_cb(lv_event_t *e) {        // 屏上按钮:运行=计圈,停止=归零
    (void)e;
    if (s_run) { if (s_nlap < MAXLAP) s_laps[s_nlap++] = elapsed_us(); update_laps(); }
    else {
        s_base_us = 0; s_nlap = 0; s_last_sec = -1; s_dirty = true;
        update_laps(); set_hint(tr(S_KEY_START), COL_TXT2);
    }
}

static void stopwatch_enter(lv_obj_t *parent) {
    ring_lut_init();
    g_ringbox = lv_obj_create(parent);
    lv_obj_remove_style_all(g_ringbox);
    lv_obj_set_size(g_ringbox, lv_pct(100), lv_pct(100));
    lv_obj_remove_flag(g_ringbox, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(g_ringbox, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_add_event_cb(g_ringbox, ring_draw_cb, LV_EVENT_DRAW_MAIN, NULL);

    g_hint = lv_label_create(parent);
    lv_obj_set_style_text_font(g_hint, UI_FONT_M, 0);
    lv_obj_set_style_text_align(g_hint, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(g_hint, LV_ALIGN_TOP_MID, 0, 86);
    set_hint(tr(S_KEY_START), COL_TXT2);

    g_lap = lv_label_create(parent);          // 最近圈
    lv_obj_set_style_text_font(g_lap, UI_FONT_M, 0);
    lv_obj_set_style_text_color(g_lap, lv_color_hex(0x55555a), 0);
    lv_obj_set_style_text_align(g_lap, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(g_lap, "");
    lv_obj_align(g_lap, LV_ALIGN_TOP_MID, 0, 110);

    g_center = glyph_digits_create(parent, CP, CDR);
    lv_obj_set_pos(g_center, CX - (25 * CP) / 2, SW_OY);

    g_cs = lv_label_create(parent);           // 百分秒
    lv_obj_set_style_text_font(g_cs, UI_FONT_L, 0);
    lv_obj_set_style_text_color(g_cs, lv_color_hex(COL_TXT2), 0);
    lv_obj_align(g_cs, LV_ALIGN_TOP_MID, 0, 282);

    lv_obj_t *btn = lv_button_create(parent); // lap / reset
    lv_obj_set_size(btn, 120, 46);
    lv_obj_set_style_bg_color(btn, lv_color_hex(0x1c1c22), 0);
    lv_obj_set_style_radius(btn, 12, 0);
    lv_obj_align(btn, LV_ALIGN_TOP_MID, 0, 322);
    lv_obj_add_event_cb(btn, btn_cb, LV_EVENT_CLICKED, NULL);
    g_btnl = lv_label_create(btn);
    lv_obj_center(g_btnl);

    buttons_reset_control();                 // 清掉前一页面的 PWR 控制事件
    s_run = false; s_dirty = true; s_base_us = 0; s_nlap = 0; s_last_sec = -1; s_last_ring = -2;
    update_btn();
    update_laps();
}

static void stopwatch_tick(void) {
    if (!g_center) return;
    if (buttons_control_pressed()) toggle_run(); // PWR 键:开始/暂停/继续
    if (!s_run && !s_dirty) return;
    s_dirty = false;
    int64_t e = elapsed_us();
    int sec = (int)(e / 1000000);
    if (sec != s_last_sec) { draw_mmss(sec); s_last_sec = sec; }
    int rs = e > 0 ? sec % 60 : -1;
    if (rs != s_last_ring) { int old = s_last_ring; s_last_ring = rs; draw_ring(old, rs); }
    char b[8]; snprintf(b, sizeof b, ".%02d", (int)((e / 10000) % 100));
    ui_text(g_cs, b);
}

static void stopwatch_exit(void) {
    g_ringbox = g_center = g_cs = g_hint = g_lap = g_btnl = NULL;
    s_last_sec = -1; s_last_ring = -2; s_dirty = false;
}

const app_t app_stopwatch = { "stopwatch", COL_TXT, stopwatch_enter, stopwatch_tick, stopwatch_exit, NULL, 20 };

// 拍摄用RAM视图；不触发真实操作。/ RAM-only filming adapter; no real actions.
static void demo_stopwatch_enter(lv_obj_t *parent,unsigned variant){
    (void)variant;stopwatch_enter(parent);
    s_nlap=3;s_laps[0]=4200000;s_laps[1]=8300000;s_laps[2]=12340000;update_laps();
    ui_text(g_btnl,tr(S_LAP));ui_text_color(g_btnl,COL_TXT);
}
static void demo_stopwatch_frame(uint32_t elapsed) {
    s_run=false;s_base_us=(int64_t)(12340+elapsed)*1000;s_dirty=true;stopwatch_tick();
}
const demo_page_t demo_stopwatch={.count=1,.enter=demo_stopwatch_enter,.frame=demo_stopwatch_frame,.exit=stopwatch_exit};
