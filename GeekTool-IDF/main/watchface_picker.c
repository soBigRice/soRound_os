#include "watchface_picker.h"
#include "control_ui.h"
#include "settings.h"
#include "watchface.h"
#include "watchface_ui.h"
#include "watchface_atelier2.h"
#include "watchface_studio_draw.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *label;
    const char *range;
    int start;
    int count;
    int theme; // -1 for dedicated NOIR sub-collection, 0..4 for legacy/studio themes
} picker_group_t;

// 6 宫格分组抽屉：将全部 18 款纯黑 AMOLED 表盘 (NOIR 62..79) 置于左上首位一键直达，同时完整保留 0..79 持久化编号。
static const picker_group_t k_groups[] = {
    { "NOIR",   "63-80 · 18", WATCHFACE_NOIR_START,     WATCHFACE_NOIR_COUNT + WATCHFACE_ATELIER2_COUNT, -1 },
    { "STUDIO", "22-62 · 41", WATCHFACE_STUDIO_START,   WATCHFACE_NOIR_START - WATCHFACE_STUDIO_START,    4 },
    { "HAND",   "16-21 · 6",  WATCHFACE_LEGACY_COUNT,   WATCHFACE_HAND_COUNT,      3 },
    { "TYPE",   "01-05 · 5",  0,                        WATCHFACE_KIND_COUNT,      0 },
    { "ORBIT",  "06-10 · 5",  5,                        WATCHFACE_KIND_COUNT,      1 },
    { "SHIFT",  "11-15 · 5",  10,                       WATCHFACE_KIND_COUNT,      2 },
};
#define PICKER_GROUP_COUNT ((int)(sizeof(k_groups) / sizeof(k_groups[0])))

static int16_t s_tick_lut[WATCHFACE_COUNT][4]; // x_out, y_out, x_in_base, y_in_base
static int16_t s_tick_act[WATCHFACE_COUNT][4]; // x_in_active, y_in_active, x_dot, y_dot
static bool s_lut_ready;

static const char *picker_word(const char *zh, const char *en) {
    return settings_lang() ? zh : en;
}

static int picker_group_for(int index) {
    if (index >= WATCHFACE_NOIR_START) return 0;
    if (index >= WATCHFACE_STUDIO_START) return 1;
    if (index >= WATCHFACE_LEGACY_COUNT) return 2;
    if (index >= 10) return 5;
    if (index >= 5) return 4;
    return 3;
}

static bool is_group_boundary(int i) {
    return i == 0 || i == 5 || i == 10 || i == 15 || i == 21 || i == WATCHFACE_NOIR_START || i == WATCHFACE_ATELIER2_START;
}

static void dial_init_lut(void) {
    if (s_lut_ready) return;
    const int n = WATCHFACE_COUNT;
    for (int i = 0; i < n; ++i) {
        // 围绕表缘顺时针扫过 276°（42°..318°），顶部表头区域完全留白。
        float deg = 42.0f + (float)i * 276.0f / (float)(n - 1);
        float rad = (deg - 90.0f) * 0.017453292519943295f;
        float ca = cosf(rad), sa = sinf(rad);
        float r_in = is_group_boundary(i) ? 207.0f : 212.0f;
        s_tick_lut[i][0] = (int16_t)lroundf(233.0f + ca * 218.0f);
        s_tick_lut[i][1] = (int16_t)lroundf(233.0f + sa * 218.0f);
        s_tick_lut[i][2] = (int16_t)lroundf(233.0f + ca * r_in);
        s_tick_lut[i][3] = (int16_t)lroundf(233.0f + sa * r_in);
        s_tick_act[i][0] = (int16_t)lroundf(233.0f + ca * 202.0f);
        s_tick_act[i][1] = (int16_t)lroundf(233.0f + sa * 202.0f);
        s_tick_act[i][2] = (int16_t)lroundf(233.0f + ca * 195.0f);
        s_tick_act[i][3] = (int16_t)lroundf(233.0f + sa * 195.0f);
    }
    s_lut_ready = true;
}

