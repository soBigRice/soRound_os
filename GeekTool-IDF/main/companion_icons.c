#include "companion_icons.h"
#include "companion_icons.inc"

// 新股票图标用原生线段绘制，保留旧四张图的字节和索引。/ Draw the appended icon without rewriting existing artwork.
static void stocks_icon(lv_event_t *e) {
    lv_obj_t *obj=lv_event_get_target_obj(e);lv_area_t a;lv_obj_get_coords(obj,&a);
    const lv_point_t points[]={{22,110},{54,78},{82,98},{122,42}};
    lv_draw_line_dsc_t d;lv_draw_line_dsc_init(&d);
    d.opa=lv_obj_get_style_opa_recursive(obj,LV_PART_MAIN);
    d.width=16;d.color=lv_color_hex(0xf5f5f2);d.round_start=d.round_end=true;
    for(unsigned i=1;i<sizeof points/sizeof points[0];++i){
        d.p1=(lv_point_precise_t){a.x1+points[i-1].x,a.y1+points[i-1].y};
        d.p2=(lv_point_precise_t){a.x1+points[i].x,a.y1+points[i].y};lv_draw_line(lv_event_get_layer(e),&d);
    }
    d.color=lv_color_hex(0xd1283a);d.p1=(lv_point_precise_t){a.x1+92,a.y1+42};d.p2=(lv_point_precise_t){a.x1+122,a.y1+42};lv_draw_line(lv_event_get_layer(e),&d);
    d.p1=(lv_point_precise_t){a.x1+122,a.y1+42};d.p2=(lv_point_precise_t){a.x1+122,a.y1+72};lv_draw_line(lv_event_get_layer(e),&d);
}

// 小咪静态入口与 App 共用白团黑眼睛的识别特征。
// The launcher keeps Mimi's white orb and slanted black eyes recognizable.
static void mimi_icon(lv_event_t *e) {
    lv_obj_t *obj = lv_event_get_target_obj(e);
    lv_area_t a; lv_obj_get_coords(obj, &a);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_opa_t opa = lv_obj_get_style_opa_recursive(obj, LV_PART_MAIN);
    lv_draw_rect_dsc_t circle; lv_draw_rect_dsc_init(&circle);
    circle.bg_color = lv_color_hex(0xf5f5f2); circle.bg_opa = opa;
    circle.radius = LV_RADIUS_CIRCLE;
    lv_area_t bounds = {a.x1+12, a.y1+12, a.x1+135, a.y1+135};
    lv_draw_rect(layer, &circle, &bounds);
    lv_draw_line_dsc_t eye; lv_draw_line_dsc_init(&eye);
    eye.opa = opa;
    eye.color = lv_color_black(); eye.width = 12; eye.round_start = eye.round_end = true;
    eye.p1 = (lv_point_precise_t){a.x1+81,a.y1+42}; eye.p2 = (lv_point_precise_t){a.x1+87,a.y1+56};
    lv_draw_line(layer, &eye);
    eye.width = 10;
    eye.p1 = (lv_point_precise_t){a.x1+107,a.y1+37}; eye.p2 = (lv_point_precise_t){a.x1+112,a.y1+51};
    lv_draw_line(layer, &eye);
}

static void vehicle_icon(lv_event_t *e) {
    lv_obj_t *obj = lv_event_get_target_obj(e);
    lv_area_t bounds;
    lv_obj_get_coords(obj, &bounds);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_opa_t opa = lv_obj_get_style_opa_recursive(obj, LV_PART_MAIN);
    const int x = bounds.x1 + 74, y = bounds.y1 + 80;
    lv_draw_arc_dsc_t rim;
    lv_draw_arc_dsc_init(&rim);
    rim.center = (lv_point_t){x, y};
    rim.radius = 58;
    rim.width = 13;
    rim.start_angle = 140;
    rim.end_angle = 40;
    rim.rounded = true;
    rim.opa = opa;
    rim.color = lv_color_hex(0xf5f5f2);
    lv_draw_arc(layer, &rim);
    lv_draw_line_dsc_t needle;
    lv_draw_line_dsc_init(&needle);
    needle.p1 = (lv_point_precise_t){x, y};
    needle.p2 = (lv_point_precise_t){x + 28, y - 30};
    needle.width = 10;
    needle.round_start = needle.round_end = true;
    needle.opa = opa;
    needle.color = lv_color_hex(0xd1283a);
    lv_draw_line(layer, &needle);
    needle.p1 = (lv_point_precise_t){x - 17, y + 26};
    needle.p2 = (lv_point_precise_t){x + 17, y + 26};
    needle.width = 8;
    needle.color = rim.color;
    lv_draw_line(layer, &needle);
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
