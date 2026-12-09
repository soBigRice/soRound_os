#pragma once
#include "lvgl.h"
#include <stdbool.h>
#include <stdint.h>

// PSRAM 亚像素抗锯齿 / 真实径向光晕 / 3D 渐变圆角 / 贝塞尔灯丝像素渲染引擎。
// 支持原生 RGB565 与 RGB565_SWAPPED，直接产出可被 lv_draw_image 零转换高速拷贝的底图。
typedef struct {
    uint16_t *pixels;
    int size;       // 466 (主屏/全屏试戴) 或 233 (选择器预览)
    float scale;    // size / 466.0f
    bool swapped;   // true -> LV_COLOR_FORMAT_RGB565_SWAPPED
} wfp_canvas_t;

void wfp_clear(wfp_canvas_t *c);
void wfp_blend_px(wfp_canvas_t *c, int x, int y, uint8_t r, uint8_t g, uint8_t b, uint8_t a);
void wfp_add_px(wfp_canvas_t *c, int x, int y, uint8_t r, uint8_t g, uint8_t b, uint8_t a);

// 径向柔光光晕（加色混合，在纯黑 AMOLED 上呈现真实自发光辉）
void wfp_glow(wfp_canvas_t *c, float cx, float cy, float r_in, float r_out, uint32_t rgb, float peak_opa);
// 抗锯齿实心圆 / 空心环 / 圆弧
void wfp_disc(wfp_canvas_t *c, float cx, float cy, float r, uint32_t rgb, float opa);
void wfp_ring(wfp_canvas_t *c, float cx, float cy, float r, float w, uint32_t rgb, float opa);
void wfp_arc(wfp_canvas_t *c, float cx, float cy, float r, float start_deg, float end_deg,
             float w, uint32_t rgb, float opa, bool rounded);
// 抗锯齿胶囊线段（支持加色光晕描边）
void wfp_seg(wfp_canvas_t *c, float x1, float y1, float x2, float y2, float w,
             uint32_t rgb, float opa, bool additive);
// 抗锯齿多边形（指针、三角时标等）
void wfp_poly(wfp_canvas_t *c, const float *xy, int count, uint32_t rgb, float opa);
// SDF 抗锯齿 3D 纵向渐变圆角卡片（含精准圆角细边与顶部玻璃高光）
void wfp_rrect(wfp_canvas_t *c, float x, float y, float w, float h, float rad,
               uint32_t top_rgb, uint32_t bot_rgb, uint32_t border_rgb, float border_opa,
               float sheen_opa);
// 三次贝塞尔平滑曲线（辉光管弯曲灯丝：柔和外晕 + 炽热灯丝 + 白炽内芯）
void wfp_bezier_glow(wfp_canvas_t *c, float x0, float y0, float x1, float y1,
                     float x2, float y2, float x3, float y3, int steps,
                     float w_glow, uint32_t c_glow, float opa_glow,
                     float w_mid, uint32_t c_mid, float w_core, uint32_t c_core);
// 3D 逐像素抗锯齿天文月相球（含平滑明暗交界线与月海暗纹）
void wfp_moon_sphere(wfp_canvas_t *c, float cx, float cy, float r, float age_days, bool dim);
// 逐像素抗锯齿落日合成波（含大气辉光、连续渐层与锐利纯黑扫描切槽）
void wfp_outrun_sun(wfp_canvas_t *c, float cx, float cy, float r, float hor_y, bool dim);
