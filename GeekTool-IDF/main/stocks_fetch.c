#include "stocks_fetch.h"
#include "network_http.h"
#include "wifi_service.h"
#include "esp_crt_bundle.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#ifdef ESP_PLATFORM
#include "freertos/semphr.h"
#include "esp_heap_caps.h"
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BATCH_BUDGET_US (24LL*1000*1000)
static portMUX_TYPE mux=portMUX_INITIALIZER_UNLOCKED;
#ifdef ESP_PLATFORM
static StaticSemaphore_t s_batch_buf;
static SemaphoreHandle_t s_batch_mux;
static inline void batch_lock(void) {
    if(!s_batch_mux) {
        SemaphoreHandle_t m=xSemaphoreCreateMutexStatic(&s_batch_buf);
        portENTER_CRITICAL(&mux);
        if(!s_batch_mux)s_batch_mux=m;
        portEXIT_CRITICAL(&mux);
    }
    xSemaphoreTake(s_batch_mux,portMAX_DELAY);
}
static inline void batch_unlock(void){xSemaphoreGive(s_batch_mux);}
#else
static inline void batch_lock(void){portENTER_CRITICAL(&mux);}
static inline void batch_unlock(void){portEXIT_CRITICAL(&mux);}
#endif
static uint32_t generation,request;
static bool alive;
static stock_batch_t batch;

static bool active(void *arg) {
    portENTER_CRITICAL(&mux);
    bool current=*(const uint32_t *)arg==generation;
    portEXIT_CRITICAL(&mux);
    return current;
}
static void publish(uint32_t ticket,unsigned index,stock_fetch_state_t state,const stock_quote_t *quote) {
    batch_lock();
    portENTER_CRITICAL(&mux);
    bool current=ticket==generation;
    portEXIT_CRITICAL(&mux);
    if(current) {
        if(quote)batch.quotes[index]=*quote;
        batch.states[index]=state;
        ++batch.revision;
    }
    batch_unlock();
}
static void fetch(void *arg) {
    (void)arg;
    stock_list_t list;
    batch_lock();
    portENTER_CRITICAL(&mux);
    uint32_t ticket=request;
    portEXIT_CRITICAL(&mux);
    list=batch.list;
    batch_unlock();
    int64_t deadline=esp_timer_get_time()+BATCH_BUDGET_US;
    // 复用PSRAM优先的正文缓冲，单worker避免并发TLS挤占内部堆。
    // Reuse one PSRAM-preferred response buffer; a single worker bounds TLS heap pressure.
#ifdef ESP_PLATFORM
    char *body=heap_caps_malloc(STOCK_HTTP_BYTES,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!body)body=malloc(STOCK_HTTP_BYTES);
#else
    char *body=malloc(STOCK_HTTP_BYTES);
#endif
    for(unsigned i=0;i<list.count;++i) {
        if(!active(&ticket))break;
        int64_t left=(deadline-esp_timer_get_time())/1000;
        bool online=wifi_service_ready();
        if(!body || !online || left<=0) {
            for(unsigned j=i;j<list.count;++j)publish(ticket,j,online?STOCK_FAILED:STOCK_OFFLINE,NULL);
            break;
        }
        char url[160];
        snprintf(url,sizeof url,"https://web.ifzq.gtimg.cn/appstock/app/minute/query?code=%s",list.symbols[i]);
        int budget=(int)(left<8000?left:8000);
        esp_http_client_config_t config={.url=url,.crt_bundle_attach=esp_crt_bundle_attach,
            .timeout_ms=budget<6000?budget:6000,.buffer_size=1024,.buffer_size_tx=512,.disable_auto_redirect=true};
        network_http_result_t fetched=network_http_get("stocks",&config,body,STOCK_HTTP_BYTES,budget,active,&ticket);
        stock_quote_t quote={0};
        bool valid=fetched.stage==NET_HTTP_OK && stock_quote_parse(body,fetched.bytes,list.symbols[i],&quote);
        if(!active(&ticket))break;
        stock_fetch_state_t state=valid?STOCK_READY:fetched.stage==NET_HTTP_OFFLINE?STOCK_OFFLINE:STOCK_FAILED;
        publish(ticket,i,state,valid?&quote:NULL);
    }
    free(body);
    batch_lock();
    portENTER_CRITICAL(&mux);
    bool current=ticket==generation;
    portEXIT_CRITICAL(&mux);
    if(current) {
        batch.complete=true;
        ++batch.revision;
    }
    batch_unlock();
    portENTER_CRITICAL(&mux);
    alive=false;
    portEXIT_CRITICAL(&mux);
    // 数量可用于诊断，不输出自选代码或正文。/ Log counts without watchlist symbols or bodies.
    ESP_LOGI("stocks","watchlist worker finished total=%u",list.count);
    vTaskDelete(NULL);
}
stock_fetch_state_t stocks_fetch_begin(const stock_list_t *list,uint32_t *token) {
    if(!list || !token || !list->count || list->count>STOCK_LIST_MAX)return STOCK_FAILED;
    stock_list_t normalized={.count=list->count};
    for(unsigned i=0;i<list->count;++i) {
        if(!memchr(list->symbols[i],0,STOCK_SYMBOL_BYTES) || !stock_symbol_normalize(list->symbols[i],normalized.symbols[i]))return STOCK_FAILED;
        for(unsigned j=0;j<i;++j)if(!strcmp(normalized.symbols[i],normalized.symbols[j]))return STOCK_FAILED;
    }
    if(!wifi_service_ready())return STOCK_OFFLINE;
    batch_lock();
    portENTER_CRITICAL(&mux);
    if(alive) {
        portEXIT_CRITICAL(&mux);
        batch_unlock();
        return STOCK_BUSY;
    }
    *token=++generation;
    request=generation;
    alive=true;
    portEXIT_CRITICAL(&mux);
    batch=(stock_batch_t){.list=normalized,.revision=1};
    for(unsigned i=0;i<list->count;++i)batch.states[i]=STOCK_LOADING;
    batch_unlock();
#ifdef ESP_PLATFORM
    if(xTaskCreatePinnedToCore(fetch,"stocks",8192,NULL,2,NULL,0)!=pdPASS) {
#else
    if(xTaskCreate(fetch,"stocks",8192,NULL,5,NULL)!=pdPASS) {
#endif
        portENTER_CRITICAL(&mux);
        alive=false;
        portEXIT_CRITICAL(&mux);
        return STOCK_FAILED;
    }
    return STOCK_LOADING;
}
bool stocks_fetch_poll(uint32_t token,stock_batch_t *out) {
    if(!out)return false;
    batch_lock();
    portENTER_CRITICAL(&mux);
    bool current=token==generation;
    portEXIT_CRITICAL(&mux);
    if(current)*out=batch;
    batch_unlock();
    return current;
}
void stocks_fetch_cancel(void) {
    portENTER_CRITICAL(&mux);
    ++generation;
    portEXIT_CRITICAL(&mux);
}
