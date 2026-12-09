#include "demo_mode.h"
// SDK events only update service flags; all LVGL work stays in wifi_tick / input callbacks.
#include "control_ui.h"
#include "settings.h"
#include "board_config.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_sntp.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "rtc.h"
#include "wifi_service.h"
#include <string.h>
#include <stdio.h>
#include <ctype.h>
#include <sys/time.h>
#ifndef ESP_PLATFORM
#ifndef WIFI_REASON_ASSOC_LEAVE
#define WIFI_REASON_ASSOC_LEAVE 8
#endif
#endif
static const char *TAG="wifi";
#define SCAN_MAX 20
#define CONNECT_TMO 15000
#define SCAN_TMO 10000
#define BG_RECONNECT_MS 15000
#define WIFI_COL_W 316
static lv_obj_t *g_panel,*g_scroll,*g_list,*g_status,*g_sig_hdr,*g_pwr_btn,*g_pwr_lbl,*g_scan,*g_current,*g_cur_dot,*g_ssid,*g_detail;
static lv_obj_t *dlg,*pwd_ta,*kb,*pwd_hint,*pwd_visibility,*pwd_connect;
static char sel_ssid[33];
static wifi_auth_mode_t sel_auth=WIFI_AUTH_WPA2_PSK;
static volatile bool s_inited,s_scanning,s_scan_done,s_connecting,s_got_ip,s_disconnected,s_suppress_rc;
static volatile bool s_wifi_on=true,s_scan_want,s_ignore_assoc_leave,s_scan_canceled_conn;
static volatile uint8_t s_disconnect_reason;
#ifdef ESP_PLATFORM
static esp_timer_handle_t s_rtc_sync_timer;
static void rtc_sync_timer_cb(void *arg) { (void)arg; rtc_save_from_system(); }
#endif
static int s_scan_tries;
static uint32_t connect_start,s_ui_at,s_scan_start_ms;
static volatile uint32_t s_last_bg_rc_ms;
static bool s_ps_boosted;
enum { WIFI_IDLE,WIFI_CONNECT_FAILED,WIFI_CONNECT_TIMEOUT,WIFI_START_FAILED };
static int s_result;
static bool s_sntp_started;
typedef struct {char ssid[33];wifi_auth_mode_t auth;int8_t rssi;bool saved;} wifi_row_t;
static wifi_row_t s_rows[SCAN_MAX];
static unsigned s_row_count;
static bool s_have_scan,s_ui_connected;
static void render_rows(void *arg);
static void queue_rows(void){lv_async_call_cancel(render_rows,NULL);lv_async_call(render_rows,NULL);}
static const char *wifi_word(const char *zh,const char *en){return settings_lang()?zh:en;}
static void update_connection(void);
static void close_dialog(void);
static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

/* ---------- esp_wifi / IP 事件(只设标志,勿碰 LVGL) ---------- */
static void wifi_evt(void *arg, esp_event_base_t base, int32_t id, void *data) {
    (void)arg;
    if (base == WIFI_EVENT) {
        if (id == WIFI_EVENT_STA_START) {
            // 开机/重启:若 NVS 里有记住的 AP(FLASH 存储会自动加载),且当前不在扫描/关闭态,直接自动连
            wifi_config_t wc;
            if (s_wifi_on && !s_suppress_rc && !s_scan_want && !s_scanning &&
                esp_wifi_get_config(WIFI_IF_STA, &wc) == ESP_OK && wc.sta.ssid[0]) {
                s_last_bg_rc_ms = now_ms();
                esp_wifi_connect();
            }
        } else if (id == WIFI_EVENT_SCAN_DONE) {
            s_scan_done = true;
        } else if (id == WIFI_EVENT_STA_STOP) {
            s_got_ip = false;
        } else if (id == WIFI_EVENT_STA_DISCONNECTED) {
            uint8_t reason = data ? ((wifi_event_sta_disconnected_t *)data)->reason : 0;
            // 主动切换 AP 时 esp_wifi_disconnect() 会异步投递旧连接的 ASSOC_LEAVE，忽略它避免误判新连接失败。
            if (s_ignore_assoc_leave && reason == WIFI_REASON_ASSOC_LEAVE) {
                s_ignore_assoc_leave = false;
                return;
            }
            s_got_ip = false;
            s_disconnected = true;
            if (data) s_disconnect_reason = reason;
            // 掉线自动重连：扫描/关闭/显式认证失败期间不抢射频；后台无目标路由时做 15s 退避，避免持续占死 STA 导致扫描报 ESP_ERR_WIFI_STATE。
            if (s_wifi_on && !s_suppress_rc && !s_scan_want && !s_scanning) {
                bool fatal_connect = s_connecting && (reason == WIFI_REASON_AUTH_FAIL || reason == WIFI_REASON_NO_AP_FOUND);
                uint32_t now = now_ms();
                if (!fatal_connect && (s_connecting || !s_last_bg_rc_ms || now - s_last_bg_rc_ms >= BG_RECONNECT_MS)) {
                    if (!s_connecting) s_last_bg_rc_ms = now;
                    esp_wifi_connect();
                }
            }
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        s_ignore_assoc_leave = false;
        s_last_bg_rc_ms = 0;
        s_got_ip = true;
        // Do not spend SNTP's first request/backoff before DHCP is ready.
        if(s_sntp_started)esp_sntp_restart();
        else {esp_sntp_init();s_sntp_started=true;}
    } else if (base == IP_EVENT && id == IP_EVENT_STA_LOST_IP) {
        s_got_ip = false;
    }
}

static void on_time_sync(struct timeval *tv) {
    (void)tv;
#ifdef ESP_PLATFORM
    // SNTP 回调在 lwIP tcpip_thread 上运行，把 I2C 写 RTC 移到 esp_timer 任务避免阻塞网络栈。
    if (s_rtc_sync_timer) { (void)esp_timer_start_once(s_rtc_sync_timer, 0); return; }
#endif
    rtc_save_from_system();
}   // SNTP 校时回调

/* 一次性初始化协议栈(nvs 已在 main 里 init)。多次进入 app 只初始化一次。 */
static void wifi_svc_init(void) {
    if (s_inited) return;
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_evt, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, ESP_EVENT_ANY_ID, wifi_evt, NULL, NULL));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_FLASH));   // ★凭据写 NVS,重启/重烧后还在
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    // Configure before starting Wi-Fi: a fast GOT_IP may arrive immediately.
#ifdef ESP_PLATFORM
    if (!s_rtc_sync_timer) {
        const esp_timer_create_args_t targs = { .callback = rtc_sync_timer_cb, .name = "rtc_sync" };
        (void)esp_timer_create(&targs, &s_rtc_sync_timer);
    }
#endif
    esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
    esp_sntp_setservername(0,"pool.ntp.org");
    sntp_set_time_sync_notification_cb(on_time_sync);
    ESP_ERROR_CHECK(esp_wifi_start());
    esp_wifi_set_ps(WIFI_PS_MAX_MODEM);

    s_inited = true;
}


