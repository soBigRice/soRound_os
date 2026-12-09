// 启动器(小面积运动设计)+ App 框架 + 导航 —— LVGL 9
// 静止黑底,居中一个大图标;切换只动中心一小块(短滑+淡入淡出,不整屏滑)→ 从设计上避开撕裂。
#include "app.h"
#include "demo_mode.h"
#include "power.h"
#include "lock.h"
#include "buttons.h"
#include "glyph.h"
#include "launcher_icons.h"
#include "tools_ui.h"
#include "weather_ui.h"
#include "weather_location_ui.h"
#include "quickpanel.h"
#include "companion_icons.h"
#include "font_companion.h"
#include "font_stocks.h"
#include "font_mimi.h"
#include "ui_persistence.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "esp_pm.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <math.h>
#include <stdlib.h>

#define ICON 204
#define SWAP_MS    220    // 切换动画总时长(ms);半程滑出、半程滑入
#define SWAP_SLIDE 56     // 中心块滑动幅度(px,越小越不易撕裂)

// 注册表
const app_t *const APPS[] = { &app_wifi, &app_i2c, &app_sys, &app_weather, &app_calendar, &app_countdown, &app_stopwatch, &app_settings, &app_ota, &app_audio, &app_level, &app_maze, &app_fluid, &app_dice, &app_mouse, &app_twin, &app_answers, &app_zodiac, &app_merit, &app_pixels, &app_garden, &app_focus, &app_capsules, &app_watchfaces, &app_stocks, &app_mimi, &app_vehicle };
const int APP_COUNT = sizeof(APPS) / sizeof(APPS[0]);

