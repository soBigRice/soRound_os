// 新款只追加，目录管理各组边界，旧NVS编号保持。
// Append new faces through the catalogue while preserving all persisted IDs.
// BOOT 解锁与省电策略属于 lock.c。BOOT unlock and power policy belong to lock.c.
#include "watchface.h"
#include "watchface_ui.h"
#include "watchface_atelier2.h"
#include "watchface_studio_draw.h"
#include "quickpanel.h"
#include "power.h"
#include "settings.h"
#include "img_store.h"
#include "app.h"
#include "ui_update.h"
#include "lvgl_compat.h"
#include "esp_wifi.h"
#include "esp_netif.h"
#ifdef ESP_PLATFORM
#include "esp_timer.h"
#include <sys/time.h>
#endif
#include <stdio.h>
#include <string.h>
#include <time.h>

static lv_obj_t *wf_screen,*wf_content;
static lv_timer_t *wf_timer;
static int s_idx;
static bool s_aod,s_sleep;
static time_t s_last_minute=(time_t)-1;
static watchface_data_t s_data;
int watchface_selected(void){return s_idx;}

static bool face_has_high_fps(int idx) {
    return idx>=WATCHFACE_ATELIER2_START && idx<WATCHFACE_COUNT;
}
static bool face_has_seconds(int idx) {
    bool legacy=idx<WATCHFACE_LEGACY_COUNT;
    // FOLD/HORIZON、极简字体、几何六款与 SHIFT/dots(idx==10) 只依赖时分，避免冗余重绘及额外秒动效。
    // FOLD/HORIZON, typography, six geometry faces and SHIFT/dots depend on minutes only.
    bool minute_only=idx==WATCHFACE_STUDIO_START+4||idx==WATCHFACE_STUDIO_START+6
        ||(idx>=WATCHFACE_TYPE_START&&idx<WATCHFACE_SPORT_START)
        ||(idx>=WATCHFACE_GEOMETRY_START&&idx<WATCHFACE_NOIR_START);
    return (!legacy&&!minute_only)||(legacy&&idx%WATCHFACE_KIND_COUNT==0&&idx!=10);
}
static bool s_subsec_only;
static bool snapshot_for(int idx,bool force) {
    time_t now;uint16_t msec=0;uint32_t anim_ms=0;
#ifdef ESP_PLATFORM
    struct timeval tv;gettimeofday(&tv,NULL);now=tv.tv_sec;
    if(!s_aod && face_has_high_fps(idx)){
        msec=(uint16_t)(tv.tv_usec/1000u);
        anim_ms=(uint32_t)(esp_timer_get_time()/1000ULL);
    }
#else
    now=time(NULL);
#endif
    struct tm t;localtime_r(&now,&t);
#ifndef ESP_PLATFORM
    anim_ms=(uint32_t)((t.tm_sec%60)*1000u);
#endif
    time_t minute=now/60;bool minute_changed=minute!=s_last_minute;
    bool legacy=idx<WATCHFACE_LEGACY_COUNT;
    bool seconds=face_has_seconds(idx);
    bool high_fps=!s_aod && face_has_high_fps(idx);
    bool sec_changed=!s_aod && seconds && t.tm_sec!=s_data.time.tm_sec;
    bool subsec_changed=high_fps && (msec!=s_data.msec || anim_ms!=s_data.anim_ms);
    bool dirty=force||minute_changed||sec_changed||subsec_changed;
    s_subsec_only=subsec_changed && !force && !minute_changed && !sec_changed;
    s_data.time=t;s_data.msec=msec;s_data.anim_ms=anim_ms;s_data.aod=s_aod;
    if(force||minute_changed) {
        wifi_ap_record_t ap;s_data.wifi=wifi_service_ready() && esp_wifi_sta_get_ap_info(&ap)==ESP_OK;
        s_data.ssid[0]=s_data.ip[0]=0;
        if(s_data.wifi) {
            memcpy(s_data.ssid,ap.ssid,32);s_data.ssid[32]=0;
            esp_netif_t *n=esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");esp_netif_ip_info_t ip;
            if(n&&esp_netif_get_ip_info(n,&ip)==ESP_OK&&ip.ip.addr)
                snprintf(s_data.ip,sizeof s_data.ip,IPSTR,IP2STR(&ip.ip));
        }
        int battery=0;pwr_state_t state=PWR_UNKNOWN;
        s_data.battery_valid=power_read(&battery,&state);
        s_data.battery=LV_CLAMP(0,battery,100);s_data.charging=state==PWR_CHARGING||state==PWR_FULL;
        s_last_minute=minute;
    }
    if(legacy&&idx%WATCHFACE_KIND_COUNT==3) {
        weather_poll();int temp=0,lo=0,hi=0,code=0,hum=0;
        bool ok=weather_cached(&temp,&lo,&hi,&code,&hum);
        dirty|=ok!=s_data.weather_valid||temp!=s_data.temperature||lo!=s_data.low||hi!=s_data.high||code!=s_data.code||hum!=s_data.humidity;
        s_data.weather_valid=ok;s_data.temperature=temp;s_data.low=lo;s_data.high=hi;s_data.code=code;s_data.humidity=hum;
    } else if(idx>=WATCHFACE_NOIR_START && (force||minute_changed)) {
        // AMOLED 表盘只读已有天气缓存，不触发额外网络轮询；无缓存时优雅回退到 24H/日期/链路。
        int temp=0,lo=0,hi=0,code=0,hum=0;
        bool ok=weather_cached(&temp,&lo,&hi,&code,&hum);
        s_data.weather_valid=ok;s_data.temperature=temp;s_data.low=lo;s_data.high=hi;s_data.code=code;s_data.humidity=hum;
    }
    if(legacy&&idx%WATCHFACE_KIND_COUNT==4) {
        const lv_image_dsc_t *image=img_store_face_image_for(watchface_theme_for(idx));
        bool loading=img_store_face_loading(watchface_theme_for(idx));
        dirty|=image!=s_data.image||loading!=s_data.image_loading;
        s_data.image=image;s_data.image_loading=loading;
    } else {s_data.image=NULL;s_data.image_loading=false;}
    return dirty;
}
static bool snapshot(bool force) { return snapshot_for(s_idx,force); }
static void draw(lv_event_t *e) {
    uintptr_t tag=(uintptr_t)lv_event_get_user_data(e);
    bool preview=(tag&0x100u)!=0, full_preview=(tag&0x200u)!=0;
    int index=(preview||full_preview)?(int)(tag&0xffu):s_idx;
    lv_area_t a;lv_obj_get_coords(lv_event_get_target_obj(e),&a);
    watchface_data_t data=s_data;if(preview||full_preview)data.aod=false;
    watchface_render(lv_event_get_layer(e),&a,&data,index,preview);
}
static lv_obj_t *surface(lv_obj_t *parent,int size,uintptr_t tag) {
    lv_obj_t *o=lv_obj_create(parent);lv_obj_remove_style_all(o);lv_obj_set_size(o,size,size);
    lv_obj_set_style_bg_color(o,lv_color_black(),0);lv_obj_set_style_bg_opa(o,LV_OPA_COVER,0);
    lv_obj_set_style_radius(o,LV_RADIUS_CIRCLE,0);ui_obj_set_scrollable(o,false);ui_obj_set_clickable(o,false);
    ui_obj_set_event_bubble(o,true);lv_obj_add_event_cb(o,draw,LV_EVENT_DRAW_MAIN,(void *)tag);return o;
}
static void wf_invalidate_surface(lv_obj_t *obj,int idx) {
    if(!obj)return;
    if(s_subsec_only && face_has_high_fps(idx)){
        lv_area_t rel;
        if(watchface_atelier2_anim_dirty(idx-WATCHFACE_ATELIER2_START,&rel)){
            lv_area_t coords;lv_obj_get_coords(obj,&coords);
            int size=lv_area_get_width(&coords);
            lv_area_t abs={
                coords.x1+(rel.x1*size)/466,
                coords.y1+(rel.y1*size)/466,
                coords.x1+((rel.x2+1)*size+465)/466,
                coords.y1+((rel.y2+1)*size+465)/466,
            };
            lv_obj_invalidate_area(obj,&abs);
            return;
        }
    }
    lv_obj_invalidate(obj);
}
static void wf_update_timer(void) {
    if(!wf_timer)return;
    uint32_t next_min_ms=(uint32_t)(60-LV_CLAMP(0,s_data.time.tm_sec,59))*1000u;
#ifdef ESP_PLATFORM
    if(!s_aod && face_has_high_fps(s_idx)){lv_timer_set_period(wf_timer,50u);return;}
    bool needs_1hz=!s_aod && (face_has_seconds(s_idx) || s_data.image_loading || (s_idx<WATCHFACE_LEGACY_COUNT && s_idx%WATCHFACE_KIND_COUNT==3));
    lv_timer_set_period(wf_timer,needs_1hz?1000u:next_min_ms);
#else
    lv_timer_set_period(wf_timer,s_aod?next_min_ms:1000u);
#endif
}
static void tick(lv_timer_t *timer) {
    (void)timer;if(snapshot(false)&&wf_content)wf_invalidate_surface(wf_content,s_idx);
    // AOD refresh is aligned to the next minute, rather than drifting a minute from entry.
    wf_update_timer();
}
void watchface_select(int index) {
    if(index!=s_idx){wfs_geometry_release();watchface_atelier2_release();}
    s_idx=LV_CLAMP(0,index,WATCHFACE_COUNT-1);s_last_minute=(time_t)-1;
    if(watchface_visible()){snapshot(true);wf_update_timer();lv_obj_invalidate(wf_content);}
}
lv_obj_t *watchface_create_preview(lv_obj_t *parent,int index) {
    index=LV_CLAMP(0,index,WATCHFACE_COUNT-1);snapshot_for(index,true);
    return surface(parent,233,0x100u|(uintptr_t)index);
}
lv_obj_t *watchface_create_full_preview(lv_obj_t *parent,int index) {
    index=LV_CLAMP(0,index,WATCHFACE_COUNT-1);snapshot_for(index,true);
    return surface(parent,466,0x200u|(uintptr_t)index);
}
void watchface_refresh_preview(lv_obj_t *preview) {if(preview&&snapshot(false))wf_invalidate_surface(preview,s_idx);}
void watchface_init(void) {
    if(wf_screen)return;
    wf_screen=lv_obj_create(lv_layer_top());lv_obj_remove_style_all(wf_screen);lv_obj_set_size(wf_screen,466,466);
    lv_obj_set_style_bg_color(wf_screen,lv_color_black(),0);lv_obj_set_style_bg_opa(wf_screen,LV_OPA_COVER,0);
    ui_obj_set_scrollable(wf_screen,false);ui_obj_set_gesture_bubble(wf_screen,false);ui_obj_set_hidden(wf_screen,true);
    wf_content=surface(wf_screen,466,0);s_aod=s_sleep=false;watchface_select(settings_face());
}
void watchface_show(void) {
    if(!wf_screen)return;
    quickpanel_hide();s_sleep=false;s_last_minute=(time_t)-1;ui_obj_set_hidden(wf_screen,false);lv_obj_move_foreground(wf_screen);
    if(!wf_timer)wf_timer=lv_timer_create(tick,1000,NULL);
    snapshot(true);wf_update_timer();lv_obj_invalidate(wf_content);
}
void watchface_hide(void) {
    if(!wf_screen)return;
    ui_obj_set_hidden(wf_screen,true);if(wf_timer){lv_timer_delete(wf_timer);wf_timer=NULL;}
    wfs_geometry_release();watchface_atelier2_release();
}
void watchface_set_aod(bool aod) {
    if(aod==s_aod)return;
    s_aod=aod;s_last_minute=(time_t)-1;
    if(watchface_visible()&&!s_sleep){snapshot(true);wf_update_timer();lv_obj_invalidate(wf_content);}
}
void watchface_set_sleep(bool sleep) {
    s_sleep=sleep;
    if(sleep){if(wf_timer){lv_timer_delete(wf_timer);wf_timer=NULL;}}
    else if(watchface_visible()){if(!wf_timer)wf_timer=lv_timer_create(tick,1000,NULL);snapshot(true);wf_update_timer();lv_obj_invalidate(wf_content);}
}
bool watchface_visible(void){return wf_screen&&!ui_obj_is_hidden(wf_screen);}
lv_obj_t *watchface_root(void){return wf_screen;}
