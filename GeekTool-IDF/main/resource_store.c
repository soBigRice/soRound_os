#include "resource_store.h"
#include "esp_vfs_fat.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#ifdef ESP_PLATFORM
#include "freertos/task.h"
#else
#include <sched.h>
#endif

static const char *TAG = "resources";
static portMUX_TYPE s_init_mux = portMUX_INITIALIZER_UNLOCKED;
static StaticSemaphore_t s_mount_storage;
static SemaphoreHandle_t s_mount_mutex;
static bool s_creating;
static bool s_mounted;

static SemaphoreHandle_t ensure_mutex(void) {
    for (;;) {
        portENTER_CRITICAL(&s_init_mux);
        SemaphoreHandle_t mutex = s_mount_mutex;
        bool create = !mutex && !s_creating;
        if (create) s_creating = true;
        portEXIT_CRITICAL(&s_init_mux);
        if (mutex) return mutex;
        if (create) {
            // FreeRTOS 互斥锁创建必须在自旋临界区外执行，避免嵌套关中断。
            mutex = xSemaphoreCreateMutexStatic(&s_mount_storage);
            portENTER_CRITICAL(&s_init_mux);
            s_mount_mutex = mutex;
            s_creating = false;
            portEXIT_CRITICAL(&s_init_mux);
            return mutex;
        }
#ifdef ESP_PLATFORM
        taskYIELD();
#else
        sched_yield();
#endif
    }
}

void resource_store_init(void) {
    (void)ensure_mutex();
}

bool resource_store_mount(void) {
    SemaphoreHandle_t mutex = ensure_mutex();
    if(!mutex||xSemaphoreTake(mutex,pdMS_TO_TICKS(2000))!=pdTRUE)return false;
    if(!s_mounted) {
        const esp_vfs_fat_mount_config_t config={.max_files=2,.format_if_mount_failed=false};
        esp_err_t error=esp_vfs_fat_spiflash_mount_ro("/img","storage",&config);
        if(error==ESP_OK)s_mounted=true;
        else ESP_LOGW(TAG,"FAT mount(ro) failed: %s",esp_err_to_name(error));
    }
    bool mounted=s_mounted;
    xSemaphoreGive(mutex);
    return mounted;
}