static lv_obj_t *launcher_screen, *app_screen;
static lv_obj_t *g_icon, *g_iconart, *g_name, *g_title, *g_back, *g_batt, *g_bolt;
static lv_obj_t *g_back_label, *g_backdots;
static lv_obj_t *g_batt_percent;
static lv_obj_t *g_nextart, *g_arc_nav, *g_idx_lbl;
static int16_t s_arc_xy[sizeof(APPS) / sizeof(APPS[0])][2];
static bool s_arc_ready;
static int s_arc_active = -1;
static const app_t *cur_app;
static const app_t *s_demo_source;
static bool s_demo_fullscreen;
static bool s_app_fullscreen;
static int cur, pending_app;
static pwr_state_t s_last_pwr = PWR_UNKNOWN;
static uint32_t s_last_batt_color = UINT32_MAX;
static int s_last_soc = -1;
static lv_timer_t *s_app_timer, *s_battery_timer;
static bool s_screen_off;
static bool s_app_visible;
static uint32_t s_tick_at;
static void battery_visibility(bool covered);
static bool battery_covered(void) {
    // OTA 按页面约定只显示一个点阵圆圈;快捷面板完全遮挡顶层;收起实线电量层避免每帧重绘458×458圆弧。
    return lock_is_locked() || quickpanel_is_open() || cur_app == &app_ota || s_demo_source == &app_ota || s_demo_fullscreen || s_app_fullscreen;
}
static void header_app_style(void) {
    const app_t *shown=s_demo_source?s_demo_source:cur_app;
    // OTA 的贴边点阵环需要透明点阵返回键;其他 App 保持原有圆形按钮。
    bool ota = shown == &app_ota;
    bool weather = shown == &app_weather;
    bool wifi = shown == &app_wifi;
    bool watchfaces = shown == &app_watchfaces;
    bool controls = shown == &app_settings || wifi || watchfaces;
    bool book = shown == &app_answers || shown == &app_zodiac || shown == &app_merit;
    bool pixels = shown == &app_pixels;
    bool stocks = shown == &app_stocks;
    bool swiss = wifi || watchfaces;
    bool thin_ring = stocks || swiss;
    bool compact = weather || controls || book || stocks;
    bool tools = shown == &app_audio || shown == &app_level;
    bool companion = shown == &app_garden || shown == &app_focus || shown == &app_capsules || shown == &app_mouse || shown == &app_watchfaces;
    // 天气页沿用系统返回/电量语义,仅局部匹配已确认的 AMOLED 版式。
    // 退出后恢复既有尺寸、字体和电量环,不把天气配色扩散到其他 App。
    lv_obj_set_style_text_font(g_title, shown == &app_mimi ? &font_mimi_24 : stocks ? &font_stocks_24 : companion ? &font_companion_24 : (compact || pixels) ? &font_location_24 : UI_FONT_L, 0);
    lv_obj_set_style_text_letter_space(g_title, wifi ? 2 : 0, 0);
    lv_obj_set_style_text_color(g_title, lv_color_hex(COL_TXT), 0);
    lv_obj_set_width(g_title,compact?166:LV_SIZE_CONTENT);
    lv_label_set_long_mode(g_title,LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_align(g_title,LV_TEXT_ALIGN_CENTER,0);
    lv_obj_align(g_title, LV_ALIGN_TOP_MID, 0, stocks ? 56 : compact ? 52 : 46);
    lv_obj_set_size(g_back, swiss ? 40 : (controls || book || stocks) ? 44 : (compact ? 40 : 48), swiss ? 40 : (controls || book || stocks) ? 44 : (compact ? 40 : 48));
    lv_obj_align(g_back, LV_ALIGN_TOP_MID, stocks ? -111 : (controls || book) ? -110 : -100, stocks ? 53 : swiss ? 50 : compact ? 52 : 40);
    lv_obj_align(g_bolt,LV_ALIGN_TOP_MID,(weather || shown == &app_fluid)?-30:0,14);
    lv_obj_set_style_bg_color(g_back, lv_color_hex(weather ? 0x22272a : 0x16161a), 0);
    // A版股票与方案C Wi-Fi/表盘使用 3px 细环；其余页面每次进入/返回都恢复原尺寸和电量语义。
    // Stock A and Plan C Wi-Fi/Watchfaces use a thin 3px ring; other pages restore standard ring semantics.
    lv_obj_set_size(g_batt, thin_ring ? 450 : 458, thin_ring ? 450 : 458);lv_obj_center(g_batt);
    lv_obj_set_style_arc_width(g_batt, thin_ring ? 3 : weather ? 6 : 8, LV_PART_MAIN);
    lv_obj_set_style_arc_width(g_batt, thin_ring ? 3 : weather ? 6 : 8, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(g_batt, lv_color_hex(thin_ring ? 0x222326 : weather ? 0x22272a : (tools ? TOOLS_FAINT : 0x15151a)), LV_PART_MAIN);
    if (s_last_batt_color == COL_TXT || s_last_batt_color == TOOLS_WHITE) {
        s_last_batt_color = tools ? TOOLS_WHITE : COL_TXT;
        lv_obj_set_style_arc_color(g_batt,lv_color_hex(s_last_batt_color),LV_PART_INDICATOR);
    }
    lv_obj_set_style_bg_opa(g_back, (ota || stocks || swiss) ? LV_OPA_TRANSP : LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(g_back, (ota || weather || stocks) ? 0 : 1, 0);
    lv_obj_set_style_border_color(g_back, lv_color_hex(swiss ? 0x2a303c : COL_TXT2), 0);
    lv_obj_set_style_border_opa(g_back, swiss ? LV_OPA_COVER : LV_OPA_50, 0);
    lv_label_set_text(g_back_label, LV_SYMBOL_LEFT);
    lv_obj_set_style_text_color(g_back_label, lv_color_hex(COL_TXT), 0);
    if (weather || stocks || swiss) lv_obj_set_style_text_font(g_back_label, &lv_font_montserrat_20, 0);
    else lv_obj_remove_local_style_prop(g_back_label, LV_STYLE_TEXT_FONT, 0);
    lv_obj_center(g_back_label);
    if (tools) {
        tools_header(g_title,g_back,g_back_label);
    }
    if (ota) {
        lv_obj_add_flag(g_back_label, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(g_backdots, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(g_back_label, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(g_backdots, LV_OBJ_FLAG_HIDDEN);
    }
}

/* ---- Native icon widget; the registry order is unchanged. ---- */
_Static_assert(sizeof(APPS)/sizeof(APPS[0])==LAUNCHER_ICON_COUNT+COMPANION_ICON_COUNT,"Every app needs a launcher icon");
static void draw_icon(int i) {
    companion_launcher_icon_set(g_iconart,i);
}

/* ---- 底部 27 点圆弧位置尺(方案 A): 单控件自绘 + 局部脏点失效，切页零额外动画开销 ---- */
static void arc_nav_init_lut(void) {
    if (s_arc_ready) return;
    for (int i = 0; i < APP_COUNT; ++i) {
        float deg = 132.0f - (float)i * 84.0f / (float)(APP_COUNT - 1);
        float rad = deg * (3.14159265f / 180.0f);
        s_arc_xy[i][0] = (int16_t)(233 + (int)lroundf(cosf(rad) * 198.0f));
        s_arc_xy[i][1] = (int16_t)(233 + (int)lroundf(sinf(rad) * 198.0f));
    }
    s_arc_ready = true;
}
static void arc_nav_draw(lv_event_t *e) {
    arc_nav_init_lut();
    lv_obj_t *obj = lv_event_get_target_obj(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    const lv_area_t *clip = &layer->_clip_area;
    if (clip->y2 < 370) return;
    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    dsc.base.obj = obj;
    dsc.radius = LV_RADIUS_CIRCLE;
    dsc.bg_opa = LV_OPA_COVER;
    for (int i = 0; i < APP_COUNT; ++i) {
        int r = (i == s_arc_active) ? 4 : 2;
        lv_area_t a = { s_arc_xy[i][0] - r, s_arc_xy[i][1] - r, s_arc_xy[i][0] + r - 1, s_arc_xy[i][1] + r - 1 };
        if (a.x2 < clip->x1 || a.x1 > clip->x2 || a.y2 < clip->y1 || a.y1 > clip->y2) continue;
        dsc.bg_color = lv_color_hex(i == s_arc_active ? COL_RED : 0x323844);
        lv_draw_rect(layer, &dsc, &a);
    }
}
static void arc_nav_update(int i) {
    arc_nav_init_lut();
    int old = s_arc_active;
    s_arc_active = i;
    if (g_arc_nav && old != i) {
        if (old >= 0 && old < APP_COUNT) {
            lv_area_t a = { s_arc_xy[old][0] - 5, s_arc_xy[old][1] - 5, s_arc_xy[old][0] + 5, s_arc_xy[old][1] + 5 };
            lv_obj_invalidate_area(g_arc_nav, &a);
        }
        if (i >= 0 && i < APP_COUNT) {
            lv_area_t a = { s_arc_xy[i][0] - 5, s_arc_xy[i][1] - 5, s_arc_xy[i][0] + 5, s_arc_xy[i][1] + 5 };
            lv_obj_invalidate_area(g_arc_nav, &a);
        }
    }
    if (g_idx_lbl) lv_label_set_text_fmt(g_idx_lbl, "%02d / %02d", i + 1, APP_COUNT);
}

/* ---- 切换当前居中 app:换几何图标 + 名字 + 底部圆弧位置点 ---- */
static void set_app_name(int i) {
    const app_t *app=APPS[i];
    bool companion=app==&app_garden || app==&app_focus || app==&app_capsules || app==&app_watchfaces;
    // 新应用名称使用其完整字库；直接切换与动画中点共用同一绑定。
    // Bind new names to their complete font on both direct and animated switches.
    lv_obj_set_style_text_font(g_name,app==&app_mimi?&font_mimi_24:app==&app_stocks?&font_stocks_24:companion?&font_companion_24:&font_location_24,0);
    lv_label_set_text(g_name,tr_app_name(app->name));
    arc_nav_update(i);
}
static void apply_app(int i) {
    cur = i;
    draw_icon(i);
    set_app_name(i);
}

/* ---- 小面积切换动画:中心图标+名字 半程滑出淡出 → 中点换内容 → 反向滑入淡入。
       黑底全程不动,只重绘中心一小块,从设计上避开整屏滑的撕裂。 ---- */
static int  swap_exit_x;     // 本次滑出的半程目标 x(正负取决于左右滑)
static int queued_dir;
static bool queued_open;
static void nav(int dir);
static void enter_app(void);
static bool swapped;         // 本次动画是否已在中点换过内容

static void swap_exec(void *var, int32_t v) {        // v: 0..256
    int32_t  x;
    lv_opa_t opa;
    if (v < 128) {                                   // 前半:旧内容滑出 + 淡出
        x   = swap_exit_x * v / 128;
        opa = LV_OPA_COVER - LV_OPA_COVER * v / 128;
    } else {                                         // 后半:新内容从反向滑入 + 淡入
        if (!swapped) {
            cur = pending_app;
            lv_obj_add_flag(g_iconart, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_style_opa_layered(g_iconart, LV_OPA_COVER, 0);
            lv_obj_set_style_opa(g_iconart, LV_OPA_COVER, 0);
            lv_obj_remove_flag(g_nextart, LV_OBJ_FLAG_HIDDEN);
            lv_obj_t *old = g_iconart; g_iconart = g_nextart; g_nextart = old;
            set_app_name(cur);
            swapped = true;
        }
        int32_t w = v - 128;                         // 0..128
        x   = -swap_exit_x * (128 - w) / 128;
        opa = LV_OPA_COVER * w / 128;
    }
    lv_obj_set_style_translate_x(g_icon, x, 0);
    // 暗盘底座与图标随同淡入淡出；单层图标直接改 opa，免去 24KB PSRAM ARGB8888 离屏层。
    // The matte dial pedestal and artwork fade together without an offscreen layer for single-mask icons.
    lv_obj_set_style_bg_opa(g_icon, opa, 0);
    lv_obj_set_style_border_opa(g_icon, opa, 0);
    bool layered = companion_launcher_icon_needs_layer(cur);
    lv_obj_set_style_opa_layered(g_iconart, layered ? opa : LV_OPA_COVER, 0);
    lv_obj_set_style_opa(g_iconart, layered ? LV_OPA_COVER : opa, 0);
    lv_obj_set_style_translate_x(g_name, x, 0);
    lv_obj_set_style_opa(g_name, opa, 0);
}

static void swap_completed(lv_anim_t *a) {
    (void)a;
    bool open = queued_open; queued_open = false;
    int dir = queued_dir; queued_dir = 0;
    if (open && !cur_app && !lock_is_locked() && !quickpanel_is_open() &&
        lv_screen_active() == launcher_screen) enter_app();
    else if (dir) nav(dir);
}
static void nav(int dir) {
    queued_open = false;
    if (lv_anim_get(&swap_exit_x, swap_exec)) { queued_dir = dir; return; }  // 最多缓存一个后续方向,快速连击也有响应
    pending_app = (cur + dir + APP_COUNT) % APP_COUNT;
    // 准备下一图标发生在动画开始前;中间帧只交换已建好的对象。
    companion_launcher_icon_set(g_nextart,pending_app);
    swap_exit_x = -SWAP_SLIDE * dir;                   // 左滑(下一个)向左出,右滑反之
    swapped     = false;

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, &swap_exit_x);                 // 占位 var,仅用于识别动画句柄
    lv_anim_set_exec_cb(&a, swap_exec);
    lv_anim_set_values(&a, 0, 256);
    lv_anim_set_duration(&a, SWAP_MS);
    lv_anim_set_completed_cb(&a, swap_completed);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    lv_anim_start(&a);
}

static void launcher_gesture_cb(lv_event_t *e) {
    lv_dir_t d = lv_indev_get_gesture_dir(lv_indev_active());
    if (d == LV_DIR_LEFT)       nav(+1);
    else if (d == LV_DIR_RIGHT) nav(-1);
}
static void arrow_prev_cb(lv_event_t *e) { nav(-1); }
static void arrow_next_cb(lv_event_t *e) { nav(+1); }

/* ---- 软件看门狗:盯 LVGL/渲染任务是否还在调度。卡死(LVGL 断言 halt、DMA 信号量永等、死循环等)
       ≥5s 就重启自恢复。硬件 panic 已配置成重启,但"纯卡死"不触发硬件看门狗,故补一个软的。 ---- */
static volatile uint32_t s_lvgl_hb;             // 心跳:由 app_tick_timer(LVGL 任务,20ms)累加
uint32_t launcher_heartbeat(void){return s_lvgl_hb;}
static void render_watchdog(void *arg) {
    (void)arg;
    uint32_t last = 0;
    int stuck = 0;
#ifdef ESP_PLATFORM
    UBaseType_t lowest_stack=(UBaseType_t)-1;
    TaskHandle_t ui_task=NULL;
#endif
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000));
#ifdef ESP_PLATFORM
        // 在独立看门狗中测实际LVGL任务，避免把日志栈算进绘制路径；IDF的水位单位为字节。
        // Sample the real LVGL task from this watchdog, outside the draw stack; IDF reports bytes.
        if(!ui_task)ui_task=xTaskGetHandle("taskLVGL");
        if(ui_task) {
            UBaseType_t free_stack=uxTaskGetStackHighWaterMark(ui_task);
            if(free_stack<lowest_stack) {
                lowest_stack=free_stack;
                ESP_LOGI("wdog","LVGL stack hwm_bytes=%u heartbeat=%lu",(unsigned)free_stack,(unsigned long)s_lvgl_hb);
            }
        }
#endif
        if (s_lvgl_hb == last) {
            if (++stuck >= 5) {                  // 连续 5s 无心跳 → 渲染任务卡死,重启
                ESP_LOGE("wdog", "LVGL task stalled >=5s -> restart");
                esp_restart();
            }
        } else { last = s_lvgl_hb; stuck = 0; }
    }
}

/* ---- 触摸加速(touch boost):有输入活动就把 CPU 钉到 240MHz,空闲 400ms 释放回 DFS。
       没有它,滑动/动画起步时 CPU 还在 80MHz,DFS 升频有迟滞 → 前几帧掉帧的"粘滞感"。 ---- */
static esp_pm_lock_handle_t s_boost;
static bool s_boosted;
void launcher_touch_boost(void) {
    if (s_boost && !s_boosted) {
        s_boosted = true;
        esp_pm_lock_acquire(s_boost);
    }
}
void launcher_set_screen_off(bool off) {
    if (s_screen_off == off) return;
    s_screen_off = off;
    if (s_app_timer) {
        uint32_t period = (off && (!cur_app || !cur_app->tick_in_background)) ? 500 : 20;
        lv_timer_set_period(s_app_timer, period);
    }
    if (s_battery_timer) {
        if (off) lv_timer_pause(s_battery_timer);
        else     lv_timer_resume(s_battery_timer);
    }
}
static void touch_boost_poll(void) {
    if (!s_boost) return;
    bool want = lv_display_get_inactive_time(NULL) < 400;
    if (want != s_boosted) {
        s_boosted = want;
        if (want) esp_pm_lock_acquire(s_boost);
        else      esp_pm_lock_release(s_boost);
    }
}

/* ---- App 生命周期 ---- */
bool launcher_app_visible(void) {
    return cur_app && !lock_is_locked() && !quickpanel_is_open();
}
static void app_tick_timer(lv_timer_t *t) {
    (void)t;
    s_lvgl_hb++;
    touch_boost_poll();
    if (queued_open && (lock_is_locked() || quickpanel_is_open())) queued_open = false;
    battery_visibility(battery_covered());
    if (!cur_app) return;
    bool visible = launcher_app_visible();
    uint32_t now = lv_tick_get();
    if (visible != s_app_visible) {
        buttons_reset_control();              // 遮挡/恢复不能重放之前的实体键事件
        s_app_visible = visible;
        s_tick_at = now;
        if (cur_app->visibility) cur_app->visibility(visible);
    }
    if (!cur_app->tick || (!visible && !cur_app->tick_in_background)) return;
    uint32_t period = cur_app->tick_period_ms ? cur_app->tick_period_ms : 50;
    if (now - s_tick_at < period) return;
    // 保留平均 50ms 的旧节拍,忙时不连跑补帧;动态页独立使用 20ms。
    s_tick_at += ((now - s_tick_at) / period) * period;
    cur_app->tick();
}
// 返回:先给当前 app 一次机会消费(如设置的二级子页 → 退回一级);没消费才退出 app 回启动器。
static void app_back(void) {
    if (cur_app && cur_app->back && cur_app->back()) return;
    go_home();
}
static void app_gesture_cb(lv_event_t *e) {
    if (lv_indev_get_gesture_dir(lv_indev_active()) == LV_DIR_RIGHT) app_back();
}
static void back_cb(lv_event_t *e) { app_back(); }

static void enter_app(void) {
    cur_app = APPS[cur];
    battery_visibility(battery_covered());
    header_app_style();
    s_app_visible = true; s_tick_at = lv_tick_get();
    ESP_LOGI("app", "enter %s | free internal=%u psram=%u", cur_app->name,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));   // 盯住内部 RAM:依次开 app 应保持平稳,不再逐次掉
    app_screen = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(app_screen, lv_color_black(), 0);
    lv_obj_remove_flag(app_screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(app_screen, app_gesture_cb, LV_EVENT_GESTURE, NULL);
    lv_label_set_text(g_title, tr_app_name(cur_app->name));   // 默认标题 = app 名(按语言)
    lv_obj_remove_flag(g_title, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(g_back, LV_OBJ_FLAG_HIDDEN);
    if (cur_app == &app_audio || cur_app == &app_level) {
        lv_label_set_text(g_title, cur_app == &app_audio ? tools_text("AUDIO","音频") : tools_text("LEVEL","水平仪"));
        tools_label_center(g_title,233,63);
    }
    if (cur_app->enter) cur_app->enter(app_screen);     // app 可在 enter 里改标题(天气→城市)
    lv_screen_load(app_screen);
}

// 区分"点按进入"与"滑动切换":记下按下点,松手时位移很小才算点按 → 杜绝滑动时误进 app
static lv_point_t s_press_pt;
static void icon_pressed(lv_event_t *e) {
    lv_indev_t *id = lv_indev_active();
    if (id) lv_indev_get_point(id, &s_press_pt);
}
static void icon_released(lv_event_t *e) {
    lv_indev_t *id = lv_indev_active();
    if (!id) return;
    lv_point_t p;
    lv_indev_get_point(id, &p);
    int dx = p.x - s_press_pt.x, dy = p.y - s_press_pt.y;
    if (dx * dx + dy * dy > 22 * 22) return;            // 位移 >22px = 滑动,不进 app
    if (lv_anim_get(&swap_exit_x, swap_exec)) {
        // 动画结束后进入本次滑动的目标，后续导航可取消。
        // Open the destination after the swap; further navigation cancels the tap.
        queued_open = true;
        queued_dir = 0;
        return;
    }
    enter_app();
}

static void demo_start_deferred(void *arg) {
    (void)arg;if(cur_app!=&app_settings || lock_is_locked())return;go_home();cur_app=&app_demo;
    // 使用正常生命周期和标题层；不改变启动器注册顺序。/ Reuse the normal lifecycle without changing app indices.
    battery_visibility(battery_covered());header_app_style();s_app_visible=true;s_tick_at=lv_tick_get();
    app_screen=lv_obj_create(NULL);lv_obj_set_style_bg_color(app_screen,lv_color_black(),0);
    lv_obj_remove_flag(app_screen,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(g_title,LV_OBJ_FLAG_HIDDEN);lv_obj_remove_flag(g_back,LV_OBJ_FLAG_HIDDEN);
    app_demo.enter(app_screen);lv_screen_load(app_screen);
}
void launcher_start_demo(void) {
    lv_async_call_cancel(demo_start_deferred,NULL);lv_async_call(demo_start_deferred,NULL);
}
void launcher_demo_chrome(bool visible) {
    s_demo_fullscreen=!visible;battery_visibility(battery_covered());
    if(!visible){lv_obj_add_flag(g_title,LV_OBJ_FLAG_HIDDEN);lv_obj_add_flag(g_back,LV_OBJ_FLAG_HIDDEN);}
    else if(s_demo_source && cur_app){lv_obj_remove_flag(g_title,LV_OBJ_FLAG_HIDDEN);lv_obj_remove_flag(g_back,LV_OBJ_FLAG_HIDDEN);}
}
void launcher_demo_header(const app_t *source) {
    s_demo_source=source;header_app_style();launcher_demo_chrome(source!=&app_watchfaces);
}
bool launcher_demo_active(void){return cur_app==&app_demo;}

void launcher_set_title(const char *t) {
    if (g_title) lv_label_set_text(g_title, t);
}
void launcher_set_app_fullscreen(bool fullscreen) {
    s_app_fullscreen=fullscreen;
    if (fullscreen) {
        lv_obj_add_flag(g_title,LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(g_back,LV_OBJ_FLAG_HIDDEN);
    }
    battery_visibility(battery_covered());
}

void go_home(void) {
    if (!cur_app) return;
    lv_obj_add_flag(g_title, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(g_back, LV_OBJ_FLAG_HIDDEN);
    if (cur_app->exit) cur_app->exit();
    s_app_fullscreen=false;
    // App退出立即异步唤醒持久层尽快落盘，不阻塞 LVGL 渲染线程等待 Flash 擦写。
    // Exit hooks submit final snapshots; flush asynchronously so Flash writes never stall LVGL.
    ui_persistence_flush_async();
    cur_app = NULL;
    battery_visibility(battery_covered());
    header_app_style();
    lv_screen_load(launcher_screen);
    if (app_screen) { lv_obj_delete_async(app_screen); app_screen = NULL; }
}

/* ---- 全局下拉:顶部边缘热区,任意界面从最顶下拉 → 打开快捷面板。
       热区挂 lv_layer_top();锁屏时表盘(也在 layer_top 且被移到最前)盖住它 → 锁屏不触发,正合要求。 ---- */
static void hotzone_gesture_cb(lv_event_t *e) {
    (void)e;
    if (cur_app!=&app_demo && lv_indev_get_gesture_dir(lv_indev_active()) == LV_DIR_BOTTOM) quickpanel_open();
}

static void battery_ring_draw(lv_event_t *event) {
    lv_obj_t *ring = lv_event_get_current_target(event);
    lv_layer_t *layer = lv_event_get_layer(event);
    lv_area_t area;
    lv_obj_get_coords(ring, &area);
    int left = lv_obj_get_style_pad_left(ring, LV_PART_MAIN);
    int right = lv_obj_get_style_pad_right(ring, LV_PART_MAIN);
    int top = lv_obj_get_style_pad_top(ring, LV_PART_MAIN);
    int bottom = lv_obj_get_style_pad_bottom(ring, LV_PART_MAIN);
    int radius = LV_MIN(lv_area_get_width(&area) - left - right,
                        lv_area_get_height(&area) - top - bottom) / 2;
    int inset = LV_MAX4(lv_obj_get_style_pad_left(ring, LV_PART_INDICATOR),
                        lv_obj_get_style_pad_right(ring, LV_PART_INDICATOR),
                        lv_obj_get_style_pad_top(ring, LV_PART_INDICATOR),
                        lv_obj_get_style_pad_bottom(ring, LV_PART_INDICATOR));
    int inner = radius - LV_MAX(lv_obj_get_style_arc_width(ring, LV_PART_MAIN),
                          inset + lv_obj_get_style_arc_width(ring, LV_PART_INDICATOR)) - 2;
    if (inner <= 0) return;
    int cx = area.x1 + radius + left, cy = area.y1 + radius + top;
    const lv_area_t *clip = &layer->_clip_area;
    int dx = LV_MAX(abs(clip->x1 - cx), abs(clip->x2 - cx));
    int dy = LV_MAX(abs(clip->y1 - cy), abs(clip->y2 - cy));
    // 圆环内侧不含像素，中心脏块无需反复计算两层弧的遮罩。
    // Center tiles wholly inside the ring need neither arc mask.
    if (dx * dx + dy * dy < inner * inner) lv_event_stop_processing(event);
}

/* ---- 顶层悬浮:电量环 + 标题 + 返回 + 下拉热区 + 快捷面板 ---- */
static void build_overlay(void) {
    lv_obj_t *top = lv_layer_top();

    g_batt = lv_arc_create(top);
    lv_obj_set_size(g_batt, 458, 458);
    lv_obj_center(g_batt);
    lv_arc_set_rotation(g_batt, 270);
    lv_arc_set_bg_angles(g_batt, 0, 360);
    lv_arc_set_range(g_batt, 0, 100);
    lv_arc_set_value(g_batt, 0);                 // 真实电量由 battery_timer_cb 填
    lv_obj_remove_style(g_batt, NULL, LV_PART_KNOB);
    lv_obj_add_event_cb(g_batt, battery_ring_draw, LV_EVENT_DRAW_MAIN | LV_EVENT_PREPROCESS, NULL);
    lv_obj_remove_flag(g_batt, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_color(g_batt, lv_color_hex(0x15151a), LV_PART_MAIN);
    lv_obj_set_style_arc_width(g_batt, 8, LV_PART_MAIN);
    lv_obj_set_style_arc_color(g_batt, lv_color_hex(COL_RING), LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(g_batt, 8, LV_PART_INDICATOR);

    // Weather uses a small percentage instead of rasterizing a screen-sized
    // battery arc for every partial scroll tile. The other pages retain it.
    g_batt_percent=lv_label_create(top);
    lv_label_set_text(g_batt_percent,"--%");
    lv_obj_set_style_text_font(g_batt_percent,&lv_font_montserrat_14,0);
    lv_obj_set_style_text_color(g_batt_percent,lv_color_hex(COL_TXT),0);
    lv_obj_align(g_batt_percent,LV_ALIGN_TOP_MID,12,16);
    lv_obj_add_flag(g_batt_percent,LV_OBJ_FLAG_HIDDEN);

    // 充电状态图标(⚡):顶端居中,默认隐藏。充电时呼吸、充满时常亮(只动这一小块)
    g_bolt = lv_label_create(top);
    lv_label_set_text(g_bolt, LV_SYMBOL_CHARGE);
    lv_obj_set_style_text_font(g_bolt, UI_FONT_SYM, 0);
    lv_obj_set_style_text_color(g_bolt, lv_color_hex(COL_RING), 0);
    lv_obj_align(g_bolt, LV_ALIGN_TOP_MID, 0, 14);
    lv_obj_add_flag(g_bolt, LV_OBJ_FLAG_HIDDEN);

    g_title = lv_label_create(top);
    lv_label_set_text(g_title, "");
    // ★必须显式设带中文 fallback 的字体:不设则继承 LV_FONT_DEFAULT(montserrat_14,无 fallback),
    //   中文标题(如"设置")渲染成占位方块 —— 实机踩过的坑。
    lv_obj_set_style_text_font(g_title, UI_FONT_L, 0);
    lv_obj_set_style_text_color(g_title, lv_color_hex(COL_TXT), 0);
    lv_obj_align(g_title, LV_ALIGN_TOP_MID, 0, 46);
    lv_obj_add_flag(g_title, LV_OBJ_FLAG_HIDDEN);

    // 返回键:圆形描边(Nothing 风)—— 深底 + 细灰环 + 白箭头
    g_back = lv_obj_create(top);
    lv_obj_set_size(g_back, 48, 48);
    lv_obj_set_style_radius(g_back, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(g_back, lv_color_hex(0x16161a), 0);
    lv_obj_set_style_bg_opa(g_back, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(g_back, 1, 0);
    lv_obj_set_style_border_color(g_back, lv_color_hex(COL_TXT2), 0);
    lv_obj_set_style_border_opa(g_back, LV_OPA_50, 0);
    lv_obj_set_style_pad_all(g_back, 0, 0);
    lv_obj_align(g_back, LV_ALIGN_TOP_MID, -100, 40);
    lv_obj_remove_flag(g_back, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(g_back, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(g_back, back_cb, LV_EVENT_CLICKED, NULL);
    g_back_label = lv_label_create(g_back);
    lv_label_set_text(g_back_label, LV_SYMBOL_LEFT);
    lv_obj_set_style_text_color(g_back_label, lv_color_hex(COL_TXT), 0);
    lv_obj_center(g_back_label);
    g_backdots = lv_obj_create(g_back);
    lv_obj_remove_style_all(g_backdots);
    lv_obj_set_size(g_backdots, 48, 48);
    lv_obj_remove_flag(g_backdots, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(g_backdots, LV_OBJ_FLAG_EVENT_BUBBLE | LV_OBJ_FLAG_HIDDEN);
    glyph_line(g_backdots, 28, 17, 21, 24, 4, 1, COL_TXT);
    glyph_line(g_backdots, 21, 24, 28, 31, 4, 1, COL_TXT);
    lv_obj_add_flag(g_back, LV_OBJ_FLAG_HIDDEN);

    // 顶部边缘下拉热区(透明、仅最顶 30px):只在屏幕最顶起手的下拉才触发,避开列表纵向滚动误触
    lv_obj_t *hz = lv_obj_create(top);
    lv_obj_remove_style_all(hz);
    lv_obj_set_size(hz, lv_pct(100), 30);
    lv_obj_align(hz, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_set_style_bg_opa(hz, LV_OPA_TRANSP, 0);
    lv_obj_remove_flag(hz, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(hz, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(hz, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(hz, hotzone_gesture_cb, LV_EVENT_GESTURE, NULL);

    quickpanel_init(top);   // 全局快捷面板:挂 layer_top,初始隐藏在屏幕上方,等热区下拉
}

/* ---- 电量/充电状态:周期读 AXP2101,更新电量环颜色 + ⚡ 图标 ---- */
static void bolt_opa_cb(void *obj, int32_t v) { lv_obj_set_style_opa((lv_obj_t *)obj, (lv_opa_t)v, 0); }

static void bolt_breath(bool on) {
    lv_anim_delete(g_bolt, bolt_opa_cb);
    if (!on) { lv_obj_set_style_opa(g_bolt, LV_OPA_COVER, 0); return; }
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, g_bolt);
    lv_anim_set_exec_cb(&a, bolt_opa_cb);
    lv_anim_set_values(&a, LV_OPA_50, LV_OPA_COVER);
    lv_anim_set_duration(&a, 700);
    lv_anim_set_playback_duration(&a, 700);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_start(&a);
}

static void battery_visibility(bool covered) {
    static int previous=-1;
    int mode=covered?0:(cur_app==&app_weather || cur_app==&app_fluid)?1:2;
    if(mode==previous)return;
    previous=mode;
    if(mode==2)lv_obj_remove_flag(g_batt,LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(g_batt,LV_OBJ_FLAG_HIDDEN);
    if(mode==1)lv_obj_remove_flag(g_batt_percent,LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(g_batt_percent,LV_OBJ_FLAG_HIDDEN);
    if (covered) {
        lv_obj_add_flag(g_bolt, LV_OBJ_FLAG_HIDDEN);
        bolt_breath(false);
    } else {
        if (s_last_pwr == PWR_CHARGING || s_last_pwr == PWR_FULL)
            lv_obj_remove_flag(g_bolt, LV_OBJ_FLAG_HIDDEN);
        bolt_breath(s_last_pwr == PWR_CHARGING);
    }
}

static void battery_timer_cb(lv_timer_t *t) {
    int soc; pwr_state_t st;
    if (!power_read(&soc, &st)) return;          // 读失败:保持上次显示
    if (soc < 0)   soc = 0;
    if (soc > 100) soc = 100;
    if (soc != s_last_soc) {
        lv_arc_set_value(g_batt, soc);
        lv_label_set_text_fmt(g_batt_percent,"%d%%",soc);
        s_last_soc = soc;
    }

    uint32_t col;
    switch (st) {
        case PWR_CHARGING: col = COL_CHARGE; break;               // 充电:绿(⚡ 同步呼吸)
        case PWR_FULL:     col = COL_CHARGE; break;               // 充满:绿(⚡ 常亮)
        default:           col = (soc > 20) ? ((cur_app == &app_audio || cur_app == &app_level) ? TOOLS_WHITE : COL_TXT) // 放电:白;低电(≤20%)红
                                 : COL_WARN;
    }
    if (col != s_last_batt_color) {
        lv_obj_set_style_arc_color(g_batt, lv_color_hex(col), LV_PART_INDICATOR);
        lv_obj_set_style_text_color(g_bolt, lv_color_hex(col), 0);
        lv_obj_set_style_text_color(g_batt_percent,lv_color_hex(col),0);
        s_last_batt_color = col;
    }

    bool plugged = (st == PWR_CHARGING || st == PWR_FULL);
    if (plugged && !battery_covered()) lv_obj_remove_flag(g_bolt, LV_OBJ_FLAG_HIDDEN);
    else         lv_obj_add_flag(g_bolt, LV_OBJ_FLAG_HIDDEN);

    if (st != s_last_pwr) {
        bolt_breath(st == PWR_CHARGING && !battery_covered());         // 仅可见且充电时呼吸,充满则常亮
        s_last_pwr = st;
    }

    power_charge_govern();                        // 充电策略:按 die 温度自适应限流(凉快/温中/烫慢)
}

bool launcher_start(void) {
    build_overlay();

    launcher_screen = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(launcher_screen, lv_color_black(), 0);
    lv_obj_remove_flag(launcher_screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(launcher_screen, launcher_gesture_cb, LV_EVENT_GESTURE, NULL);

    g_icon = lv_obj_create(launcher_screen);
    lv_obj_set_size(g_icon, ICON, ICON);
    lv_obj_set_style_radius(g_icon, ICON / 2, 0);
    lv_obj_set_style_border_width(g_icon, 1, 0);
    lv_obj_set_style_border_color(g_icon, lv_color_hex(LAUNCHER_FRAME_COLOR), 0);
    lv_obj_set_style_bg_color(g_icon, lv_color_hex(LAUNCHER_DISC_COLOR), 0);
    lv_obj_set_style_bg_opa(g_icon, LV_OPA_COVER, 0);     // 方案 A 暗盘悬浮底座：留足圆屏呼吸空间，不与外圈电量环抢焦点
    lv_obj_align(g_icon, LV_ALIGN_CENTER, 0, -21);
    lv_obj_remove_flag(g_icon, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(g_icon, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(g_icon, LV_OBJ_FLAG_EVENT_BUBBLE);   // 在图标上滑动也能切换
    lv_obj_add_event_cb(g_icon, icon_pressed,  LV_EVENT_PRESSED,  NULL);
    lv_obj_add_event_cb(g_icon, icon_released, LV_EVENT_RELEASED, NULL);

    g_iconart = companion_launcher_icon_create(g_icon,LAUNCHER_WIFI);
    lv_obj_center(g_iconart);
    lv_obj_remove_flag(g_iconart, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(g_iconart, LV_OBJ_FLAG_EVENT_BUBBLE);

    g_nextart = companion_launcher_icon_create(g_icon,LAUNCHER_WIFI);
    lv_obj_center(g_nextart);
    lv_obj_remove_flag(g_nextart, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(g_nextart, LV_OBJ_FLAG_EVENT_BUBBLE | LV_OBJ_FLAG_HIDDEN);

    g_name = lv_label_create(launcher_screen);
    lv_obj_set_style_text_color(g_name, lv_color_hex(COL_TXT), 0);
    lv_obj_set_style_text_font(g_name, &font_location_24, 0);
    lv_obj_set_width(g_name, LV_SIZE_CONTENT);
    lv_obj_set_style_max_width(g_name, 300, 0);
    lv_obj_set_style_text_align(g_name,LV_TEXT_ALIGN_CENTER,0);
    lv_obj_align(g_name, LV_ALIGN_CENTER, 0, 108);

    lv_obj_t *al = launcher_icon_create(launcher_screen,LAUNCHER_PREV);
    lv_obj_align(al, LV_ALIGN_LEFT_MID, 18, -8);
    lv_obj_add_flag(al, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(al, 24);
    lv_obj_add_event_cb(al, arrow_prev_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *ar = launcher_icon_create(launcher_screen,LAUNCHER_NEXT);
    lv_obj_align(ar, LV_ALIGN_RIGHT_MID, -18, -8);
    lv_obj_add_flag(ar, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(ar, 24);
    lv_obj_add_event_cb(ar, arrow_next_cb, LV_EVENT_CLICKED, NULL);

    // 底部 27 点圆弧位置尺 + 序号(追加在 child 4/5，保留既有子索引 0..3)
    g_arc_nav = lv_obj_create(launcher_screen);
    lv_obj_remove_style_all(g_arc_nav);
    lv_obj_set_pos(g_arc_nav, 0, 368);
    lv_obj_set_size(g_arc_nav, 466, 76);
    lv_obj_remove_flag(g_arc_nav, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(g_arc_nav, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_add_event_cb(g_arc_nav, arc_nav_draw, LV_EVENT_DRAW_MAIN, NULL);

    g_idx_lbl = lv_label_create(launcher_screen);
    lv_obj_set_style_text_font(g_idx_lbl, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(g_idx_lbl, lv_color_hex(0x6e7785), 0);
    lv_obj_set_style_text_align(g_idx_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(g_idx_lbl, LV_ALIGN_CENTER, 0, 154);
    lv_obj_remove_flag(g_idx_lbl, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(g_idx_lbl, LV_OBJ_FLAG_EVENT_BUBBLE);

    // 提高手势触发门槛(默认 50px → 64px),减少滑动误触切换
    for (lv_indev_t *id = lv_indev_get_next(NULL); id; id = lv_indev_get_next(id))
        if (lv_indev_get_type(id) == LV_INDEV_TYPE_POINTER)
            lv_indev_set_gesture_min_distance(id, 64);

    apply_app(0);
    lv_screen_load(launcher_screen);

    esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "touch", &s_boost);   // 触摸加速锁(touch_boost_poll)
    s_app_timer=lv_timer_create(app_tick_timer,20,NULL);
    bool watchdog=xTaskCreate(render_watchdog,"rwdt",2560,NULL,configMAX_PRIORITIES-2,NULL)==pdPASS;

    power_init();
    battery_timer_cb(NULL);                       // 开机立即读一次电量
    s_battery_timer=lv_timer_create(battery_timer_cb,2000,NULL);

    bool lock_ready=lock_init();                   // 锁屏 / 表盘 / 实体键 / 省电
    lock_set(true);                               // 开机/烧录后默认进锁屏(表盘),BOOT 短按解锁
    return s_app_timer && watchdog && s_battery_timer && lock_ready;
}
