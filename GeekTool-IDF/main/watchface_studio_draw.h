#pragma once
#include "watchface_ui.h"
#include "tools_ui.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

// 新系列只共享绘制原语，旧21款的绘制路径保持原样。 / Share primitives only for STUDIO; leave the original 21 renderers intact.
typedef struct {lv_layer_t *layer;int x,y,size;bool preview;} wfs_draw_t;
typedef struct {float x,y;} wfs_point_t;
typedef struct {
    wfs_point_t iris[8][36],growth[12][121];
    uint16_t iris_ready,growth_ready;
} wfs_geometry_t;
wfs_geometry_t *wfs_geometry_cache(void);
void wfs_geometry_release(void);
typedef struct {
    float px[96],py[96],xs[96];
    uint16_t coverage[466];
} wfs_draw_scratch_t;
// 工作区只在唯一taskLVGL线程的非重入STUDIO绘制中借用；同步软件后端不会回调STUDIO。
// Borrow this workspace only during non-reentrant STUDIO drawing on taskLVGL; the synchronous software backend never calls STUDIO.
extern wfs_draw_scratch_t g_wfs_draw_scratch;
typedef struct {int16_t x1,x2,y1,y2;lv_opa_t opacity;} wfs_span_t;
extern wfs_span_t g_wfs_spans[4];
static inline void wfs_spans_begin(void){for(unsigned i=0;i<4;i++)g_wfs_spans[i].y2=-1;}
static inline void wfs_span_flush(const wfs_draw_t *d,lv_draw_rect_dsc_t *rect,wfs_span_t *span){
    if(span->y2<0)return;
    rect->bg_opa=span->opacity;lv_area_t area={d->x+span->x1,d->y+span->y1,d->x+span->x2,d->y+span->y2};lv_draw_rect(d->layer,rect,&area);span->y2=-1;
}
static inline void wfs_span(const wfs_draw_t *d,lv_draw_rect_dsc_t *rect,int x1,int x2,int y,lv_opa_t opacity){
    if(!opacity)return;
    unsigned oldest=0;
    for(unsigned i=0;i<4;i++){
        wfs_span_t *span=&g_wfs_spans[i];
        if(span->y2>=0 && span->y2==y-1 && span->x1==x1 && span->x2==x2 && span->opacity==opacity){span->y2=(int16_t)y;return;}
        if(span->y2<g_wfs_spans[oldest].y2)oldest=i;
    }
    // 同一原语内互不相交的等色行可合并为矩形；四个槽满时先提交最旧项，不改变叠层顺序。
    // Merge disjoint equal-color rows within one primitive; flush the oldest of four bounded slots without reordering primitives.
    wfs_span_t *span=&g_wfs_spans[oldest];wfs_span_flush(d,rect,span);
    *span=(wfs_span_t){(int16_t)x1,(int16_t)x2,(int16_t)y,(int16_t)y,opacity};
}
static inline void wfs_spans_end(const wfs_draw_t *d,lv_draw_rect_dsc_t *rect){for(unsigned i=0;i<4;i++)wfs_span_flush(d,rect,&g_wfs_spans[i]);}
static inline void wfs_cov_span(uint16_t *coverage,int left,int right,float a,float b) {
    if(a>=b)return;
    int first=LV_MAX(left,(int)floorf(a)),last=LV_MIN(right,(int)floorf(b));
    if(first>last)return;
    if(first==last){
        coverage[first]+=(uint16_t)lroundf(fmaxf(0,fminf(b,first+1.0f)-fmaxf(a,(float)first))*255);
    } else {
        coverage[first]+=(uint16_t)lroundf(fmaxf(0,fminf(b,first+1.0f)-fmaxf(a,(float)first))*255);
        for(int x=first+1;x<last;x++)coverage[x]+=255;
        coverage[last]+=(uint16_t)lroundf(fmaxf(0,fminf(b,last+1.0f)-fmaxf(a,(float)last))*255);
    }
}
#include "watchface_studio_fonts.h"
// 大型栅格化/文字函数落在 watchface_studio_draw.c 单一编译单元，避免 7 个 STUDIO 文件重复展开撑爆 I-Cache。
void wfs_bar_opa(const wfs_draw_t *d,float x1,float y1,float x2,float y2,float width,uint32_t color,float opacity);
void wfs_line_opa(const wfs_draw_t *d,float x1,float y1,float x2,float y2,float width,uint32_t color,float opacity);
void wfs_ring_opa(const wfs_draw_t *d,float x,float y,float radius,float width,uint32_t color,float opacity,bool fill);
void wfs_poly_opa(const wfs_draw_t *d,const wfs_point_t *points,int count,uint32_t color,float opacity);
void wfs_arc(const wfs_draw_t *d,float x,float y,float radius,float start,float end,float width,uint32_t color);
void wfs_label_font(const wfs_draw_t *d,const char *value,float x,float baseline,const lv_font_t *font,uint32_t color,float spacing);
static inline void wfs_poly(const wfs_draw_t *d,const wfs_point_t *points,int count,uint32_t color){wfs_poly_opa(d,points,count,color,1);}
static inline wfs_draw_t wfs_make(lv_layer_t *layer,const lv_area_t *area,bool preview){return (wfs_draw_t){layer,area->x1,area->y1,lv_area_get_width(area),preview};}
static inline int wfs_scaled(const wfs_draw_t *d,float value){return (int)lroundf(value*d->size/466.0f);}
static inline void wfs_disc(const wfs_draw_t *d,float x,float y,float radius,uint32_t color){wfs_ring_opa(d,x,y,radius,0,color,1,true);}
static inline void wfs_circle(const wfs_draw_t *d,float x,float y,float radius,float width,uint32_t color){wfs_ring_opa(d,x,y,radius,width,color,1,false);}
static inline bool wfs_clip_line(float *x1,float *y1,float *x2,float *y2,float width){
    float dx=*x2-*x1,dy=*y2-*y1,px=*x1-233,py=*y1-233,r=232-width*.5f;
    float a=dx*dx+dy*dy;if(a<.0001f)return px*px+py*py<=r*r;
    float b=2*(px*dx+py*dy),c=px*px+py*py-r*r,disc=b*b-4*a*c;if(disc<0)return false;
    float lo=fmaxf(0,(-b-sqrtf(disc))/(2*a)),hi=fminf(1,(-b+sqrtf(disc))/(2*a));if(lo>hi)return false;
    float x=*x1,y=*y1;*x1=x+dx*lo;*y1=y+dy*lo;*x2=x+dx*hi;*y2=y+dy*hi;return true;
}
static inline void wfs_line(const wfs_draw_t *d,float x1,float y1,float x2,float y2,float width,uint32_t color){wfs_line_opa(d,x1,y1,x2,y2,width,color,1);}
static inline void wfs_bar(const wfs_draw_t *d,float x1,float y1,float x2,float y2,float width,uint32_t color){wfs_bar_opa(d,x1,y1,x2,y2,width,color,1);}
static inline void wfs_rect(const wfs_draw_t *d,float x,float y,float width,float height,float radius,uint32_t color){
    lv_area_t area={d->x+wfs_scaled(d,x),d->y+wfs_scaled(d,y),d->x+wfs_scaled(d,x+width)-1,d->y+wfs_scaled(d,y+height)-1};
    const lv_area_t *clip=&d->layer->_clip_area;
    if(area.x2<clip->x1 || area.x1>clip->x2 || area.y2<clip->y1 || area.y1>clip->y2)return;
    lv_draw_rect_dsc_t rect;lv_draw_rect_dsc_init(&rect);rect.bg_color=lv_color_hex(color);rect.radius=wfs_scaled(d,radius);
    lv_draw_rect(d->layer,&rect,&area);
}
static inline void wfs_rect_opa(const wfs_draw_t *d,float x,float y,float width,float height,float radius,uint32_t color,float opacity){
    lv_area_t area={d->x+wfs_scaled(d,x),d->y+wfs_scaled(d,y),d->x+wfs_scaled(d,x+width)-1,d->y+wfs_scaled(d,y+height)-1};
    const lv_area_t *clip=&d->layer->_clip_area;
    if(area.x2<clip->x1 || area.x1>clip->x2 || area.y2<clip->y1 || area.y1>clip->y2)return;
    lv_draw_rect_dsc_t rect;lv_draw_rect_dsc_init(&rect);rect.bg_color=lv_color_hex(color);rect.bg_opa=(lv_opa_t)lroundf(fminf(1,fmaxf(0,opacity))*255);rect.radius=wfs_scaled(d,radius);
    lv_draw_rect(d->layer,&rect,&area);
}
static inline const lv_font_t *wfs_font(const wfs_draw_t *d,int size,bool heavy){return wfs_studio_font(size,d->preview,heavy);}
// 显式字体入口复用同一字形定位；旧调用仍解析原字库，像素契约保持。
// Explicit fonts share glyph placement; existing callers still resolve their original fonts and pixel contract.
static inline void wfs_label(const wfs_draw_t *d,const char *value,float x,float baseline,int size,uint32_t color,float spacing,bool heavy){wfs_label_font(d,value,x,baseline,wfs_font(d,size,heavy),color,spacing);}
static inline void wfs_text(const wfs_draw_t *d,const char *value,float x,float baseline,int size,uint32_t color,float spacing){wfs_label(d,value,x,baseline,size,color,spacing,false);}
static inline void wfs_heavy_text(const wfs_draw_t *d,const char *value,float x,float baseline,int size,uint32_t color,float spacing){wfs_label(d,value,x,baseline,size,color,spacing,true);}
static inline void wfs_time(const watchface_data_t *data,char *buffer,size_t size){snprintf(buffer,size,"%02d:%02d",data->time.tm_hour,data->time.tm_min);}
static inline void wfs_date(const watchface_data_t *data,char *buffer,size_t size){
    static const char *const days[]={"SUN","MON","TUE","WED","THU","FRI","SAT"};
    snprintf(buffer,size,"%s %02d / %02d",days[LV_CLAMP(0,data->time.tm_wday,6)],data->time.tm_mon+1,data->time.tm_mday);
}
static inline void wfs_aod(const wfs_draw_t *d,const watchface_data_t *data,const char *name){
    static const char *const months[]={"JAN","FEB","MAR","APR","MAY","JUN","JUL","AUG","SEP","OCT","NOV","DEC"};
    char value[32];wfs_text(d,name,233,174,13,0x4f554b,3);wfs_time(data,value,sizeof value);wfs_text(d,value,233,265,86,0x9a9d91,0);
    wfs_line(d,183,294,283,294,1,0x373c33);snprintf(value,sizeof value,"%02d %s",data->time.tm_mday,months[LV_CLAMP(0,data->time.tm_mon,11)]);wfs_text(d,value,233,323,15,0x60685c,0);
}