static void invalidate_tick(lv_obj_t *panel, int idx) {
    if (!panel || idx < 0 || idx >= WATCHFACE_COUNT) return;
    dial_init_lut();
    lv_area_t pa; lv_obj_get_coords(panel, &pa);
    int x1 = LV_MIN(s_tick_lut[idx][0], s_tick_act[idx][2]) - 4;
    int x2 = LV_MAX(s_tick_lut[idx][0], s_tick_act[idx][2]) + 4;
    int y1 = LV_MIN(s_tick_lut[idx][1], s_tick_act[idx][3]) - 4;
    int y2 = LV_MAX(s_tick_lut[idx][1], s_tick_act[idx][3]) + 4;
    lv_area_t dirty = { pa.x1 + x1, pa.y1 + y1, pa.x1 + x2, pa.y1 + y2 };
    lv_obj_invalidate_area(panel, &dirty);
}

static void dial_draw_cb(lv_event_t *e) {
    dial_init_lut();
    lv_obj_t *panel = lv_event_get_target_obj(e);
    watchface_picker_t *picker = lv_obj_get_user_data(panel);
    if (!picker || picker->drawer) return;
    lv_area_t pa; lv_obj_get_coords(panel, &pa);
    lv_layer_t *layer = lv_event_get_layer(e);
    const lv_area_t *clip = &layer->_clip_area;
    int sel = watchface_selected();
    lv_draw_line_dsc_t ld; lv_draw_line_dsc_init(&ld);
    ld.base.obj = panel; ld.round_start = 1; ld.round_end = 1;
    for (int i = 0; i < WATCHFACE_COUNT; ++i) {
        bool active = (i == sel);
        int x1 = pa.x1 + s_tick_lut[i][0], y1 = pa.y1 + s_tick_lut[i][1];
        int x2 = pa.x1 + (active ? s_tick_act[i][0] : s_tick_lut[i][2]);
        int y2 = pa.y1 + (active ? s_tick_act[i][1] : s_tick_lut[i][3]);
        int minx = LV_MIN(x1, x2) - 3, maxx = LV_MAX(x1, x2) + 3;
        int miny = LV_MIN(y1, y2) - 3, maxy = LV_MAX(y1, y2) + 3;
        if (maxx < clip->x1 || minx > clip->x2 || maxy < clip->y1 || miny > clip->y2) continue;
        if (active) {
            ld.width = 4; ld.color = lv_color_hex(COL_RED);
        } else if (i >= WATCHFACE_NOIR_START) {
            ld.width = is_group_boundary(i) ? 2 : 1;
            ld.color = lv_color_hex(is_group_boundary(i) ? 0xb53c46 : 0x5c262b);
        } else if (is_group_boundary(i)) {
            ld.width = 2; ld.color = lv_color_hex(0x6d7588);
        } else {
            ld.width = 1; ld.color = lv_color_hex(0x252a36);
        }
        ld.p1.x = x1; ld.p1.y = y1; ld.p2.x = x2; ld.p2.y = y2;
        lv_draw_line(layer, &ld);
    }
    if (sel >= 0 && sel < WATCHFACE_COUNT) {
        int dx = pa.x1 + s_tick_act[sel][2], dy = pa.y1 + s_tick_act[sel][3];
        lv_area_t da = { dx - 2, dy - 2, dx + 2, dy + 2 };
        if (!(da.x2 < clip->x1 || da.x1 > clip->x2 || da.y2 < clip->y1 || da.y1 > clip->y2)) {
            lv_draw_rect_dsc_t rd; lv_draw_rect_dsc_init(&rd);
            rd.base.obj = panel; rd.radius = LV_RADIUS_CIRCLE; rd.bg_opa = LV_OPA_COVER;
            rd.bg_color = lv_color_hex(COL_RED);
            lv_draw_rect(layer, &rd, &da);
        }
    }
}

static void picker_sync(void *arg);
static void picker_queue(watchface_picker_t *picker) {
    lv_async_call_cancel(picker_sync, picker);
    lv_async_call(picker_sync, picker);
}

static void close_fullscreen(watchface_picker_t *picker) {
    if (!picker || !picker->full_overlay) return;
    lv_obj_t *ov = picker->full_overlay;
    picker->full_overlay = NULL;
    picker->full_face = NULL;
    ui_obj_set_hidden(ov, true);
    ui_obj_set_clickable(ov, false);
    // 异步销毁避免在 GESTURE/CLICKED 回调内同步删除当前按压对象导致 LVGL 9 崩溃或输入卡死。
    lv_obj_delete_async(ov);
}

static void close_drawer(watchface_picker_t *picker) {
    if (!picker || !picker->drawer) return;
    lv_obj_t *ov = picker->drawer;
    picker->drawer = NULL;
    ui_obj_set_hidden(ov, true);
    ui_obj_set_clickable(ov, false);
    lv_obj_delete_async(ov);
    if (picker->panel) lv_obj_invalidate(picker->panel);
}