static void set_status(const char *text,uint32_t color) {
    if(!g_status)return;
    if(strcmp(lv_label_get_text(g_status),text)!=0)lv_label_set_text(g_status,text);
    lv_color_t c=lv_color_hex(color);
    if(!lv_color_eq(lv_obj_get_style_text_color(g_status,0),c))lv_obj_set_style_text_color(g_status,c,0);
}
static void update_power_ui(void) {
    if(!g_pwr_btn || !g_pwr_lbl)return;
    lv_color_t bg=lv_color_hex(s_wifi_on?COL_RED:0x181c24);
    lv_color_t fg=lv_color_hex(s_wifi_on?COL_TXT:0x8a92a4);
    if(!lv_color_eq(lv_obj_get_style_bg_color(g_pwr_btn,0),bg))lv_obj_set_style_bg_color(g_pwr_btn,bg,0);
    if(!lv_color_eq(lv_obj_get_style_text_color(g_pwr_lbl,0),fg))lv_obj_set_style_text_color(g_pwr_lbl,fg,0);
    const char *txt=s_wifi_on?wifi_word("无线 开","WIFI ON"):wifi_word("无线 关","WIFI OFF");
    if(strcmp(lv_label_get_text(g_pwr_lbl),txt)!=0)lv_label_set_text(g_pwr_lbl,txt);
}
static void scan_state(void) {
    if(!g_scan)return;
    bool busy=s_scan_want || s_scanning || s_connecting;
    bool disable=!s_wifi_on || busy;
    if(lv_obj_has_state(g_scan,LV_STATE_DISABLED)!=disable) {
        if(disable)lv_obj_add_state(g_scan,LV_STATE_DISABLED);
        else lv_obj_remove_state(g_scan,LV_STATE_DISABLED);
    }
    const char *lbl=s_connecting?wifi_word("连接中","JOINING"):wifi_word(busy?"扫描中":"扫描",busy?"SCANNING":"SCAN");
    lv_obj_t *child=lv_obj_get_child(g_scan,0);
    if(strcmp(lv_label_get_text(child),lbl)!=0)lv_label_set_text(child,lbl);
    lv_color_t c=lv_color_hex(!s_wifi_on?0x4f5666:busy?0xf5a623:CONTROL_WHITE);
    if(!lv_color_eq(lv_obj_get_style_text_color(child,0),c))lv_obj_set_style_text_color(child,c,0);
}
static bool wifi_is_associated(void) {
    wifi_ap_record_t ap;
    return esp_wifi_sta_get_ap_info(&ap) == ESP_OK;
}
static void scan_ps_set(bool active) {
    if (active == s_ps_boosted) return;
    s_ps_boosted = active;
    if (active) {
        // 扫描期间临时切出 MAX_MODEM 省电，减少轻睡眠唤醒竞态与漏扫；若与 BLE 共存则回落 MIN_MODEM。
        if (esp_wifi_set_ps(WIFI_PS_NONE) != ESP_OK) (void)esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
    } else {
        (void)esp_wifi_set_ps(WIFI_PS_MAX_MODEM);
    }
}
static void scan_release_connect_guard(void) {
    if (s_scan_canceled_conn) {
        s_scan_canceled_conn = false;
        if (s_wifi_on) s_suppress_rc = false;
    }
}
static void request_scan(void) {
    if(!s_wifi_on || s_connecting || s_scan_want || s_scanning)return;
    s_scan_want=true;s_scan_tries=0;s_scan_done=false;s_scan_start_ms=0;s_scan_canceled_conn=false;
    // 若当前未关联 AP（可能正卡在后台找失联路由的 CONNECTING 态），先中止无效连接以防 esp_wifi_scan_start 报 ESP_ERR_WIFI_STATE；
    // 已连接状态下绝不断开现有网络，继续后台无感扫描。
    if(!wifi_is_associated()) {
        s_suppress_rc=true;s_scan_canceled_conn=true;
        esp_wifi_disconnect();
    }
    set_status(wifi_word("正在扫描…","SCANNING…"),0x666e80);scan_state();
}
static void copy_ssid(char out[33],const uint8_t *src) {memcpy(out,src,32);out[32]=0;}
static void connect_state(void) {
    s_got_ip=false;s_disconnected=false;s_disconnect_reason=0;s_result=WIFI_IDLE;
    s_connecting=true;connect_start=now_ms();scan_state();update_connection();
}
static void start_connect(const char *ssid,const char *pass) {
    size_t name_len=strlen(ssid);if(name_len>32)name_len=32;memmove(sel_ssid,ssid,name_len);sel_ssid[name_len]=0;
    wifi_config_t wc={0};size_t n=strlen(ssid);if(n>32)n=32;memcpy(wc.sta.ssid,ssid,n);
    n=pass?strlen(pass):0;if(n>64)return;if(n)memcpy(wc.sta.password,pass,n);
    esp_wifi_scan_stop();s_scan_want=s_scanning=s_scan_done=false;s_scan_canceled_conn=false;scan_ps_set(false);
    bool was_connected=wifi_is_associated();
    s_ignore_assoc_leave=was_connected;
    s_suppress_rc=true;esp_wifi_disconnect();
    esp_err_t configured=esp_wifi_set_config(WIFI_IF_STA,&wc);s_suppress_rc=false;
    if(configured!=ESP_OK) {
        s_ignore_assoc_leave=false;
        s_connecting=false;s_result=WIFI_START_FAILED;update_connection();scan_state();return;
    }
    connect_state();
    if(esp_wifi_connect()!=ESP_OK){s_ignore_assoc_leave=false;s_connecting=false;s_result=WIFI_START_FAILED;update_connection();scan_state();}
    ESP_LOGI(TAG,"connecting to %s",ssid);
}
static void reconnect_saved(const char *ssid) {
    size_t name_len=strlen(ssid);if(name_len>32)name_len=32;memmove(sel_ssid,ssid,name_len);sel_ssid[name_len]=0;
    esp_wifi_scan_stop();s_scan_want=s_scanning=s_scan_done=false;s_scan_canceled_conn=false;s_suppress_rc=false;scan_ps_set(false);
    connect_state();
    if(esp_wifi_connect()!=ESP_OK){s_connecting=false;s_result=WIFI_START_FAILED;update_connection();scan_state();}
}
static void close_dialog(void) {
    if(dlg){lv_obj_delete_async(dlg);dlg=NULL;pwd_ta=kb=pwd_hint=pwd_visibility=pwd_connect=NULL;}
}
static bool password_valid(const char *pass) {
    size_t n=strlen(pass);
    if(sel_auth==WIFI_AUTH_WEP)return n==5 || n==13 || n==10 || n==26;
    if(n>=8 && n<=63)return true;
    if(n!=64)return false;
    for(size_t i=0;i<n;++i)if(!isxdigit((unsigned char)pass[i]))return false;
    return true;
}
static void update_pwd_hint(bool saved_prefill) {
    if(!pwd_ta || !pwd_hint)return;
    const char *v=lv_textarea_get_text(pwd_ta);
    size_t n=strlen(v);
    bool ok=password_valid(v);
    lv_obj_set_style_border_color(pwd_ta,lv_color_hex(ok?COL_RED:0x2a303d),0);
    if(pwd_connect) {
        lv_obj_set_style_bg_color(pwd_connect,lv_color_hex(ok?COL_RED:0x261418),0);
        lv_obj_t *cl=lv_obj_get_child(pwd_connect,0);
        if(cl)lv_obj_set_style_text_color(cl,lv_color_hex(ok?COL_TXT:0x8c565c),0);
    }
    if(saved_prefill && ok) {
        lv_label_set_text(pwd_hint,wifi_word("已记住密码，可直接连接","Saved password · ready"));
        lv_obj_set_style_text_color(pwd_hint,lv_color_hex(0x4ade80),0);
    } else if(!n) {
        lv_label_set_text(pwd_hint,wifi_word("输入密码后点连接","Enter password, then connect"));
        lv_obj_set_style_text_color(pwd_hint,lv_color_hex(0x788092),0);
    } else if(ok) {
        char msg[40];snprintf(msg,sizeof msg,wifi_word("已输入 %u 位 · 点连接","%u chars · ready"),(unsigned)n);
        lv_label_set_text(pwd_hint,msg);
        lv_obj_set_style_text_color(pwd_hint,lv_color_hex(0xff5a67),0);
    } else {
        char msg[40];snprintf(msg,sizeof msg,wifi_word("已输入 %u/8 位","%u / 8 chars"),(unsigned)n);
        lv_label_set_text(pwd_hint,msg);
        lv_obj_set_style_text_color(pwd_hint,lv_color_hex(0x788092),0);
    }
}
static void connect_btn_event(lv_event_t *e) {
    (void)e;if(!pwd_ta)return;
    const char *value=lv_textarea_get_text(pwd_ta);
    if(!password_valid(value)) {
        lv_label_set_text(pwd_hint,wifi_word("请检查密码长度","Check password length"));
        lv_obj_set_style_text_color(pwd_hint,lv_color_hex(COL_RED),0);return;
    }
    char pass[65],ssid[33];snprintf(pass,sizeof pass,"%s",value);snprintf(ssid,sizeof ssid,"%s",sel_ssid);
    close_dialog();start_connect(ssid,pass);
    // Do not keep another plaintext password copy after passing it to the SDK.
    memset(pass,0,sizeof pass);
}
static void cancel_btn_event(lv_event_t *e){(void)e;close_dialog();}
static void password_gesture(lv_event_t *e) {
    (void)e;lv_indev_t *input=lv_indev_active();
    if(input && lv_indev_get_gesture_dir(input)==LV_DIR_RIGHT)close_dialog();
}
static void password_visibility(lv_event_t *e) {
    (void)e;if(!pwd_ta)return;bool masked=lv_textarea_get_password_mode(pwd_ta);
    lv_textarea_set_password_mode(pwd_ta,!masked);
    lv_label_set_text(lv_obj_get_child(pwd_visibility,0),wifi_word(masked?"隐藏":"显示",masked?"Hide":"Show"));
}
// 随圆屏弦宽自然收放的 4 行机械键帽映射：第 4 行两侧用隐藏占位键顺弧内收。
static const char *const keys_lower[]={"q","w","e","r","t","y","u","i","o","p","\n",
    "a","s","d","f","g","h","j","k","l","\n",
    "ABC","z","x","c","v","b","n","m",LV_SYMBOL_BACKSPACE,"\n",
    "  ","1#",".","_"," ","-","@","  ",""};
