#pragma once
#include "watchface_ui.h"

// 六款纯黑 AMOLED 表盘（极夜计时 / 红点骨架 / 暗夜航电 / 曜石巨字 / 辉光日蚀 / 钛金偏心）。
// Six pure-black AMOLED watchfaces appended after STUDIO/geometry without altering persisted IDs 0..61.
void watchface_noir_render(lv_layer_t *layer, const lv_area_t *area,
                           const watchface_data_t *data, int kind, bool preview);
