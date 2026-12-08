#include "merit_store.h"
#include "nvs.h"
#include "esp_log.h"
#ifdef ESP_PLATFORM
#include "ui_persistence.h"
#endif

static bool merit_nvs_write(const void *snapshot) {
    uint32_t count=*(const uint32_t *)snapshot;
    nvs_handle_t handle;esp_err_t err=nvs_open("merit",NVS_READWRITE,&handle);
    if(err==ESP_OK) {
        err=nvs_set_u32(handle,"count",count);
        if(err==ESP_OK)err=nvs_commit(handle);
        nvs_close(handle);
    }
    if(err!=ESP_OK)ESP_LOGW("merit","save failed: %d",err);
    return err==ESP_OK;
}
bool merit_load(uint32_t *out) {
    if(!out)return false;
#ifdef ESP_PLATFORM
    uint32_t pending=0;
    if(ui_persistence_pending(UI_STORE_MERIT,&pending,sizeof pending) && pending<=MERIT_MAX) {
        *out=pending;return true;
    }
#endif
    nvs_handle_t handle;uint32_t count=0;
    esp_err_t err=nvs_open("merit",NVS_READONLY,&handle);
    if(err==ESP_OK) {
        err=nvs_get_u32(handle,"count",&count);nvs_close(handle);
    }
    if(err==ESP_ERR_NVS_NOT_FOUND){*out=0;return true;}
    if(err!=ESP_OK || count>MERIT_MAX)return false;
    *out=count;return true;
}
bool merit_save(uint32_t count) {
    if(count>MERIT_MAX)return false;
#ifdef ESP_PLATFORM
    ui_persistence_save(UI_STORE_MERIT,&count,sizeof count,merit_nvs_write);
    return !ui_persistence_failed(UI_STORE_MERIT);
#else
    return merit_nvs_write(&count);
#endif
}