static const char *const keys_upper[]={"Q","W","E","R","T","Y","U","I","O","P","\n",
    "A","S","D","F","G","H","J","K","L","\n",
    "abc","Z","X","C","V","B","N","M",LV_SYMBOL_BACKSPACE,"\n",
    "  ","1#",".","_"," ","-","@","  ",""};
static const char *const keys_symbols[]={"1","2","3","4","5","6","7","8","9","0","\n",
    "@","#","$","%","&","*","(",")","+","=","\n",
    "_","-","/","\\",":",";","\"","'","!","?","\n",
    "  ","abc","#+="," ",".",",",LV_SYMBOL_BACKSPACE,"  ",""};
static const char *const keys_extra[]={"[","]","{","}","<",">","^","~","|","`","\n",
    "@","#","$","%","&","*","(",")","+","=","\n",
    "_","-","/","\\",":",";","\"","'","!","?","\n",
    "  ","abc","1#"," ",".",",",LV_SYMBOL_BACKSPACE,"  ",""};
#define KEY(w) (LV_BUTTONMATRIX_CTRL_CLICK_TRIG|LV_BUTTONMATRIX_CTRL_NO_REPEAT|LV_BUTTONMATRIX_CTRL_POPOVER|(w))
#define BACKSPACE (LV_BUTTONMATRIX_CTRL_CLICK_TRIG|2)
#define SPACER (LV_BUTTONMATRIX_CTRL_HIDDEN|LV_BUTTONMATRIX_CTRL_DISABLED|1)
static const lv_buttonmatrix_ctrl_t letter_ctrl[]={KEY(1),KEY(1),KEY(1),KEY(1),KEY(1),KEY(1),KEY(1),KEY(1),KEY(1),KEY(1),
    KEY(1),KEY(1),KEY(1),KEY(1),KEY(1),KEY(1),KEY(1),KEY(1),KEY(1),
    KEY(2),KEY(1),KEY(1),KEY(1),KEY(1),KEY(1),KEY(1),KEY(1),BACKSPACE,
    SPACER,KEY(2),KEY(1),KEY(1),KEY(3),KEY(1),KEY(1),SPACER};
static const lv_buttonmatrix_ctrl_t symbol_ctrl[]={KEY(1),KEY(1),KEY(1),KEY(1),KEY(1),KEY(1),KEY(1),KEY(1),KEY(1),KEY(1),
    KEY(1),KEY(1),KEY(1),KEY(1),KEY(1),KEY(1),KEY(1),KEY(1),KEY(1),KEY(1),
    KEY(1),KEY(1),KEY(1),KEY(1),KEY(1),KEY(1),KEY(1),KEY(1),KEY(1),KEY(1),
    SPACER,KEY(2),KEY(2),KEY(2),KEY(1),KEY(1),BACKSPACE,SPACER};
