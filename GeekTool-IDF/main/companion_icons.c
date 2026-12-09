#include "companion_icons.h"
#include "companion_icons.inc"

// 末尾 3 项入口图标统一为与 24 套实心轮廓一致的光学面积与单红点克制语汇。
// Unify the appended icons with the solid silhouette weight and single red focal accent.
static void stocks_icon(lv_event_t *e) {
    lv_obj_t *obj=lv_event_get_target_obj(e);lv_area_t a;lv_obj_get_coords(obj,&a);
    lv_layer_t *layer=lv_event_get_layer(e);
    lv_opa_t opa=lv_obj_get_style_opa_recursive(obj,LV_PART_MAIN);
    lv_draw_rect_dsc_t bar;lv_draw_rect_dsc_init(&bar);
    bar.base.obj=obj;bar.bg_color=lv_color_hex(0xf5f5f2);bar.radius=7;
    const struct { int x, y, h; lv_opa_t tone; } bars[3] = {
        { 32, 78, 38, 150 }, { 64, 58, 58, 210 }, { 96, 36, 80, LV_OPA_COVER }
    };
    for (int i = 0; i < 3; ++i) {
        bar.bg_opa = (lv_opa_t)((uint32_t)opa * bars[i].tone / 255u);
        lv_area_t r = { a.x1 + bars[i].x, a.y1 + bars[i].y, a.x1 + bars[i].x + 20 - 1, a.y1 + bars[i].y + bars[i].h - 1 };
        lv_draw_rect(layer, &bar, &r);
    }
    bar.bg_color = lv_color_hex(0xd1283a); bar.bg_opa = opa; bar.radius = LV_RADIUS_CIRCLE;
    lv_area_t dot = { a.x1 + 98, a.y1 + 16, a.x1 + 114 - 1, a.y1 + 32 - 1 };
    lv_draw_rect(layer, &bar, &dot);
}

// 小咪静态入口：光学尺寸收敛至直径 96px，保留白团、斜眼与微红点缀。
// Mimi launcher icon: optically balanced 96px orb keeping slanted eyes and subtle red accent.
static void mimi_icon(lv_event_t *e) {
    lv_obj_t *obj = lv_event_get_target_obj(e);
    lv_area_t a; lv_obj_get_coords(obj, &a);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_opa_t opa = lv_obj_get_style_opa_recursive(obj, LV_PART_MAIN);
    lv_draw_rect_dsc_t circle; lv_draw_rect_dsc_init(&circle);
    circle.base.obj = obj;
    circle.bg_color = lv_color_hex(0xf5f5f2); circle.bg_opa = opa;
    circle.radius = LV_RADIUS_CIRCLE;
    lv_area_t bounds = {a.x1 + 26, a.y1 + 28, a.x1 + 122 - 1, a.y1 + 124 - 1};
    lv_draw_rect(layer, &circle, &bounds);
    lv_draw_line_dsc_t eye; lv_draw_line_dsc_init(&eye);
    eye.base.obj = obj; eye.opa = opa;
    eye.color = lv_color_black(); eye.width = 10; eye.round_start = eye.round_end = true;
    eye.p1 = (lv_point_precise_t){a.x1 + 80, a.y1 + 52}; eye.p2 = (lv_point_precise_t){a.x1 + 85, a.y1 + 65};
    lv_draw_line(layer, &eye);
    eye.width = 9;
    eye.p1 = (lv_point_precise_t){a.x1 + 101, a.y1 + 48}; eye.p2 = (lv_point_precise_t){a.x1 + 105, a.y1 + 60};
    lv_draw_line(layer, &eye);
    circle.bg_color = lv_color_hex(0xd1283a);
    lv_area_t cheek = {a.x1 + 68, a.y1 + 75, a.x1 + 78 - 1, a.y1 + 85 - 1};
    lv_draw_rect(layer, &circle, &cheek);
}

// 车机仪表：加厚实心表弧 + 红指针 + 中心轴帽 + 里程横条，贴合实心家族重量。
static void vehicle_icon(lv_event_t *e) {
    lv_obj_t *obj = lv_event_get_target_obj(e);
    lv_area_t bounds;
    lv_obj_get_coords(obj, &bounds);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_opa_t opa = lv_obj_get_style_opa_recursive(obj, LV_PART_MAIN);
    const int x = bounds.x1 + 74, y = bounds.y1 + 80;
    lv_draw_arc_dsc_t rim;
    lv_draw_arc_dsc_init(&rim);
    rim.base.obj = obj;
    rim.center = (lv_point_t){x, y};
    rim.radius = 52;
    rim.width = 17;
    rim.start_angle = 140;
    rim.end_angle = 40;
    rim.rounded = true;
    rim.opa = opa;
    rim.color = lv_color_hex(0xf5f5f2);
    lv_draw_arc(layer, &rim);
    lv_draw_line_dsc_t needle;
    lv_draw_line_dsc_init(&needle);
    needle.base.obj = obj;
    needle.p1 = (lv_point_precise_t){x, y};
    needle.p2 = (lv_point_precise_t){x + 25, y - 27};
    needle.width = 10;
    needle.round_start = needle.round_end = true;
    needle.opa = opa;
    needle.color = lv_color_hex(0xd1283a);
    lv_draw_line(layer, &needle);
    lv_draw_rect_dsc_t hub;
    lv_draw_rect_dsc_init(&hub);
    hub.base.obj = obj;
    hub.radius = LV_RADIUS_CIRCLE;
    hub.bg_color = lv_color_hex(0xf5f5f2);
    hub.bg_opa = opa;
    lv_area_t hc = {x - 10, y - 10, x + 10 - 1, y + 10 - 1};
    lv_draw_rect(layer, &hub, &hc);
    hub.bg_opa = (lv_opa_t)((uint32_t)opa * 180u / 255u);
    lv_area_t odo = {x - 18, y + 22, x + 18 - 1, y + 30 - 1};
    lv_draw_rect(layer, &hub, &odo);
}

