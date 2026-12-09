#include "watchface_studio_draw.h"
#include <stdlib.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif

// 全部STUDIO编译单元共用一个有界工作区，避免深层对象绘制栈重复承载扫描数组。
// All STUDIO translation units share one bounded workspace instead of placing scan arrays on the deep object draw stack.
wfs_draw_scratch_t g_wfs_draw_scratch;
wfs_span_t g_wfs_spans[4];
_Static_assert(sizeof(g_wfs_spans)==40,"STUDIO span batching must stay bounded to 40 bytes");
_Static_assert(sizeof(g_wfs_draw_scratch)==2084,"STUDIO scratch must remain bounded to 2084 bytes");
static wfs_geometry_t *s_geometry;
static bool s_geometry_attempted;
wfs_geometry_t *wfs_geometry_cache(void) {
    // 不随时间变化的原始浮点路径只算一次；有界PSRAM缓存不存像素，也不影响采样精度。
    // Compute time-invariant float paths once; bounded PSRAM geometry stores no pixels and changes no sampling precision.
    if(!s_geometry_attempted){
        s_geometry_attempted=true;
#ifdef ESP_PLATFORM
        s_geometry=heap_caps_calloc(1,sizeof *s_geometry,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
#else
        s_geometry=calloc(1,sizeof *s_geometry);
#endif
    }
    return s_geometry;
}
void wfs_geometry_release(void) {
#ifdef ESP_PLATFORM
    heap_caps_free(s_geometry);
#else
    free(s_geometry);
#endif
    s_geometry=NULL;s_geometry_attempted=false;
}

static float wfs_glyph_advance(const lv_font_t *font,uint32_t code) {
    const lv_font_fmt_txt_dsc_t *format=font->dsc;
    for(unsigned i=0;i<format->cmap_num;i++) {
        const lv_font_fmt_txt_cmap_t *map=&format->cmaps[i];
        if(code<map->range_start||code>=map->range_start+map->range_length)continue;
        for(unsigned j=0;j<map->list_length;j++)
            if(map->unicode_list[j]==code-map->range_start)
                return format->glyph_dsc[map->glyph_id_start+j].adv_w/16.0f;
    }
    return 0;
}
static unsigned wfs_codepoint(const char *value,unsigned *bytes) {
    const unsigned char *p=(const unsigned char *)value;*bytes=1;
    if(p[0]<128)return p[0];
    if((p[0]&0xe0)==0xc0&&p[1]){*bytes=2;return ((p[0]&31u)<<6)|(p[1]&63u);}
    return 0;
}
void wfs_label_font(const wfs_draw_t *d,const char *value,float x,float baseline,const lv_font_t *font,uint32_t color,float spacing) {
    const lv_area_t *clip=&d->layer->_clip_area;
    int top=d->y+wfs_scaled(d,baseline)-font->line_height+font->base_line;
    if(top>clip->y2 || top+font->line_height-1<clip->y1)return;
    // SVG折叠连续空格；保留字体原始1/16px字宽，避免逐字整数进位拉宽时间。 / Match SVG whitespace and retain 1/16px advances instead of rounding each character.
    char normalized[96];unsigned length=0;bool space=false;
    for(const char *p=value;*p&&length+1<sizeof normalized;p++){if(*p==' '&&space)continue;normalized[length++]=*p;space=*p==' ';}normalized[length]=0;
    float scale=d->size/466.0f,gap=spacing*scale,total=0;
    for(unsigned i=0;i<length;){unsigned bytes;unsigned code=wfs_codepoint(normalized+i,&bytes);total+=wfs_glyph_advance(font,code)+gap;i+=bytes;}
    float left=d->x+x*scale-total*.5f,advance=0;
    for(unsigned i=0;i<length;){unsigned bytes;unsigned code=wfs_codepoint(normalized+i,&bytes);char glyph[3]={0};memcpy(glyph,normalized+i,bytes);
        int px=(int)lroundf(left+advance);lv_font_glyph_dsc_t metrics={0};
        // 用真实字形墨迹边界裁剪，保留原始字距；块外字符不申请绘制任务或复制文字。
        // Cull by actual glyph ink bounds without changing advances, avoiding tasks/text copies outside this tile.
        bool visible=true;
        if(lv_font_get_glyph_dsc(font,&metrics,code,0)){
            int ink_x=px+metrics.ofs_x,ink_y=top+font->line_height-font->base_line-metrics.box_h-metrics.ofs_y;
            visible=metrics.box_w && metrics.box_h && ink_x<=clip->x2 && ink_x+metrics.box_w-1>=clip->x1 && ink_y<=clip->y2 && ink_y+metrics.box_h-1>=clip->y1;
        }
        if(visible){
            lv_draw_label_dsc_t label;lv_draw_label_dsc_init(&label);label.font=font;label.text=glyph;label.text_local=1;label.color=lv_color_hex(color);
            lv_area_t area={px,top,px+font->line_height*2,top+font->line_height-1};lv_draw_label(d->layer,&label,&area);
        }
        advance+=wfs_glyph_advance(font,code)+gap;i+=bytes;
    }
}
void wfs_poly_opa(const wfs_draw_t *d,const wfs_point_t *points,int count,uint32_t color,float opacity) {
    // 仅466px正屏/233px预览：有界行缓冲和四次边缘采样，不申请全屏画布。 / Bound scratch space to the 466/233px surfaces; four edge samples, no full-frame canvas.
    if(count<3||count>96||d->size<1||d->size>466)return;
    float *px=g_wfs_draw_scratch.px,*py=g_wfs_draw_scratch.py;
    float top=466,bottom=0,min_x=466,max_x=0,scale=d->size/466.0f;
    for(int i=0;i<count;i++){px[i]=points[i].x*scale-.5f;py[i]=points[i].y*scale-.5f;top=fminf(top,py[i]);bottom=fmaxf(bottom,py[i]);min_x=fminf(min_x,px[i]);max_x=fmaxf(max_x,px[i]);}
    // 半像素覆盖率仍用四次采样；只清空/扫描图形与当前块相交的行列。
    // Keep four half-pixel coverage samples; clear/scan only rows/columns intersecting the shape and current tile.
    int clip_top=LV_MAX(0,d->layer->_clip_area.y1-d->y),clip_bottom=LV_MIN(d->size-1,d->layer->_clip_area.y2-d->y);
    int y_start=LV_MAX(clip_top,(int)floorf(top)),y_end=LV_MIN(clip_bottom,(int)ceilf(bottom));
    if(y_start>y_end)return;
    int left=LV_MAX(LV_MAX(0,d->layer->_clip_area.x1-d->x),(int)floorf(min_x)-1);
    int right=LV_MIN(LV_MIN(d->size-1,d->layer->_clip_area.x2-d->x),(int)ceilf(max_x)+1);
    if(left>right)return;
    float opacity_scale=fminf(1,fmaxf(0,opacity));
    wfs_spans_begin();
    lv_draw_rect_dsc_t rect;lv_draw_rect_dsc_init(&rect);rect.bg_color=lv_color_hex(color);
    float center=d->size*.5f-.5f,radius=232*scale,r2=radius*radius;
    // 只扫描当前DMA分块可见行，像素和覆盖率不变。 / Rasterize only the current DMA tile without changing pixel coverage.
    for(int y=y_start;y<=y_end;y++){
        uint16_t *coverage=g_wfs_draw_scratch.coverage;memset(coverage+left,0,(size_t)(right-left+1)*sizeof *coverage);
        for(int sample=0;sample<4;sample++){
            float sy=y-.375f+sample*.25f,dy=sy-center;if(fabsf(dy)>=radius)continue;
            float reach=sqrtf(r2-dy*dy),lo=center-reach,hi=center+reach;
            float *xs=g_wfs_draw_scratch.xs;int n=0;
            for(int i=0,j=count-1;i<count;j=i++)if((py[i]>sy)!=(py[j]>sy))xs[n++]=px[i]+(sy-py[i])*(px[j]-px[i])/(py[j]-py[i]);
            for(int i=1;i<n;i++){float x=xs[i];int j=i;while(j>0&&xs[j-1]>x){xs[j]=xs[j-1];j--;}xs[j]=x;}
            for(int i=0;i+1<n;i+=2){
                float a=fmaxf(lo,xs[i]),b=fminf(hi,xs[i+1]);if(a>=b)continue;
                int first=LV_MAX(left,(int)floorf(a+.5f)),last=LV_MIN(right,(int)floorf(b+.5f));
                if(first>last)continue;
                if(first==last){
                    float amount=fmaxf(0,fminf(b,first+.5f)-fmaxf(a,first-.5f));
                    coverage[first]+=(uint16_t)lroundf(amount*255);
                } else {
                    coverage[first]+=(uint16_t)lroundf(fmaxf(0,fminf(b,first+.5f)-fmaxf(a,first-.5f))*255);
                    for(int x=first+1;x<last;x++)coverage[x]+=255;
                    coverage[last]+=(uint16_t)lroundf(fmaxf(0,fminf(b,last+.5f)-fmaxf(a,last-.5f))*255);
                }
            }
        }
        for(int x=left;x<=right;){unsigned alpha=(coverage[x]+2u)/4u;if(!alpha){x++;continue;}int end=x;while(end<right&&(coverage[end+1]+2u)/4u==alpha)end++;
            wfs_span(d,&rect,x,end,y,(lv_opa_t)lroundf(LV_MIN(255u,alpha)*opacity_scale));x=end+1;}
    }
    wfs_spans_end(d,&rect);
}
void wfs_bar_opa(const wfs_draw_t *d,float x1,float y1,float x2,float y2,float width,uint32_t color,float opacity) {
    if(width<=0)return;
    float scale=d->size/466.0f,pad=(width*.5f)*scale+2.0f;
    const lv_area_t *clip=&d->layer->_clip_area;
    float min_x=d->x+fminf(x1,x2)*scale-pad,max_x=d->x+fmaxf(x1,x2)*scale+pad;
    float min_y=d->y+fminf(y1,y2)*scale-pad,max_y=d->y+fmaxf(y1,y2)*scale+pad;
    if(max_x<clip->x1 || min_x>clip->x2 || max_y<clip->y1 || min_y>clip->y2)return;
    float dx=x2-x1,dy=y2-y1,length=hypotf(dx,dy);if(length<.0001f)return;
    float nx=-dy/length*width*.5f,ny=dx/length*width*.5f;
    const wfs_point_t points[]={{x1+nx,y1+ny},{x2+nx,y2+ny},{x2-nx,y2-ny},{x1-nx,y1-ny}};
    wfs_poly_opa(d,points,4,color,opacity);
}
void wfs_line_opa(const wfs_draw_t *d,float x1,float y1,float x2,float y2,float width,uint32_t color,float opacity) {
    if(width<=0)return;
    float scale=d->size/466.0f,pad=(width*.5f)*scale+2.0f;
    const lv_area_t *clip=&d->layer->_clip_area;
    float min_x=d->x+fminf(x1,x2)*scale-pad,max_x=d->x+fmaxf(x1,x2)*scale+pad;
    float min_y=d->y+fminf(y1,y2)*scale-pad,max_y=d->y+fmaxf(y1,y2)*scale+pad;
    if(max_x<clip->x1 || min_x>clip->x2 || max_y<clip->y1 || min_y>clip->y2)return;
    wfs_bar_opa(d,x1,y1,x2,y2,width,color,opacity);
    // 圆端只影响端点；亚像素描边主体交给采样多边形。 / Rounded caps affect endpoints only; sampled polygons retain fractional stroke widths.
    wfs_ring_opa(d,x1,y1,width*.5f,0,color,opacity,true);wfs_ring_opa(d,x2,y2,width*.5f,0,color,opacity,true);
}
void wfs_ring_opa(const wfs_draw_t *d,float x,float y,float radius,float width,uint32_t color,float opacity,bool fill) {
    if(d->size<1||d->size>466||radius<=0)return;
    // SVG坐标位于像素边界，亚像素细线/小圆按真实覆盖率栅格化。 / SVG coordinates lie on pixel edges; retain true coverage for fractional strokes and discs.
    float scale=d->size/466.0f,cx=x*scale,cy=y*scale,outer=(radius+(fill?0:width*.5f))*scale,inner=fill?0:fmaxf(0,(radius-width*.5f)*scale),clip=d->size*.5f,clip_r=232*scale;
    int clip_top=LV_MAX(0,d->layer->_clip_area.y1-d->y),clip_bottom=LV_MIN(d->size-1,d->layer->_clip_area.y2-d->y);
    int y_start=LV_MAX(clip_top,(int)floorf(cy-outer)),y_end=LV_MIN(clip_bottom,(int)ceilf(cy+outer));
    if(y_start>y_end)return;
    int left=LV_MAX(LV_MAX(0,d->layer->_clip_area.x1-d->x),(int)floorf(cx-outer)-1);
    int right=LV_MIN(LV_MIN(d->size-1,d->layer->_clip_area.x2-d->x),(int)ceilf(cx+outer)+1);
    if(left>right)return;
    float opacity_scale=fminf(1,fmaxf(0,opacity));
    float outer2=outer*outer,inner2=inner*inner,clip_r2=clip_r*clip_r;
    wfs_spans_begin();
    lv_draw_rect_dsc_t rect;lv_draw_rect_dsc_init(&rect);rect.bg_color=lv_color_hex(color);
    for(int row=y_start;row<=y_end;row++){
        uint16_t *coverage=g_wfs_draw_scratch.coverage;memset(coverage+left,0,(size_t)(right-left+1)*sizeof *coverage);
        for(int sample=0;sample<4;sample++){
            float sy=row+.125f+sample*.25f,dy=sy-cy,clip_dy=sy-clip;if(fabsf(dy)>=outer||fabsf(clip_dy)>=clip_r)continue;
            float reach=sqrtf(outer2-dy*dy),clip_reach=sqrtf(clip_r2-clip_dy*clip_dy),lo=fmaxf(cx-reach,clip-clip_reach),hi=fminf(cx+reach,clip+clip_reach);
            if(inner>0&&fabsf(dy)<inner){float hole=sqrtf(inner2-dy*dy);wfs_cov_span(coverage,left,right,lo,fminf(hi,cx-hole));wfs_cov_span(coverage,left,right,fmaxf(lo,cx+hole),hi);}
            else wfs_cov_span(coverage,left,right,lo,hi);
        }
        for(int col=left;col<=right;){unsigned alpha=(coverage[col]+2u)/4u;if(!alpha){col++;continue;}int end=col;while(end<right&&(coverage[end+1]+2u)/4u==alpha)end++;
            wfs_span(d,&rect,col,end,row,(lv_opa_t)lroundf(LV_MIN(255u,alpha)*opacity_scale));col=end+1;}
    }
    wfs_spans_end(d,&rect);
}
static wfs_point_t s_wfs_arc_points[96];
void wfs_arc(const wfs_draw_t *d,float x,float y,float radius,float start,float end,float width,uint32_t color) {
    if(end<=start)return;
    if(end-start>=360){wfs_circle(d,x,y,radius,width,color);return;}
    float scale=d->size/466.0f,outer=(radius+width*.5f)*scale+2.0f;
    float cx=d->x+x*scale,cy=d->y+y*scale;
    const lv_area_t *clip=&d->layer->_clip_area;
    if(cx+outer<clip->x1 || cx-outer>clip->x2 || cy+outer<clip->y1 || cy-outer>clip->y2)return;
    // SVG圆弧描边以路径为中心；顶点表移出栈区避免深层绘制爆 taskLVGL 栈。
    // Center strokes on the SVG path; keep vertex scratch off-stack to protect taskLVGL stack headroom.
    int steps=LV_CLAMP(1,(int)ceilf((end-start)/2),46),count=0;
    for(int side=0;side<2;side++)for(int j=0;j<=steps;j++){
        int i=side?steps-j:j;float angle=(start+(end-start)*i/steps)*0.017453292519943295f,r=radius+(side?-.5f:.5f)*width;
        s_wfs_arc_points[count++]=(wfs_point_t){x+cosf(angle)*r,y+sinf(angle)*r};
    }
    wfs_poly(d,s_wfs_arc_points,count,color);
}