#undef KEY
#undef BACKSPACE
#undef SPACER
static void kb_event(lv_event_t *e) {
    lv_event_code_t c=lv_event_get_code(e);
    if(c==LV_EVENT_VALUE_CHANGED) {
        uint32_t selected=lv_keyboard_get_selected_button(kb);
        const char *text=lv_keyboard_get_button_text(kb,selected);
        if(text && !strcmp(text,"#+="))lv_keyboard_set_mode(kb,LV_KEYBOARD_MODE_USER_1);
        else { lv_keyboard_def_event_cb(e); update_pwd_hint(false); }
    } else if(c==LV_EVENT_READY)connect_btn_event(e);
    else if(c==LV_EVENT_CANCEL)close_dialog();
}
static void password_dialog_create(lv_obj_t *parent,const char *ssid) {
    if(dlg || !g_panel)return;
    size_t name_len=strlen(ssid);if(name_len>32)name_len=32;memmove(sel_ssid,ssid,name_len);sel_ssid[name_len]=0;
    dlg=control_surface(parent,0,0,466,466);
    lv_obj_set_style_bg_color(dlg,lv_color_black(),0);lv_obj_set_style_bg_opa(dlg,LV_OPA_COVER,0);
    ui_obj_set_gesture_bubble(dlg,false);
    lv_obj_add_event_cb(dlg,password_gesture,LV_EVENT_GESTURE,NULL);
    // 顶部与方案 C 主页一致：无背景细描边返回圆键 + SSID 直置主标题 + 安全协议微标。
    lv_obj_t *back=control_button(dlg,103,46,40,40,cancel_btn_event,NULL);
    lv_obj_set_style_radius(back,LV_RADIUS_CIRCLE,0);
    lv_obj_set_style_bg_opa(back,LV_OPA_TRANSP,0);
    lv_obj_set_style_bg_opa(back,LV_OPA_COVER,LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(back,lv_color_hex(0x1a1e28),LV_STATE_PRESSED);
    lv_obj_set_style_border_width(back,1,0);lv_obj_set_style_border_color(back,lv_color_hex(0x2a303c),0);
    lv_obj_t *arrow=control_label(back,LV_SYMBOL_LEFT,&lv_font_montserrat_20,0,0,20,CONTROL_WHITE);lv_obj_center(arrow);
    lv_obj_t *name=control_label(dlg,ssid,&font_location_24,148,50,158,CONTROL_WHITE);
    lv_obj_set_style_text_align(name,LV_TEXT_ALIGN_CENTER,0);
    lv_obj_t *sec=control_label(dlg,sel_auth==WIFI_AUTH_WEP?"WEP":"WPA2",control_small_font(),308,56,60,0x5e6678);
    lv_obj_set_style_text_align(sec,LV_TEXT_ALIGN_RIGHT,0);

    // 胶囊密码框 + 显示/隐藏按钮
    pwd_ta=lv_textarea_create(dlg);lv_textarea_set_one_line(pwd_ta,true);lv_textarea_set_password_mode(pwd_ta,true);
    lv_textarea_set_password_show_time(pwd_ta,0);lv_textarea_set_max_length(pwd_ta,64);
    lv_textarea_set_placeholder_text(pwd_ta,wifi_word("输入密码","Password"));lv_obj_set_pos(pwd_ta,70,98);lv_obj_set_size(pwd_ta,256,46);
    lv_obj_set_style_text_font(pwd_ta,control_small_font(),0);lv_obj_set_style_text_color(pwd_ta,lv_color_hex(CONTROL_WHITE),0);
    lv_obj_set_style_bg_color(pwd_ta,lv_color_hex(0x0b0d11),0);lv_obj_set_style_border_color(pwd_ta,lv_color_hex(0x2a303d),0);
    lv_obj_set_style_border_width(pwd_ta,1,0);lv_obj_set_style_radius(pwd_ta,23,0);
    lv_obj_set_style_pad_left(pwd_ta,16,0);lv_obj_set_style_pad_right(pwd_ta,12,0);
    lv_obj_set_style_pad_top(pwd_ta,10,0);lv_obj_set_style_pad_bottom(pwd_ta,10,0);
    ui_obj_set_gesture_bubble(pwd_ta,false);
    pwd_visibility=control_button(dlg,332,98,64,46,password_visibility,NULL);
    lv_obj_set_style_radius(pwd_visibility,23,0);lv_obj_set_style_bg_color(pwd_visibility,lv_color_hex(0x151820),0);
    lv_obj_set_style_bg_color(pwd_visibility,lv_color_hex(0x232836),LV_STATE_PRESSED);
    lv_obj_set_style_border_width(pwd_visibility,1,0);lv_obj_set_style_border_color(pwd_visibility,lv_color_hex(0x272d3a),0);
    control_button_text(pwd_visibility,wifi_word("显示","Show"));
    lv_obj_t *visibility_label=lv_obj_get_child(pwd_visibility,0);
    lv_obj_set_style_text_font(visibility_label,control_small_font(),0);
    lv_obj_set_height(visibility_label,control_small_font()->line_height);lv_obj_center(visibility_label);
    wifi_config_t remembered;char remembered_ssid[33];bool have_password=false;
    if(esp_wifi_get_config(WIFI_IF_STA,&remembered)==ESP_OK){
        copy_ssid(remembered_ssid,remembered.sta.ssid);
        if(!strcmp(remembered_ssid,sel_ssid) && remembered.sta.password[0]){
            char pass[65];memcpy(pass,remembered.sta.password,64);pass[64]=0;
            lv_textarea_set_text(pwd_ta,pass);memset(pass,0,sizeof pass);have_password=true;
        }
    }
    pwd_hint=control_label(dlg,"",control_small_font(),86,151,294,0x788092);
    lv_obj_set_style_text_align(pwd_hint,LV_TEXT_ALIGN_CENTER,0);

    // 赤道宽 388px 机械键帽键盘 + 白字红底按压放大浮窗
    kb=lv_keyboard_create(dlg);lv_obj_set_size(kb,388,176);
    lv_obj_align(kb,LV_ALIGN_TOP_LEFT,39,180);
    lv_obj_set_style_bg_opa(kb,LV_OPA_TRANSP,0);lv_obj_set_style_border_width(kb,0,0);
    lv_obj_set_style_pad_all(kb,0,0);lv_obj_set_style_pad_row(kb,4,0);lv_obj_set_style_pad_column(kb,3,0);
    lv_obj_set_style_text_font(kb,UI_FONT_SYM,LV_PART_ITEMS);
    lv_obj_set_style_bg_color(kb,lv_color_hex(0x151820),LV_PART_ITEMS);
    lv_obj_set_style_border_width(kb,1,LV_PART_ITEMS);lv_obj_set_style_border_color(kb,lv_color_hex(0x272d3a),LV_PART_ITEMS);
    lv_obj_set_style_bg_color(kb,lv_color_hex(COL_RED),LV_PART_ITEMS|LV_STATE_PRESSED);
    lv_obj_set_style_border_color(kb,lv_color_hex(COL_RED),LV_PART_ITEMS|LV_STATE_PRESSED);
    lv_obj_set_style_text_color(kb,lv_color_hex(CONTROL_WHITE),LV_PART_ITEMS);
    lv_obj_set_style_text_color(kb,lv_color_hex(COL_TXT),LV_PART_ITEMS|LV_STATE_PRESSED);
    lv_obj_set_style_radius(kb,7,LV_PART_ITEMS);
    lv_keyboard_set_map(kb,LV_KEYBOARD_MODE_TEXT_LOWER,keys_lower,letter_ctrl);
    lv_keyboard_set_map(kb,LV_KEYBOARD_MODE_TEXT_UPPER,keys_upper,letter_ctrl);
    lv_keyboard_set_map(kb,LV_KEYBOARD_MODE_SPECIAL,keys_symbols,symbol_ctrl);
    lv_keyboard_set_map(kb,LV_KEYBOARD_MODE_USER_1,keys_extra,symbol_ctrl);
    lv_keyboard_set_popovers(kb,true);
    lv_keyboard_set_mode(kb,LV_KEYBOARD_MODE_TEXT_LOWER);lv_keyboard_set_textarea(kb,pwd_ta);
    ui_obj_set_gesture_bubble(kb,false);lv_obj_remove_event_cb(kb,lv_keyboard_def_event_cb);
    lv_obj_add_event_cb(kb,kb_event,LV_EVENT_VALUE_CHANGED,NULL);
    lv_obj_add_event_cb(kb,kb_event,LV_EVENT_READY,NULL);
    lv_obj_add_event_cb(kb,kb_event,LV_EVENT_CANCEL,NULL);

    // 底部顺弧双操作药丸（关闭 + 瑞士红连接键）
    lv_obj_t *cancel_btn=control_button(dlg,109,370,98,44,cancel_btn_event,NULL);
    lv_obj_set_style_radius(cancel_btn,22,0);
    lv_obj_set_style_bg_color(cancel_btn,lv_color_hex(0x14171f),0);
    lv_obj_set_style_bg_color(cancel_btn,lv_color_hex(0x222735),LV_STATE_PRESSED);
    lv_obj_set_style_border_width(cancel_btn,1,0);lv_obj_set_style_border_color(cancel_btn,lv_color_hex(0x272d3a),0);
    control_button_text(cancel_btn,wifi_word("关闭","Close"));
    lv_obj_t *cancel_lbl=lv_obj_get_child(cancel_btn,0);
    lv_obj_set_style_text_font(cancel_lbl,control_small_font(),0);
    lv_obj_set_style_text_color(cancel_lbl,lv_color_hex(0xc8d0dc),0);
    lv_obj_set_height(cancel_lbl,control_small_font()->line_height);lv_obj_center(cancel_lbl);

    pwd_connect=control_button(dlg,217,370,140,44,connect_btn_event,NULL);
    lv_obj_set_style_radius(pwd_connect,22,0);
    lv_obj_set_style_bg_color(pwd_connect,lv_color_hex(COL_RED),0);
    control_button_text(pwd_connect,wifi_word("连接","Connect"));
    lv_obj_t *conn_lbl=lv_obj_get_child(pwd_connect,0);
    lv_obj_set_style_text_font(conn_lbl,control_small_font(),0);
    lv_obj_set_height(conn_lbl,control_small_font()->line_height);lv_obj_center(conn_lbl);
    update_pwd_hint(have_password);
}
static void show_password_dialog(const char *ssid){if(s_wifi_on)password_dialog_create(lv_layer_top(),ssid);}

/* ---- 方案 C 精密 4 柱信号计（4 次纯矩形绘制，零三角函数开销）---- */
static int rssi_bars(int8_t rssi) { return rssi >= -55 ? 4 : rssi >= -66 ? 3 : rssi >= -76 ? 2 : 1; }
static void signal_bars_draw(lv_event_t *e) {
    lv_obj_t *obj=lv_event_get_target_obj(e);
    uintptr_t packed=(uintptr_t)lv_obj_get_user_data(obj);
    int bars=(int)(packed & 0x7u);
    bool accent=(packed & 0x8u)!=0;
    if(bars<=0)return;
    lv_area_t a;lv_obj_get_coords(obj,&a);
    lv_layer_t *layer=lv_event_get_layer(e);
    const lv_area_t *clip=&layer->_clip_area;
    if(a.x2<clip->x1 || a.x1>clip->x2 || a.y2<clip->y1 || a.y1>clip->y2)return;
    static const int heights[4]={5,9,13,17};
    lv_draw_rect_dsc_t dsc;lv_draw_rect_dsc_init(&dsc);
    dsc.base.obj=obj;dsc.radius=1;dsc.bg_opa=LV_OPA_COVER;
    uint32_t lit_col=accent?COL_RED:CONTROL_WHITE;
    for(int i=0;i<4;++i) {
        dsc.bg_color=lv_color_hex((i<bars)?lit_col:0x252a35);
        int x=a.x1+i*6;
        lv_area_t ba={x,a.y2-heights[i]+1,x+2,a.y2};
        lv_draw_rect(layer,&dsc,&ba);
    }
}
static lv_obj_t *signal_bars_create(lv_obj_t *parent,int x,int y,int bars,bool accent) {
    lv_obj_t *s=control_surface(parent,x,y,22,17);
    ui_obj_set_clickable(s,false);
    lv_obj_set_user_data(s,(void *)((uintptr_t)(bars & 7) | (accent?8u:0u)));
    lv_obj_add_event_cb(s,signal_bars_draw,LV_EVENT_DRAW_MAIN,NULL);
    return s;
}

/* ---- 右侧圆弧滚动条(r=212 贴表缘，与外电量环和列表双向留白) ---- */
static void wifi_scroll_draw(lv_event_t *e) {
    if(!g_scroll)return;
    int32_t y=lv_obj_get_scroll_y(g_scroll),total=y+lv_obj_get_scroll_bottom(g_scroll);
    if(total<=0)return;
    lv_obj_t *obj=lv_event_get_target_obj(e);lv_area_t area;lv_obj_get_coords(obj,&area);
    lv_layer_t *layer=lv_event_get_layer(e);
    if(layer->_clip_area.x2<area.x1+394)return;
    int height=lv_obj_get_height(g_scroll),thumb=72*height/(height+total);
    if(thumb<14)thumb=14;
    int start=324+(72-thumb)*LV_CLAMP(0,y,total)/total;
    lv_draw_arc_dsc_t arc;lv_draw_arc_dsc_init(&arc);
    arc.base.obj=obj;arc.center=(lv_point_t){area.x1+233,area.y1+233};arc.radius=212;arc.width=3;arc.rounded=true;
    arc.start_angle=324;arc.end_angle=396;arc.color=lv_color_hex(0x222630);lv_draw_arc(layer,&arc);
    arc.start_angle=start;arc.end_angle=start+thumb;arc.color=lv_color_hex(COL_RED);lv_draw_arc(layer,&arc);
}
static void wifi_scrolled(lv_event_t *e) {
    if(!g_scroll || !g_panel || lv_event_get_target_obj(e)!=g_scroll)return;
    lv_area_t area;lv_obj_get_coords(g_panel,&area);
    lv_area_t dirty={area.x1+394,area.y1+88,area.x1+452,area.y1+378};
    lv_obj_invalidate_area(g_panel,&dirty);
}

static void wifi_row_click(lv_event_t *e) {
    if(s_connecting || !s_wifi_on)return;
    const wifi_row_t *row=lv_event_get_user_data(e);sel_auth=row->auth;
    if(row->saved)reconnect_saved(row->ssid);
    else if(row->auth!=WIFI_AUTH_OPEN)show_password_dialog(row->ssid);
    else start_connect(row->ssid,"");
}
static void add_wifi_row(lv_obj_t *list,const char *ssid,const char *caption,uint32_t cap_col,int8_t rssi,bool saved_accent,lv_event_cb_t cb,void *ud) {
    lv_obj_t *row=control_button(list,0,0,WIFI_COL_W,62,cb,ud);
    // 纯黑无盒子列表 + 顶部 1px 极细分割线，彻底消除方框叠罗汉感。
    lv_obj_set_style_radius(row,0,0);
    lv_obj_set_style_bg_opa(row,LV_OPA_TRANSP,0);
    lv_obj_set_style_bg_opa(row,LV_OPA_COVER,LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(row,lv_color_hex(0x141820),LV_STATE_PRESSED);
    lv_obj_set_style_border_side(row,LV_BORDER_SIDE_TOP,0);
    lv_obj_set_style_border_width(row,1,0);
    lv_obj_set_style_border_color(row,lv_color_hex(0x1d212b),0);
    control_label(row,ssid,&font_location_24,10,6,256,CONTROL_WHITE);
    control_label(row,caption,control_small_font(),10,36,256,cap_col);
    signal_bars_create(row,WIFI_COL_W-32,22,rssi_bars(rssi),saved_accent);
}
static void render_rows(void *arg) {
    (void)arg;if(!g_list)return;lv_obj_clean(g_list);if(!s_wifi_on)return;
    wifi_ap_record_t current;bool connected=s_got_ip && esp_wifi_sta_get_ap_info(&current)==ESP_OK;
    char current_ssid[33]={0};if(connected)copy_ssid(current_ssid,current.ssid);
    wifi_config_t wc;bool saved=esp_wifi_get_config(WIFI_IF_STA,&wc)==ESP_OK && wc.sta.ssid[0];
    char saved_ssid[33]={0};if(saved)copy_ssid(saved_ssid,wc.sta.ssid);
    unsigned visible=0;
    for(unsigned i=0;i<s_row_count;++i) {
        wifi_row_t *entry=&s_rows[i];if(connected && !strcmp(entry->ssid,current_ssid))continue;
        entry->saved=saved && !strcmp(saved_ssid,entry->ssid);++visible;
        char caption[64];
        const char *tag=entry->saved?wifi_word("已保存","SAVED"):
            (entry->auth==WIFI_AUTH_OPEN?wifi_word("开放网络","OPEN"):
             entry->auth==WIFI_AUTH_WEP?wifi_word("WEP","WEP"):wifi_word("需要密码","WPA2"));
        snprintf(caption,sizeof caption,"%s · %d dBm",tag,entry->rssi);
        add_wifi_row(g_list,entry->ssid,caption,entry->saved?0xff5a67:0x747d90,entry->rssi,entry->saved,wifi_row_click,entry);
    }
    if(!visible) {
        lv_obj_t *empty=control_surface(g_list,0,0,WIFI_COL_W,54);
        lv_obj_set_style_border_side(empty,LV_BORDER_SIDE_TOP,0);
        lv_obj_set_style_border_width(empty,1,0);
        lv_obj_set_style_border_color(empty,lv_color_hex(0x1d212b),0);
        lv_obj_t *label=control_label(empty,wifi_word(connected?"没有其他网络":"未发现网络",connected?"No other networks":"No networks found"),control_small_font(),10,16,WIFI_COL_W-20,0x666e80);
        lv_obj_set_style_text_align(label,LV_TEXT_ALIGN_CENTER,0);
    }
    if(s_have_scan && !s_scanning && !s_scan_want) {
        char hdr[40];snprintf(hdr,sizeof hdr,wifi_word("附近网络 · %u","NEARBY · %u"),visible);
        set_status(hdr,0x666e80);
    }
    lv_obj_update_layout(g_list);
    if(g_panel) {
        lv_area_t area;lv_obj_get_coords(g_panel,&area);
        lv_area_t dirty={area.x1+394,area.y1+88,area.x1+452,area.y1+378};
        lv_obj_invalidate_area(g_panel,&dirty);
    }
}
static void wifi_populate(void) {
    if(!g_list)return;
    s_row_count=0;
    // 移出 LVGL 栈，避免在 9KB UI 栈上分配 ~2KB 扫描结果数组。
    static wifi_ap_record_t recs[SCAN_MAX];
    uint16_t n=SCAN_MAX;
    esp_err_t result=esp_wifi_scan_get_ap_records(&n,recs);
    if(result!=ESP_OK){n=0;esp_wifi_clear_ap_list();}
    for(unsigned i=0;i<n;++i) {
        char ssid[33];copy_ssid(ssid,recs[i].ssid);if(!ssid[0])continue;
        bool duplicate=false;
        for(unsigned j=0;j<s_row_count;++j) {
            if(!strcmp(s_rows[j].ssid,ssid)) {
                if(recs[i].rssi>s_rows[j].rssi)s_rows[j].rssi=recs[i].rssi;
                duplicate=true;break;
            }
        }
        if(duplicate)continue;
        wifi_row_t *entry=&s_rows[s_row_count++];snprintf(entry->ssid,sizeof entry->ssid,"%s",ssid);
        entry->auth=recs[i].authmode;entry->rssi=recs[i].rssi;entry->saved=false;
    }
    // 按信号强度从强到弱排序（稳定插入排序），强信号热点自动排在顶部。
    for(unsigned i=1;i<s_row_count;++i) {
        wifi_row_t tmp=s_rows[i];
        unsigned j=i;
        while(j>0 && s_rows[j-1].rssi<tmp.rssi){s_rows[j]=s_rows[j-1];--j;}
        s_rows[j]=tmp;
    }
    s_have_scan=true;render_rows(NULL);
    ESP_LOGI(TAG,"scan done: unique=%u raw=%u err=0x%x",s_row_count,(unsigned)n,(unsigned)result);
    if(result!=ESP_OK)set_status(wifi_word("扫描失败，请重试","Scan failed, retry"),COL_RED);
}
static void current_click(lv_event_t *e) {
    (void)e;if(s_connecting || !s_wifi_on)return;
    wifi_ap_record_t current;if(esp_wifi_sta_get_ap_info(&current)==ESP_OK)return;
    if(s_result!=WIFI_IDLE && sel_ssid[0]) {
        if(sel_auth==WIFI_AUTH_OPEN)start_connect(sel_ssid,"");else show_password_dialog(sel_ssid);
    } else {
        wifi_config_t wc;if(esp_wifi_get_config(WIFI_IF_STA,&wc)==ESP_OK && wc.sta.ssid[0]) {
            char ssid[33];copy_ssid(ssid,wc.sta.ssid);reconnect_saved(ssid);
        }
    }
}
static bool wifi_ready_ap(wifi_ap_record_t *ap_out) {
    if(!s_wifi_on || !s_got_ip)return false;
    wifi_ap_record_t tmp;
    wifi_ap_record_t *ap=ap_out?ap_out:&tmp;
    esp_netif_t *netif=esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    esp_netif_ip_info_t ip;
    return netif && esp_netif_is_netif_up(netif) &&
        esp_wifi_sta_get_ap_info(ap)==ESP_OK &&
        esp_netif_get_ip_info(netif,&ip)==ESP_OK && ip.ip.addr!=0;
}
static void apply_dot_color(uint32_t dot_col) {
    if(!g_cur_dot)return;
    lv_color_t c_dot=lv_color_hex(dot_col);
    if(!lv_color_eq(lv_obj_get_style_bg_color(g_cur_dot,0),c_dot))lv_obj_set_style_bg_color(g_cur_dot,c_dot,0);
}
static void update_connection(void) {
    if(!g_current)return;
    wifi_ap_record_t ap;bool connected=wifi_ready_ap(&ap);
    char name[33],detail[100];uint32_t color=0x7e8799,dot_col=0x4b5263;
    if(!s_wifi_on){snprintf(name,sizeof name,"%s",wifi_word("Wi-Fi已关闭","WI-FI OFF"));snprintf(detail,sizeof detail,"%s",wifi_word("开启后自动连接","WIRELESS DISABLED"));color=0x687082;}
    else if(connected){copy_ssid(name,ap.ssid);snprintf(detail,sizeof detail,wifi_word("已连接 · %d dBm","CONNECTED · %d dBm"),ap.rssi);color=0x4ade80;dot_col=0x4ade80;s_result=WIFI_IDLE;}
    else if(s_connecting){snprintf(name,sizeof name,"%s",sel_ssid);snprintf(detail,sizeof detail,"%s",wifi_word("正在连接…","CONNECTING…"));color=0xf5a623;dot_col=0xf5a623;}
    else if(s_result!=WIFI_IDLE){snprintf(name,sizeof name,"%s",sel_ssid);color=0xff5a67;dot_col=COL_RED;
        const char *message=s_result==WIFI_CONNECT_TIMEOUT?wifi_word("连接超时，点按重试","TIMED OUT · RETRY"):
            wifi_word("连接失败，点按重试","FAILED · TAP TO RETRY");
        if(s_result==WIFI_CONNECT_FAILED && s_disconnect_reason==WIFI_REASON_AUTH_FAIL)message=wifi_word("认证失败，点按修改密码","AUTH FAILED · EDIT");
        else if(s_result==WIFI_CONNECT_FAILED && s_disconnect_reason==WIFI_REASON_NO_AP_FOUND)message=wifi_word("未找到网络，点按重试","NOT FOUND · RETRY");
        snprintf(detail,sizeof detail,"%s",message);
    } else {wifi_config_t wc;
        if(esp_wifi_get_config(WIFI_IF_STA,&wc)==ESP_OK && wc.sta.ssid[0]){copy_ssid(name,wc.sta.ssid);snprintf(detail,sizeof detail,"%s",wifi_word("已保存 · 点按连接","SAVED · TAP TO JOIN"));color=0x9099ab;dot_col=0x9099ab;}
        else {snprintf(name,sizeof name,"%s",wifi_word("尚未连接","Not connected"));snprintf(detail,sizeof detail,"%s",wifi_word("选择下方网络","SELECT A NETWORK"));}
    }
    bool changed=strcmp(lv_label_get_text(g_ssid),name)!=0 || connected!=s_ui_connected;
    s_ui_connected=connected;
    if(changed){lv_label_set_text(g_ssid,name);if(s_have_scan)queue_rows();}
    if(strcmp(lv_label_get_text(g_detail),detail))lv_label_set_text(g_detail,detail);
    lv_color_t c=lv_color_hex(color);
    if(!lv_color_eq(lv_obj_get_style_text_color(g_detail,0),c))lv_obj_set_style_text_color(g_detail,c,0);
    apply_dot_color(dot_col);
    if(g_sig_hdr)ui_obj_set_hidden(g_sig_hdr,!s_wifi_on);
    update_power_ui();
    scan_state();
}
void wifi_service_set_enabled(bool on) {
    if(!s_inited)wifi_svc_init();
    s_wifi_on=on;
    if(on){s_suppress_rc=false;s_scan_canceled_conn=false;s_ignore_assoc_leave=false;s_result=WIFI_IDLE;s_disconnect_reason=0;s_last_bg_rc_ms=0;wifi_config_t wc;if(esp_wifi_get_config(WIFI_IF_STA,&wc)==ESP_OK && wc.sta.ssid[0])esp_wifi_connect();}
    else {s_scan_want=s_scanning=s_scan_done=s_connecting=false;s_scan_canceled_conn=false;s_suppress_rc=true;s_ignore_assoc_leave=false;s_got_ip=false;scan_ps_set(false);
        esp_wifi_scan_stop();esp_wifi_disconnect();close_dialog();if(g_list)lv_obj_clean(g_list);
    }
    update_power_ui();update_connection();scan_state();
}
bool wifi_service_enabled(void){return s_wifi_on;}
bool wifi_service_initialized(void){return s_inited;}
bool wifi_service_ready(void) { return wifi_ready_ap(NULL); }
static void wifi_power_cb(lv_event_t *e) {
    (void)e;bool on=!s_wifi_on;wifi_service_set_enabled(on);
    if(on)request_scan();else set_status(wifi_word("无线已关闭","RADIO OFF"),0x666e80);
}
static void wifi_scan_cb(lv_event_t *e){(void)e;request_scan();}
static void wifi_build(lv_obj_t *parent) {
    g_panel=control_surface(parent,0,0,466,466);launcher_set_title("WI-FI");
    // 方案 C（Swiss Mono）：纯黑无卡片排版 + 顶部遥测主视点 + 精密分段控条 + 极细分割线列表。
    g_scroll=control_surface(g_panel,0,92,466,302);
    ui_obj_set_scrollable(g_scroll,true);lv_obj_set_scroll_dir(g_scroll,LV_DIR_VER);
    ui_obj_set_scroll_chain_hor(g_scroll,false);ui_obj_set_scroll_chain_ver(g_scroll,false);
    ui_obj_set_scroll_elastic(g_scroll,false);ui_obj_set_scroll_momentum(g_scroll,true);
    lv_obj_set_scrollbar_mode(g_scroll,LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_flow(g_scroll,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(g_scroll,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_top(g_scroll,2,0);lv_obj_set_style_pad_bottom(g_scroll,28,0);
    lv_obj_set_style_pad_row(g_scroll,0,0);

    // 1. 纯文字遥测主视点（无方框边框，点击支持重连/改密）
    g_current=control_button(g_scroll,0,0,WIFI_COL_W,62,current_click,NULL);
    lv_obj_set_style_radius(g_current,16,0);
    lv_obj_set_style_bg_opa(g_current,LV_OPA_TRANSP,0);
    lv_obj_set_style_bg_opa(g_current,LV_OPA_COVER,LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(g_current,lv_color_hex(0x141820),LV_STATE_PRESSED);
    lv_obj_t *eyebrow=control_surface(g_current,4,2,WIFI_COL_W-8,24);
    ui_obj_set_clickable(eyebrow,false);ui_obj_set_event_bubble(eyebrow,true);
    lv_obj_set_flex_flow(eyebrow,LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(eyebrow,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(eyebrow,8,0);
    g_cur_dot=control_surface(eyebrow,0,0,7,7);
    lv_obj_set_style_radius(g_cur_dot,LV_RADIUS_CIRCLE,0);lv_obj_set_style_bg_opa(g_cur_dot,LV_OPA_COVER,0);
    lv_obj_set_style_bg_color(g_cur_dot,lv_color_hex(0x4b5263),0);ui_obj_set_clickable(g_cur_dot,false);
    g_detail=lv_label_create(eyebrow);
    lv_obj_set_style_text_font(g_detail,control_small_font(),0);
    lv_obj_set_style_text_color(g_detail,lv_color_hex(0x7e8799),0);
    lv_label_set_text(g_detail,"");lv_label_set_long_mode(g_detail,LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_max_width(g_detail,284,0);
    lv_obj_set_height(g_detail,control_small_font()->line_height);
    ui_obj_set_clickable(g_detail,false);ui_obj_set_gesture_bubble(g_detail,true);
    g_ssid=control_label(g_current,"",&font_location_24,6,28,WIFI_COL_W-12,CONTROL_WHITE);
    lv_obj_set_style_text_align(g_ssid,LV_TEXT_ALIGN_CENTER,0);

    // 2. 精密分段微控条（左：瑞士红电源开/关，右：扫描）
    lv_obj_t *rail=control_surface(g_scroll,0,0,270,50);
    lv_obj_set_style_margin_top(rail,4,0);lv_obj_set_style_margin_bottom(rail,10,0);
    lv_obj_set_style_radius(rail,25,0);
    lv_obj_set_style_bg_opa(rail,LV_OPA_COVER,0);lv_obj_set_style_bg_color(rail,lv_color_hex(0x111318),0);
    lv_obj_set_style_border_width(rail,1,0);lv_obj_set_style_border_color(rail,lv_color_hex(0x262c38),0);
    lv_obj_set_style_pad_all(rail,2,0);lv_obj_set_style_pad_column(rail,4,0);
    lv_obj_set_flex_flow(rail,LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(rail,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);

    g_pwr_btn=control_button(rail,0,0,136,44,wifi_power_cb,NULL);
    lv_obj_set_style_radius(g_pwr_btn,22,0);
    lv_obj_set_style_bg_color(g_pwr_btn,lv_color_hex(COL_RED),0);
    lv_obj_set_style_bg_color(g_pwr_btn,lv_color_hex(0xe5394c),LV_STATE_PRESSED);
    control_button_text(g_pwr_btn,wifi_word("无线 开","WIFI ON"));
    g_pwr_lbl=lv_obj_get_child(g_pwr_btn,0);
    lv_obj_set_style_text_font(g_pwr_lbl,control_small_font(),0);
    lv_obj_set_height(g_pwr_lbl,control_small_font()->line_height);lv_obj_center(g_pwr_lbl);

    g_scan=control_button(rail,0,0,124,44,wifi_scan_cb,NULL);
    lv_obj_set_style_radius(g_scan,22,0);
    lv_obj_set_style_bg_opa(g_scan,LV_OPA_TRANSP,0);
    lv_obj_set_style_bg_opa(g_scan,LV_OPA_COVER,LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(g_scan,lv_color_hex(0x1d222d),LV_STATE_PRESSED);
    control_button_text(g_scan,wifi_word("扫描","SCAN"));
    lv_obj_t *scan_lbl=lv_obj_get_child(g_scan,0);
    lv_obj_set_style_text_font(scan_lbl,control_small_font(),0);
    lv_obj_set_height(scan_lbl,control_small_font()->line_height);lv_obj_center(scan_lbl);

    // 3. 列表段头遥测栏（附近网络 · N   |   RSSI）
    lv_obj_t *bar=control_surface(g_scroll,0,0,WIFI_COL_W,24);ui_obj_set_clickable(bar,false);
    lv_obj_set_style_margin_bottom(bar,2,0);
    g_status=control_label(bar,wifi_word("附近网络","NEARBY"),control_small_font(),10,2,220,0x666e80);
    g_sig_hdr=control_label(bar,"RSSI",control_small_font(),WIFI_COL_W-80,2,70,0x464d5c);
    lv_obj_set_style_text_align(g_sig_hdr,LV_TEXT_ALIGN_RIGHT,0);

    // 4. 纯黑细分割线网络列表
    g_list=control_surface(g_scroll,0,0,WIFI_COL_W,LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(g_list,LV_FLEX_FLOW_COLUMN);lv_obj_set_style_pad_row(g_list,0,0);

    // 底部与顶部纯黑渐隐遮罩：滚动时文字顺滑淡入 AMOLED 纯黑，避免生硬腰斩。
    static lv_grad_dsc_t fade_top_grad, fade_bot_grad;
    static bool fade_ready;
    if(!fade_ready) {
        const lv_color_t blk[2]={lv_color_black(),lv_color_black()};
        const lv_opa_t top_opa[2]={LV_OPA_COVER,LV_OPA_TRANSP};
        const lv_opa_t bot_opa[2]={LV_OPA_TRANSP,LV_OPA_COVER};
        lv_grad_init_stops(&fade_top_grad,blk,top_opa,NULL,2);lv_grad_vertical_init(&fade_top_grad);
        lv_grad_init_stops(&fade_bot_grad,blk,bot_opa,NULL,2);lv_grad_vertical_init(&fade_bot_grad);
        fade_ready=true;
    }
    lv_obj_t *fade_top=control_surface(g_panel,72,92,322,12);
    ui_obj_set_clickable(fade_top,false);lv_obj_set_style_bg_opa(fade_top,LV_OPA_COVER,0);
    lv_obj_set_style_bg_grad(fade_top,&fade_top_grad,0);
    lv_obj_t *fade_bot=control_surface(g_panel,72,364,322,32);
    ui_obj_set_clickable(fade_bot,false);lv_obj_set_style_bg_opa(fade_bot,LV_OPA_COVER,0);
    lv_obj_set_style_bg_grad(fade_bot,&fade_bot_grad,0);

    lv_obj_add_event_cb(g_scroll,wifi_scrolled,LV_EVENT_SCROLL,NULL);
    lv_obj_add_event_cb(g_panel,wifi_scroll_draw,LV_EVENT_DRAW_POST,NULL);
}
static void wifi_enter(lv_obj_t *parent) {
    wifi_svc_init();s_have_scan=false;s_ui_connected=false;s_row_count=0;
    wifi_build(parent);
    s_ui_at=0;update_connection();if(s_wifi_on)request_scan();else set_status(wifi_word("无线已关闭","RADIO OFF"),0x666e80);
}
static void resume_saved_connection(void) {
    if(!s_wifi_on || s_suppress_rc || s_connecting || s_scan_want || s_scanning)return;
    wifi_config_t wc;
    if(!wifi_is_associated() && esp_wifi_get_config(WIFI_IF_STA,&wc)==ESP_OK && wc.sta.ssid[0]) {
        s_last_bg_rc_ms=now_ms();
        esp_wifi_connect();
    }
}
static void wifi_tick(void) {
    if(s_scan_want && !s_scanning) {
        scan_ps_set(true);
        wifi_scan_config_t sc={.show_hidden=true};
        esp_err_t err=esp_wifi_scan_start(&sc,false);
        if(err==ESP_OK){
            s_scanning=true;s_scan_want=false;s_scan_start_ms=now_ms();
        } else {
            ++s_scan_tries;
            if(s_scan_tries==1)ESP_LOGW(TAG,"scan start err=0x%x assoc=%d",(unsigned)err,(int)wifi_is_associated());
            if(err==ESP_ERR_WIFI_STATE && !wifi_is_associated() && !s_scan_canceled_conn) {
                s_suppress_rc=true;s_scan_canceled_conn=true;
                esp_wifi_disconnect();
            }
            int limit=(err==ESP_ERR_WIFI_STATE)?80:24;
            if(s_scan_tries>limit) {
                ESP_LOGW(TAG,"scan start gave up after %d tries (err=0x%x)",s_scan_tries,(unsigned)err);
                s_scan_want=false;scan_ps_set(false);scan_release_connect_guard();
                set_status(wifi_word("扫描失败，请重试","Scan failed, retry"),COL_RED);
                scan_state();resume_saved_connection();
            }
        }
    }
    if(s_scanning && s_scan_done) {
        s_scanning=s_scan_done=false;scan_ps_set(false);
        wifi_populate();scan_state();
        scan_release_connect_guard();resume_saved_connection();
    } else if(s_scanning && s_scan_start_ms && now_ms()-s_scan_start_ms>SCAN_TMO) {
        ESP_LOGW(TAG,"scan timed out after %u ms",(unsigned)(now_ms()-s_scan_start_ms));
        esp_wifi_scan_stop();esp_wifi_clear_ap_list();
        s_scanning=s_scan_done=false;scan_ps_set(false);scan_release_connect_guard();
        set_status(wifi_word("扫描失败，请重试","Scan failed, retry"),COL_RED);
        scan_state();resume_saved_connection();
    }
    if(s_connecting) {
        if(s_got_ip){s_connecting=false;s_result=WIFI_IDLE;update_connection();}
        else if(s_disconnected && now_ms()-connect_start>2000){s_connecting=false;s_result=WIFI_CONNECT_FAILED;update_connection();}
        else if(now_ms()-connect_start>CONNECT_TMO){s_connecting=false;s_result=WIFI_CONNECT_TIMEOUT;update_connection();}
    }
    if(!s_ui_at || now_ms()-s_ui_at>=1000){s_ui_at=now_ms();update_connection();}
}
static bool wifi_back(void){if(!dlg)return false;close_dialog();return true;}
static void wifi_exit(void) {
    bool interrupted_scan=s_scanning || s_scan_want;
    lv_async_call_cancel(render_rows,NULL);close_dialog();if(interrupted_scan){esp_wifi_scan_stop();esp_wifi_clear_ap_list();}
    s_scanning=s_scan_want=s_scan_done=false;scan_ps_set(false);scan_release_connect_guard();
    if(interrupted_scan)resume_saved_connection();
    g_panel=g_scroll=g_list=g_status=g_sig_hdr=g_pwr_btn=g_pwr_lbl=g_scan=g_current=g_cur_dot=g_ssid=g_detail=NULL;s_row_count=0;s_have_scan=false;
    // The service and saved credentials remain alive when leaving the page.
}
void wifi_service_start(void){wifi_svc_init();}
const app_t app_wifi={.name="WiFi",.color=COL_WIFI,.enter=wifi_enter,.tick=wifi_tick,.exit=wifi_exit,.back=wifi_back};

// 拍摄用RAM视图；不触发真实操作。/ RAM-only filming adapter; no real actions.
static char demo_wifi_previous_ssid[33];
static void demo_wifi_enter(lv_obj_t *parent,unsigned variant) {
    memcpy(demo_wifi_previous_ssid,sel_ssid,sizeof sel_ssid);
    wifi_build(parent);lv_label_set_text(g_ssid,"soRound Studio");
    lv_label_set_text(g_detail,wifi_word("已连接 · -48 dBm","CONNECTED · -48 dBm"));
    lv_obj_set_style_text_color(g_detail,lv_color_hex(0x4ade80),0);
    apply_dot_color(0x4ade80);
    set_status(wifi_word("附近网络 · 3","NEARBY · 3"),0x666e80);
    const char *names[]={"Studio Guest","Home 2.4G","soRound Lab"};
    const int8_t rssis[]={-48,-62,-78};
    for(unsigned i=0;i<3;++i) {
        char cap[48];
        snprintf(cap,sizeof cap,"%s · %d dBm",i==1?wifi_word("已保存","SAVED"):wifi_word("需要密码","WPA2"),rssis[i]);
        add_wifi_row(g_list,names[i],cap,i==1?0xff5a67:0x747d90,rssis[i],i==1,NULL,NULL);
    }
    if(variant)password_dialog_create(parent,"Studio Guest");
}
static void demo_wifi_exit(void){lv_async_call_cancel(render_rows,NULL);if(dlg){lv_obj_delete(dlg);dlg=NULL;pwd_ta=kb=pwd_hint=pwd_visibility=pwd_connect=NULL;}memcpy(sel_ssid,demo_wifi_previous_ssid,sizeof sel_ssid);g_panel=g_scroll=g_pwr_btn=g_pwr_lbl=g_current=g_cur_dot=g_ssid=g_detail=g_status=g_sig_hdr=g_scan=g_list=NULL;}
static bool demo_wifi_fullscreen(unsigned variant){return variant==1;}
const demo_page_t demo_wifi={.count=2,.enter=demo_wifi_enter,.exit=demo_wifi_exit,.fullscreen=demo_wifi_fullscreen};