bool companion_launcher_icon_needs_layer(int index) {
    if (index < 0 || index >= LAUNCHER_ICON_COUNT + COMPANION_ICON_COUNT) return false;
    if (index < LAUNCHER_ICON_COUNT) return launcher_icon_needs_layer((launcher_icon_t)index);
    return index >= LAUNCHER_ICON_COUNT + 4;
}

void companion_launcher_icon_set(lv_obj_t *icon, int index) {
    if (!icon || index < 0 || index >= LAUNCHER_ICON_COUNT + COMPANION_ICON_COUNT) return;
    lv_obj_t *original=lv_obj_get_child(icon,0), *image=lv_obj_get_child(icon,1);
    lv_obj_t *stock=lv_obj_get_child(icon,2), *mimi=lv_obj_get_child(icon,3);
    lv_obj_t *vehicle=lv_obj_get_child(icon,4);
    bool is_stock=index==LAUNCHER_ICON_COUNT+4;
    bool is_mimi=index==LAUNCHER_ICON_COUNT+5;
    bool is_vehicle=index==LAUNCHER_ICON_COUNT+6;
    bool added=index>=LAUNCHER_ICON_COUNT;
    ui_obj_set_hidden(original,added); ui_obj_set_hidden(image,!added||is_stock||is_mimi||is_vehicle);ui_obj_set_hidden(stock,!is_stock);
    ui_obj_set_hidden(mimi,!is_mimi);
    ui_obj_set_hidden(vehicle,!is_vehicle);
    if (!added) launcher_icon_set(original,(launcher_icon_t)index);
    else if(!is_stock && !is_mimi && !is_vehicle) {
        // 新入口只在末尾追加，保留已发布的应用索引和图标身份。
        // Append new entries so shipped app indices retain their icon identity.
        const lv_image_dsc_t *const sources[]={&companion_sprout,&companion_disc_3,&companion_mic,&companion_watchfaces};
        _Static_assert(sizeof sources/sizeof sources[0]+3==COMPANION_ICON_COUNT,"Keep appended icon sources in sync");
        lv_image_set_src(image,sources[index-LAUNCHER_ICON_COUNT]);
    }
}
lv_obj_t *companion_launcher_icon_create(lv_obj_t *parent, int index) {
    lv_obj_t *container=lv_obj_create(parent); lv_obj_remove_style_all(container);
    lv_obj_set_size(container,LAUNCHER_ICON_SIZE,LAUNCHER_ICON_SIZE);
    ui_obj_set_scrollable(container,false); ui_obj_set_clickable(container,false); ui_obj_set_event_bubble(container,true);
    lv_obj_t *original=launcher_icon_create(container,LAUNCHER_WIFI); lv_obj_center(original);
    lv_obj_t *image=lv_image_create(container); lv_obj_center(image);
    lv_obj_t *stock=lv_obj_create(container);lv_obj_remove_style_all(stock);lv_obj_set_size(stock,LAUNCHER_ICON_SIZE,LAUNCHER_ICON_SIZE);
    ui_obj_set_scrollable(stock,false);ui_obj_set_clickable(stock,false);ui_obj_set_event_bubble(stock,true);
    lv_obj_add_event_cb(stock,stocks_icon,LV_EVENT_DRAW_MAIN,NULL);
    lv_obj_t *mimi=lv_obj_create(container); lv_obj_remove_style_all(mimi);
    lv_obj_set_size(mimi,LAUNCHER_ICON_SIZE,LAUNCHER_ICON_SIZE);
    ui_obj_set_scrollable(mimi,false);ui_obj_set_clickable(mimi,false);ui_obj_set_event_bubble(mimi,true);
    lv_obj_add_event_cb(mimi,mimi_icon,LV_EVENT_DRAW_MAIN,NULL);
    lv_obj_t *vehicle=lv_obj_create(container); lv_obj_remove_style_all(vehicle);
    lv_obj_set_size(vehicle,LAUNCHER_ICON_SIZE,LAUNCHER_ICON_SIZE);
    ui_obj_set_scrollable(vehicle,false);ui_obj_set_clickable(vehicle,false);ui_obj_set_event_bubble(vehicle,true);
    lv_obj_add_event_cb(vehicle,vehicle_icon,LV_EVENT_DRAW_MAIN,NULL);
    lv_obj_set_style_image_recolor(image,lv_color_hex(0xf5f5f2),0);
    lv_obj_set_style_image_recolor_opa(image,LV_OPA_COVER,0);
    companion_launcher_icon_set(container,index); return container;
}
