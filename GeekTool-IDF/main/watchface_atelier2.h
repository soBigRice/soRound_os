#pragma once
#include "watchface_ui.h"

// 第 2、3 季 12 款旗舰级纯黑 AMOLED 表盘（PSRAM 光晕/渐变预渲染底图 + 20fps 实时动画前景），追加至 IDs 68..79。
void watchface_atelier2_render(lv_layer_t *layer, const lv_area_t *area,
                               const watchface_data_t *data, int kind, bool preview);

// 返回动态局部脏矩形（仅在同秒内亚秒动画刷新时缩小推屏区域；整秒/整分变化时由调用方刷全屏）。
// 返回 false 表示需要全屏刷新（如全周扫秒针/声呐光束）。
bool watchface_atelier2_anim_dirty(int kind, lv_area_t *out);

// 释放 PSRAM 预渲染底图缓存（切表盘/隐藏锁屏/退出选择器时自动调用，防止内存常驻）。
void watchface_atelier2_release(void);