static void step_face(watchface_picker_t *picker, int delta) {
    if (!picker || !picker->panel) return;
    int count = watchface_count();
    int index = (watchface_selected() + delta + count) % count;
    watchface_select(index);
    settings_set_face((uint8_t)index);
    settings_save();
    picker_queue(picker);
}

static void picker_step_cb(lv_event_t *e) {
    watchface_picker_t *picker = lv_event_get_user_data(e);
    if (!picker) return;
    lv_obj_t *target = lv_event_get_target_obj(e);
    step_face(picker, target == picker->prev_btn ? -1 : 1);
}

static void full_click_cb(lv_event_t *e) {
    watchface_picker_t *picker = lv_event_get_user_data(e);
    close_fullscreen(picker);
}

static void full_gesture_cb(lv_event_t *e) {
    watchface_picker_t *picker = lv_event_get_user_data(e);
    lv_indev_t *in = lv_indev_active();
    if (in && lv_indev_get_gesture_dir(in) == LV_DIR_RIGHT) close_fullscreen(picker);
}

static void open_fullscreen(watchface_picker_t *picker) {
    if (!picker || !picker->panel || picker->full_overlay || picker->drawer) return;
    lv_obj_t *ov = control_surface(lv_layer_top(), 0, 0, 466, 466);
    lv_obj_set_style_bg_color(ov, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(ov, LV_OPA_COVER, 0);
    ui_obj_set_clickable(ov, true);
    ui_obj_set_gesture_bubble(ov, false);
    lv_obj_add_event_cb(ov, full_click_cb, LV_EVENT_CLICKED, picker);
    lv_obj_add_event_cb(ov, full_gesture_cb, LV_EVENT_GESTURE, picker);

    lv_obj_t *face = watchface_create_full_preview(ov, watchface_selected());
    lv_obj_set_pos(face, 0, 0);

    lv_obj_t *pill = control_surface(ov, 153, 408, 160, 30);
    lv_obj_set_style_radius(pill, 15, 0);
    lv_obj_set_style_bg_color(pill, lv_color_hex(0x111318), 0);
    lv_obj_set_style_bg_opa(pill, LV_OPA_80, 0);
    lv_obj_set_style_border_width(pill, 1, 0);
    lv_obj_set_style_border_color(pill, lv_color_hex(0x2d3340), 0);
    ui_obj_set_clickable(pill, false);
    lv_obj_t *hint = control_label(pill, picker_word("点按关闭", "Tap to close"), control_small_font(), 0, 0, 148, 0xd1d5db);
    lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(hint);

    picker->full_overlay = ov;
    picker->full_face = face;
}

static void stage_pressed_cb(lv_event_t *e) {
    watchface_picker_t *picker = lv_event_get_user_data(e);
    if (!picker) return;
    picker->swiped = false;
    lv_indev_t *in = lv_indev_active();
    if (in) lv_indev_get_point(in, &picker->press_pt);
}

static void stage_gesture_cb(lv_event_t *e) {
    watchface_picker_t *picker = lv_event_get_user_data(e);
    lv_indev_t *in = lv_indev_active();
    if (!picker || !in) return;
    lv_dir_t dir = lv_indev_get_gesture_dir(in);
    if (dir != LV_DIR_NONE) picker->swiped = true;
    if (dir == LV_DIR_LEFT) step_face(picker, 1);
    else if (dir == LV_DIR_RIGHT) step_face(picker, -1);
}

static void stage_click_cb(lv_event_t *e) {
    watchface_picker_t *picker = lv_event_get_user_data(e);
    if (!picker) return;
    if (picker->swiped) { picker->swiped = false; return; }
    lv_indev_t *in = lv_indev_active();
    if (in) {
        lv_point_t pt; lv_indev_get_point(in, &pt);
        if (abs((int)pt.x - (int)picker->press_pt.x) > 16 || abs((int)pt.y - (int)picker->press_pt.y) > 16) return;
    }
    open_fullscreen(picker);
}

static void drawer_pick_cb(lv_event_t *e) {
    lv_obj_t *btn = lv_event_get_target_obj(e);
    watchface_picker_t *picker = lv_event_get_user_data(e);
    if (!picker || !picker->panel) return;
    int g = (int)(intptr_t)lv_obj_get_user_data(btn);
    if (g < 0 || g >= PICKER_GROUP_COUNT) return;
    int cur = watchface_selected();
    int target;
    if (k_groups[g].theme >= 0 && k_groups[g].theme < 4) {
        target = watchface_index_in_theme(k_groups[g].theme, cur);
    } else if (k_groups[g].theme == 4) {
        target = (cur >= WATCHFACE_STUDIO_START && cur < WATCHFACE_NOIR_START) ? cur : WATCHFACE_STUDIO_START;
    } else {
        target = (cur >= WATCHFACE_NOIR_START) ? cur : WATCHFACE_NOIR_START;
    }
    watchface_select(target);
    settings_set_face((uint8_t)target);
    settings_save();
    close_drawer(picker);
    picker_queue(picker);
}

static void drawer_close_cb(lv_event_t *e) {
    watchface_picker_t *picker = lv_event_get_user_data(e);
    close_drawer(picker);
}

static void drawer_gesture_cb(lv_event_t *e) {
    watchface_picker_t *picker = lv_event_get_user_data(e);
    lv_indev_t *in = lv_indev_active();
    if (in && lv_indev_get_gesture_dir(in) == LV_DIR_RIGHT) close_drawer(picker);
}

static void stage_bezel_draw_cb(lv_event_t *e) {
    lv_obj_t *stage = lv_event_get_target_obj(e);
    lv_area_t a; lv_obj_get_coords(stage, &a);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_draw_arc_dsc_t arc; lv_draw_arc_dsc_init(&arc);
    arc.base.obj = stage;
    arc.center = (lv_point_t){ (a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2 };
    arc.radius = 120;
    arc.width = 2;
    arc.start_angle = 0;
    arc.end_angle = 360;
    arc.color = lv_color_hex(lv_obj_has_state(stage, LV_STATE_PRESSED) ? COL_RED : 0x2f3644);
    lv_draw_arc(layer, &arc);
}

static void open_drawer_cb(lv_event_t *e) {
    watchface_picker_t *picker = lv_event_get_user_data(e);
    if (!picker || !picker->panel || picker->drawer) return;
    lv_obj_t *ov = control_surface(picker->panel, 0, 0, 466, 466);
    lv_obj_set_style_bg_color(ov, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(ov, LV_OPA_COVER, 0);
    ui_obj_set_clickable(ov, true);
    ui_obj_set_gesture_bubble(ov, false);
    lv_obj_add_event_cb(ov, drawer_gesture_cb, LV_EVENT_GESTURE, picker);

    // 复用顶层表头（表盘 / Watchfaces 与 < 返回键），避免重叠双标题。
    int active_g = picker_group_for(watchface_selected());
    for (int i = 0; i < PICKER_GROUP_COUNT; ++i) {
        int col = i & 1, row = i / 2;
        int x = 79 + col * 159;
        int y = 108 + row * 74;
        bool active = (i == active_g);
        lv_obj_t *card = control_button(ov, x, y, 149, 64, drawer_pick_cb, picker);
        lv_obj_set_user_data(card, (void *)(intptr_t)i);
        lv_obj_set_style_radius(card, 18, 0);
        lv_obj_set_style_bg_color(card, lv_color_hex(active ? 0x241014 : 0x13161e), 0);
        lv_obj_set_style_bg_color(card, lv_color_hex(0x281820), LV_STATE_PRESSED);
        lv_obj_set_style_border_width(card, 1, 0);
        lv_obj_set_style_border_color(card, lv_color_hex(active ? COL_RED : 0x242a36), 0);

        lv_obj_t *title = control_label(card, k_groups[i].label, control_small_font(), 14, 10, 121, active ? 0xff5a67 : CONTROL_WHITE);
        lv_obj_set_style_text_letter_space(title, 1, 0);
        control_label(card, k_groups[i].range, control_small_font(), 14, 34, 121, active ? 0xd8a8ae : 0x767f91);
    }

    lv_obj_t *close_btn = control_button(ov, 168, 348, 130, 44, drawer_close_cb, picker);
    lv_obj_set_style_radius(close_btn, 22, 0);
    lv_obj_set_style_bg_color(close_btn, lv_color_hex(0x14171f), 0);
    lv_obj_set_style_bg_color(close_btn, lv_color_hex(0x232836), LV_STATE_PRESSED);
    lv_obj_set_style_border_width(close_btn, 1, 0);
    lv_obj_set_style_border_color(close_btn, lv_color_hex(0x2a303c), 0);
    control_button_text(close_btn, picker_word("关闭", "Close"));
    lv_obj_t *cl = lv_obj_get_child(close_btn, 0);
    lv_obj_set_style_text_font(cl, control_small_font(), 0);
    lv_obj_set_style_text_color(cl, lv_color_hex(0xc8d0dc), 0);
    lv_obj_set_height(cl, control_small_font()->line_height);
    lv_obj_center(cl);

    picker->drawer = ov;
}

static void picker_sync(void *arg) {
    watchface_picker_t *picker = arg;
    if (!picker->panel || !picker->stage) return;
    int selected = watchface_selected();
    int prev = picker->last_selected;
    picker->last_selected = selected;

    if (picker->preview) {
        lv_obj_delete(picker->preview);
        picker->preview = NULL;
    }
    picker->preview = watchface_create_preview(picker->stage, selected);
    lv_obj_set_pos(picker->preview, 5, 5);
    ui_obj_set_clickable(picker->preview, false);
    ui_obj_set_event_bubble(picker->preview, true);

    if (picker->caption) lv_label_set_text(picker->caption, watchface_kind_name(selected));
    if (picker->counter) {
        char buf[24];
        snprintf(buf, sizeof buf, "%02d / %d", selected + 1, watchface_count());
        lv_label_set_text(picker->counter, buf);
    }
    int g = picker_group_for(selected);
    if (picker->group_lbl) {
        char gtxt[24];
        snprintf(gtxt, sizeof gtxt, "%s · %d", k_groups[g].label, k_groups[g].count);
        lv_label_set_text(picker->group_lbl, gtxt);
    }
    if (prev != selected) {
        invalidate_tick(picker->panel, prev);
        invalidate_tick(picker->panel, selected);
    }
}

static void picker_build(watchface_picker_t *picker) {
    lv_obj_t *panel = picker->panel;
    if (!panel) return;
    picker->stage = picker->preview = picker->caption = picker->counter = NULL;
    picker->prev_btn = picker->next_btn = picker->group_btn = picker->group_lbl = NULL;
    picker->drawer = picker->full_overlay = picker->full_face = NULL;
    picker->last_selected = -1;
    picker->swiped = false;
    lv_obj_clean(panel);
    lv_obj_add_event_cb(panel, dial_draw_cb, LV_EVENT_DRAW_MAIN, NULL);

    // 1. 中央 243px 钛金细表圈展示台：DRAW_POST 绘完整 360° 细环避免被预览四角遮断；支持左右划动切换、单击全屏试戴。
    lv_obj_t *stage = control_surface(panel, 112, 88, 243, 243);
    lv_obj_set_style_radius(stage, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(stage, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(stage, LV_OPA_COVER, 0);
    ui_obj_set_clickable(stage, true);
    ui_obj_set_gesture_bubble(stage, false);
    lv_obj_add_event_cb(stage, stage_pressed_cb, LV_EVENT_PRESSED, picker);
    lv_obj_add_event_cb(stage, stage_gesture_cb, LV_EVENT_GESTURE, picker);
    lv_obj_add_event_cb(stage, stage_click_cb, LV_EVENT_CLICKED, picker);
    lv_obj_add_event_cb(stage, stage_bezel_draw_cb, LV_EVENT_DRAW_POST, NULL);
    picker->stage = stage;

    // 2. 表盘名 + 瑞士珊瑚红序号
    lv_obj_t *meta = control_surface(panel, 76, 335, 314, 24);
    ui_obj_set_clickable(meta, false);
    lv_obj_set_flex_flow(meta, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(meta, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(meta, 10, 0);

    picker->caption = lv_label_create(meta);
    lv_obj_set_style_text_font(picker->caption, control_small_font(), 0);
    lv_obj_set_style_text_color(picker->caption, lv_color_hex(CONTROL_WHITE), 0);
    lv_label_set_text(picker->caption, "");
    lv_label_set_long_mode(picker->caption, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_max_width(picker->caption, 210, 0);
    lv_obj_set_height(picker->caption, control_small_font()->line_height);
    ui_obj_set_clickable(picker->caption, false);

    picker->counter = lv_label_create(meta);
    lv_obj_set_style_text_font(picker->counter, control_small_font(), 0);
    lv_obj_set_style_text_color(picker->counter, lv_color_hex(0xff5a67), 0);
    lv_label_set_text(picker->counter, "");
    lv_obj_set_height(picker->counter, control_small_font()->line_height);
    ui_obj_set_clickable(picker->counter, false);

    // 3. 底部大触控三分控条 [ < | 分组 ▾ | > ]（彻底告别底部 5 个小方块误触）
    lv_obj_t *rail = control_surface(panel, 103, 365, 260, 46);
    lv_obj_set_style_radius(rail, 23, 0);
    lv_obj_set_style_bg_color(rail, lv_color_hex(0x111318), 0);
    lv_obj_set_style_bg_opa(rail, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(rail, 1, 0);
    lv_obj_set_style_border_color(rail, lv_color_hex(0x282e3b), 0);
    lv_obj_set_style_pad_all(rail, 2, 0);
    lv_obj_set_style_pad_column(rail, 4, 0);
    lv_obj_set_flex_flow(rail, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(rail, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    picker->prev_btn = control_button(rail, 0, 0, 58, 40, picker_step_cb, picker);
    lv_obj_set_style_radius(picker->prev_btn, 20, 0);
    lv_obj_set_style_bg_opa(picker->prev_btn, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_opa(picker->prev_btn, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(picker->prev_btn, lv_color_hex(0x1d222d), LV_STATE_PRESSED);
    lv_obj_t *pl = control_label(picker->prev_btn, LV_SYMBOL_LEFT, &lv_font_montserrat_20, 0, 0, 24, 0xd1d5db);
    lv_obj_set_style_text_align(pl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(pl);

    picker->group_btn = control_button(rail, 0, 0, 130, 40, open_drawer_cb, picker);
    lv_obj_set_style_radius(picker->group_btn, 20, 0);
    lv_obj_set_style_bg_color(picker->group_btn, lv_color_hex(COL_RED), 0);
    lv_obj_set_style_bg_color(picker->group_btn, lv_color_hex(0xe5394c), LV_STATE_PRESSED);
    control_button_text(picker->group_btn, "NOIR");
    picker->group_lbl = lv_obj_get_child(picker->group_btn, 0);
    lv_obj_set_style_text_font(picker->group_lbl, control_small_font(), 0);
    lv_obj_set_style_text_color(picker->group_lbl, lv_color_hex(COL_TXT), 0);
    lv_obj_set_height(picker->group_lbl, control_small_font()->line_height);
    lv_obj_center(picker->group_lbl);

    picker->next_btn = control_button(rail, 0, 0, 58, 40, picker_step_cb, picker);
    lv_obj_set_style_radius(picker->next_btn, 20, 0);
    lv_obj_set_style_bg_opa(picker->next_btn, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_opa(picker->next_btn, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(picker->next_btn, lv_color_hex(0x1d222d), LV_STATE_PRESSED);
    lv_obj_t *nl = control_label(picker->next_btn, LV_SYMBOL_RIGHT, &lv_font_montserrat_20, 0, 0, 24, 0xd1d5db);
    lv_obj_set_style_text_align(nl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(nl);

    picker_sync(picker);
}

static void picker_deleted(lv_event_t *event) {
    watchface_picker_t *picker = lv_event_get_user_data(event);
    if (picker->panel != lv_event_get_target_obj(event)) return;
    lv_async_call_cancel(picker_sync, picker);
    close_fullscreen(picker);
    memset(picker, 0, sizeof *picker);
}

bool watchface_picker_back(watchface_picker_t *picker) {
    if (!picker) return false;
    if (picker->full_overlay) { close_fullscreen(picker); return true; }
    if (picker->drawer) { close_drawer(picker); return true; }
    return false;
}

void watchface_picker_unmount(watchface_picker_t *picker) {
    wfs_geometry_release();
    watchface_atelier2_release();
    lv_async_call_cancel(picker_sync, picker);
    close_fullscreen(picker);
    close_drawer(picker);
    if (picker->panel) {
        lv_obj_remove_event_cb_with_user_data(picker->panel, picker_deleted, picker);
        lv_obj_remove_event_cb(picker->panel, dial_draw_cb);
        lv_obj_set_user_data(picker->panel, NULL);
    }
    memset(picker, 0, sizeof *picker);
}

void watchface_picker_mount(watchface_picker_t *picker, lv_obj_t *panel) {
    watchface_picker_unmount(picker);
    picker->panel = panel;
    lv_obj_set_user_data(panel, picker);
    lv_obj_add_event_cb(panel, picker_deleted, LV_EVENT_DELETE, picker);
    picker_build(picker);
}

void watchface_picker_refresh(watchface_picker_t *picker) {
    if (picker->full_face) watchface_refresh_preview(picker->full_face);
    else if (picker->preview) watchface_refresh_preview(picker->preview);
}
