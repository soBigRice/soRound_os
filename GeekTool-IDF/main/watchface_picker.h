#pragma once
#include "lvgl.h"
#include "watchface_ui.h"

typedef struct {
    lv_obj_t *panel;
    lv_obj_t *stage;
    lv_obj_t *preview;
    lv_obj_t *caption;
    lv_obj_t *counter;
    lv_obj_t *prev_btn;
    lv_obj_t *next_btn;
    lv_obj_t *group_btn;
    lv_obj_t *group_lbl;
    lv_obj_t *drawer;
    lv_obj_t *full_overlay;
    lv_obj_t *full_face;
    int last_selected;
    lv_point_t press_pt;
    bool swiped;
} watchface_picker_t;

// 状态须零初始化；调用者拥有专用panel。
// Zero-initialize the state; the caller owns a dedicated panel.
void watchface_picker_mount(watchface_picker_t *picker, lv_obj_t *panel);
void watchface_picker_refresh(watchface_picker_t *picker);
// 若全屏试戴或分组抽屉已打开则消费返回键；否则交还上层退出。
bool watchface_picker_back(watchface_picker_t *picker);
// 删除panel或退出App前取消待执行重建并清理顶层试戴/抽屉；不销毁调用者的panel。
void watchface_picker_unmount(watchface_picker_t *picker);
