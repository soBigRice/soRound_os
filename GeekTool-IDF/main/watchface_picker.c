#include "watchface_picker.h"
#include "control_ui.h"
#include "settings.h"
#include "watchface.h"
#include "watchface_ui.h"
#include "watchface_studio_draw.h"
#include <stdio.h>
#include <string.h>

static void picker_sync(void *arg);
static watchface_picker_t *picker_from_event(lv_event_t *event) {
    lv_obj_t *panel=lv_obj_get_parent(lv_event_get_target_obj(event));
    watchface_picker_t *picker=lv_obj_get_user_data(panel);
    return picker && picker->panel==panel?picker:NULL;
}
static void picker_queue(watchface_picker_t *picker) {
    // 按钮回调结束后再刷新预览与高亮，复用静态按钮控件避免每次点按销毁重建全部子对象。
    // Refresh preview and theme highlight after the callback, reusing static buttons instead of rebuilding everything.
    lv_async_call_cancel(picker_sync,picker);lv_async_call(picker_sync,picker);
}
static void picker_face(lv_event_t *event) {
    watchface_picker_t *picker=picker_from_event(event);if(!picker)return;
    int count=watchface_count();
    int index=(watchface_selected()+(int)(intptr_t)lv_event_get_user_data(event)+count)%count;
    watchface_select(index);settings_set_face((uint8_t)index);settings_save();picker_queue(picker);
}
static void picker_theme(lv_event_t *event) {
    watchface_picker_t *picker=picker_from_event(event);if(!picker)return;
    int theme=(int)(intptr_t)lv_event_get_user_data(event);
    int index=watchface_index_in_theme(theme,watchface_selected());
    watchface_select(index);settings_set_face((uint8_t)index);settings_save();picker_queue(picker);
}
static void picker_sync(void *arg) {
    watchface_picker_t *picker=arg;if(!picker->panel)return;
    lv_obj_t *panel=picker->panel;
    int selected=watchface_selected();
    if(picker->preview){lv_obj_delete(picker->preview);picker->preview=NULL;}
    picker->preview=watchface_create_preview(panel,selected);
    lv_obj_set_pos(picker->preview,116,116);
    lv_obj_move_to_index(picker->preview,0);
    if(picker->caption) {
        char caption[64];snprintf(caption,sizeof caption,"%s   %d / %d",watchface_kind_name(selected),selected+1,watchface_count());
        lv_label_set_text(picker->caption,caption);
    }
    int active_theme=watchface_theme_for(selected);
    for(int theme=0;theme<WATCHFACE_THEME_COUNT;++theme) {
        bool active=theme==active_theme;
        if(picker->theme_btns[theme]) {
            lv_obj_set_style_border_width(picker->theme_btns[theme],active?1:0,0);
            if(active)lv_obj_set_style_border_color(picker->theme_btns[theme],lv_color_hex(COL_RED),0);
        }
        if(picker->theme_lbls[theme])
            lv_obj_set_style_text_color(picker->theme_lbls[theme],lv_color_hex(active?CONTROL_WHITE:CONTROL_GRAY),0);
    }
}
static void picker_build(watchface_picker_t *picker) {
    lv_obj_t *panel=picker->panel;if(!panel)return;
    picker->preview=NULL;picker->caption=NULL;
    memset(picker->theme_btns,0,sizeof picker->theme_btns);
    memset(picker->theme_lbls,0,sizeof picker->theme_lbls);
    lv_obj_clean(panel);
    lv_obj_t *prev=control_button(panel,52,205,50,56,picker_face,(void *)(intptr_t)-1);
    lv_obj_t *next=control_button(panel,364,205,50,56,picker_face,(void *)(intptr_t)1);
    lv_obj_t *label=control_label(prev,LV_SYMBOL_LEFT,UI_FONT_SYM,0,0,30,CONTROL_WHITE);lv_obj_center(label);
    label=control_label(next,LV_SYMBOL_RIGHT,UI_FONT_SYM,0,0,30,CONTROL_WHITE);lv_obj_center(label);
    picker->caption=control_label(panel,"",control_small_font(),94,354,278,CONTROL_WHITE);
    lv_obj_set_style_text_align(picker->caption,LV_TEXT_ALIGN_CENTER,0);
    lv_label_set_long_mode(picker->caption,LV_LABEL_LONG_MODE_WRAP);lv_obj_set_height(picker->caption,LV_SIZE_CONTENT);
    // 与原设置页相同的233px预览和五组触摸区，不增加对象递归深度。
    // Keep the original 233px preview and five group targets without adding object recursion.
    enum { THEME_WIDTH=54, THEME_GAP=4,
           THEME_ROW_WIDTH=WATCHFACE_THEME_COUNT*THEME_WIDTH+(WATCHFACE_THEME_COUNT-1)*THEME_GAP };
    for(int theme=0;theme<WATCHFACE_THEME_COUNT;++theme) {
        int x=(466-THEME_ROW_WIDTH)/2+theme*(THEME_WIDTH+THEME_GAP);
        lv_obj_t *button=control_button(panel,x,377,THEME_WIDTH,40,picker_theme,(void *)(intptr_t)theme);
        lv_obj_set_style_radius(button,12,0);
        label=control_label(button,watchface_theme_name(theme),&font_wf_14,0,0,THEME_WIDTH,CONTROL_GRAY);
        lv_obj_set_style_text_align(label,LV_TEXT_ALIGN_CENTER,0);lv_obj_center(label);
        picker->theme_btns[theme]=button;
        picker->theme_lbls[theme]=label;
    }
    picker_sync(picker);
}
static void picker_deleted(lv_event_t *event) {
    watchface_picker_t *picker=lv_event_get_user_data(event);
    if(picker->panel!=lv_event_get_target_obj(event))return;
    lv_async_call_cancel(picker_sync,picker);
    memset(picker,0,sizeof *picker);
}
void watchface_picker_unmount(watchface_picker_t *picker) {
    wfs_geometry_release();
    lv_async_call_cancel(picker_sync,picker);
    if(picker->panel) {
        lv_obj_remove_event_cb_with_user_data(picker->panel,picker_deleted,picker);
        lv_obj_set_user_data(picker->panel,NULL);
    }
    memset(picker,0,sizeof *picker);
}
void watchface_picker_mount(watchface_picker_t *picker, lv_obj_t *panel) {
    watchface_picker_unmount(picker);picker->panel=panel;
    // 专用panel保存实例指针，两个入口各自持有状态，选择和NVS仍共用原服务。
    // The dedicated panel identifies its view instance; both entries share the existing selection and NVS services.
    lv_obj_set_user_data(panel,picker);lv_obj_add_event_cb(panel,picker_deleted,LV_EVENT_DELETE,picker);
    picker_build(picker);
}
void watchface_picker_refresh(watchface_picker_t *picker) {
    if(picker->preview)watchface_refresh_preview(picker->preview);
}
