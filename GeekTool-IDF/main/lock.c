// 锁屏控制:BOOT 短按=锁/解切换,长按 2 秒=关机;PWR 短按供计时 App 使用。
// 锁屏后放电超时熄屏、充电常显(M3b)。实体键由 buttons.c 统一轮询。
#include "lock.h"
#include "identity_ui.h"
#include "watchface.h"
#include "display.h"
#include "power.h"
#include "settings.h"
#include "app.h"
#include "buttons.h"
#ifdef ESP_PLATFORM
#include "imu.h"
#endif

#define AOD_MS     12000   // 空闲进入低功耗"平静"态(变暗 + 停止闪烁 + 按分钟刷新)
#define SLEEP_MS   30000   // 仅"自动熄屏"模式:空闲再久则熄屏
#define BR_DIM     0x20    // 平静态亮度

static bool s_locked = false;
typedef enum { SCR_FULL, SCR_CALM, SCR_OFF } scr_t;
static scr_t s_scr = SCR_FULL;
static lv_timer_t *s_button_timer, *s_power_timer;

static void set_screen(scr_t s) {
    if (s == s_scr) return;
    s_scr = s;
    switch (s) {
        // FULL=全亮活动态(表盘正常闪/秒点);CALM=变暗 + AOD(停闪、只按分钟刷新);
        // OFF=熄屏 + 停表盘刷新(不再重画/推屏 → CPU 长空闲,配合 tickless 进浅睡)
        case SCR_FULL: watchface_set_sleep(false); watchface_set_aod(false); display_sleep(false); display_set_brightness(settings_brightness()); break;
        case SCR_CALM: watchface_set_sleep(false); watchface_set_aod(true);  display_sleep(false); display_set_brightness(BR_DIM);                break;
        case SCR_OFF:  display_set_brightness(0); display_sleep(true); watchface_set_sleep(true);                                                 break;
    }
#ifdef ESP_PLATFORM
    bool off = (s == SCR_OFF);
    imu_set_sleep(off);
    launcher_set_screen_off(off);
    if (s_power_timer)  lv_timer_set_period(s_power_timer,  off ? 2000 : 300);
    if (s_button_timer) lv_timer_set_period(s_button_timer, off ? 50   : 20);
#endif
}

void lock_set(bool locked) {
    buttons_reset_control();
    s_locked = locked;
    set_screen(SCR_FULL);
    lv_display_trigger_activity(NULL);    // 重置空闲计时
    if (locked) watchface_show();
    else        watchface_hide();
}

bool lock_is_locked(void) { return s_locked; }

// 解锁用 BOOT 短按(button_cb),表盘上滑不再解锁 —— 避免看表盘时误触解锁。

/* 省电:仅锁屏时按空闲超时进入平静/熄屏;触摸/按键唤醒。
   空闲即进入"平静"(变暗+停闪+按分钟刷新),无论充放电都生效(插着 USB 也能看到变暗)。
   仅"自动熄屏"模式且在放电时,空闲更久才真正熄屏;充电时当桌面钟常显不熄。 */
static void powersave_cb(lv_timer_t *t) {
    if(identity_boot_active()){set_screen(SCR_FULL);return;}
    if (!s_locked) { set_screen(SCR_FULL); return; }
    uint32_t idle = lv_display_get_inactive_time(NULL);
    if (idle <= AOD_MS) { set_screen(SCR_FULL); return; }       // 刚操作过 → 全亮活动态

    int soc; pwr_state_t st = PWR_UNKNOWN;
    bool discharging = power_read(&soc, &st) && (st == PWR_DISCHARGING);
    if (idle > SLEEP_MS && settings_idle_mode() == IDLE_OFF && discharging)
        set_screen(SCR_OFF);
    else
        set_screen(SCR_CALM);
}

/* BOOT 全局锁屏/关机;PWR 只有在 App 可见时发布控制事件。 */
static void button_cb(lv_timer_t *t) {
    (void)t;
    button_event_t ev = buttons_poll(launcher_app_visible());
    if (ev == BUTTON_SHORT && !identity_boot_active()) {
        if(launcher_demo_active())go_home();else lock_set(!s_locked);
    }
    else if (ev == BUTTON_LONG) {
#ifdef ESP_PLATFORM
        if (!identity_boot_active()) go_home();
#endif
        power_off();
    }
}

bool lock_init(void) {
    watchface_init();
    // 不再挂上滑解锁手势;解锁用 BOOT 短按(见 button_cb)

    buttons_init();
    s_button_timer=lv_timer_create(button_cb,20,NULL);
    s_power_timer=lv_timer_create(powersave_cb,300,NULL);
    return s_button_timer && s_power_timer;
}
