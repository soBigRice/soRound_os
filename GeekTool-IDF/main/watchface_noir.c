#include "watchface_noir.h"
#include "watchface_studio_draw.h"
#include "watchface_type_fonts.h"
#include <stdlib.h>

#define NOIR_TAU 6.2831853071795864769f
#define NOIR_DEG 0.017453292519943295f
#define NOIR_RED 0xe53935
#define NOIR_IVORY 0xf5f5f2
#define NOIR_AMBER 0xf59e0b
#define NOIR_GOLD 0xd4b88c
#define NOIR_GREEN 0x30d158

static const char *const k_days[]={"SUN","MON","TUE","WED","THU","FRI","SAT"};
static const char *const k_months[]={"JAN","FEB","MAR","APR","MAY","JUN","JUL","AUG","SEP","OCT","NOV","DEC"};

static wfs_point_t noir_polar(float cx,float cy,float r,float turn)
{
    float a=turn*NOIR_TAU;
    return (wfs_point_t){cx+sinf(a)*r,cy-cosf(a)*r};
}

static wfs_point_t noir_deg_pt(float cx,float cy,float r,float deg)
{
    float a=deg*NOIR_DEG;
    return (wfs_point_t){cx+cosf(a)*r,cy+sinf(a)*r};
}

static void noir_arc_cap(const wfs_draw_t *d,float cx,float cy,float r,float start_deg,float end_deg,float w,uint32_t col)
{
    if(end_deg<=start_deg)return;
    wfs_arc(d,cx,cy,r,start_deg,end_deg,w,col);
    wfs_point_t p0=noir_deg_pt(cx,cy,r,start_deg),p1=noir_deg_pt(cx,cy,r,end_deg);
    wfs_disc(d,p0.x,p0.y,w*.5f,col);
    wfs_disc(d,p1.x,p1.y,w*.5f,col);
}

static void noir_taper_hand(const wfs_draw_t *d,float cx,float cy,float turn,
                            float len,float tail,float w_base,float w_tip,uint32_t col)
{
    float a=turn*NOIR_TAU,s=sinf(a),c=-cosf(a),nx=-c,ny=s;
    float bx=cx-s*tail,by=cy-c*tail,tx=cx+s*len,ty=cy+c*len;
    const wfs_point_t pts[4]={
        {bx-nx*w_base*.5f,by-ny*w_base*.5f},
        {tx-nx*w_tip*.5f,ty-ny*w_tip*.5f},
        {tx+nx*w_tip*.5f,ty+ny*w_tip*.5f},
        {bx+nx*w_base*.5f,by+ny*w_base*.5f},
    };
    wfs_poly(d,pts,4,col);
}

static void noir_sword_hand(const wfs_draw_t *d,float cx,float cy,float turn,
                            float len,float tail,float w_base,float w_tip,uint32_t body,uint32_t lume)
{
    noir_taper_hand(d,cx,cy,turn,len,tail,w_base,w_tip,body);
    float a=turn*NOIR_TAU,s=sinf(a),c=-cosf(a);
    wfs_line(d,cx+s*18.0f,cy+c*18.0f,cx+s*(len*0.86f),cy+c*(len*0.86f),w_tip*0.62f,lume);
}

static void noir_lance_hand(const wfs_draw_t *d,float cx,float cy,float turn,
                            float len,float tail,float w_mid,uint32_t col)
{
    float a=turn*NOIR_TAU,s=sinf(a),c=-cosf(a),nx=-c,ny=s;
    float mx=cx+s*(len*0.24f),my=cy+c*(len*0.24f);
    float bx=cx-s*tail,by=cy-c*tail;
    const wfs_point_t pts[5]={
        {cx+s*len,cy+c*len},
        {mx+nx*w_mid*.5f,my+ny*w_mid*.5f},
        {bx+nx*w_mid*.26f,by+ny*w_mid*.26f},
        {bx-nx*w_mid*.26f,by-ny*w_mid*.26f},
        {mx-nx*w_mid*.5f,my-ny*w_mid*.5f},
    };
    wfs_poly(d,pts,5,col);
}

static void noir_box_outline(const wfs_draw_t *d,float x,float y,float w,float h,float stroke,uint32_t col)
{
    wfs_bar(d,x,y,x+w,y,stroke,col);
    wfs_bar(d,x,y+h,x+w,y+h,stroke,col);
    wfs_bar(d,x,y,x,y+h,stroke,col);
    wfs_bar(d,x+w,y,x+w,y+h,stroke,col);
}

static void noir_temp_30(const wfs_draw_t *d,float cx,float baseline,int temp,uint32_t col)
{
    char num[8];snprintf(num,sizeof num,"%d",abs(temp)%100);
    float x=temp<0?cx+4:cx-2;
    wfs_text(d,num,x,baseline,30,col,0);
    float half_w=(abs(temp)>=10?16.5f:9.5f);
    if(temp<0)wfs_bar(d,x-half_w-9,baseline-11,x-half_w-2,baseline-11,2.2f,col);
    wfs_circle(d,x+half_w+4.5f,baseline-19.5f,2.7f,1.4f,col);
}

static void noir_time_turns(const watchface_data_t *data,float *h_turn,float *m_turn,float *s_turn)
{
    float sec=data->aod?0.0f:(data->time.tm_sec%60)/60.0f;
    float min=((data->time.tm_min%60)+sec)/60.0f;
    float hr=((data->time.tm_hour%12)+min)/12.0f;
    *h_turn=hr;*m_turn=min;*s_turn=sec;
}

static uint32_t noir_batt_color(const watchface_data_t *data,uint32_t normal)
{
    if(!data->battery_valid)return 0x5c6475;
    if(data->charging)return NOIR_GREEN;
    if(data->battery<=20)return NOIR_RED;
    return normal;
}

/* ==================== 01. 极夜计时 · Noir Chrono ==================== */
static void noir_chrono(const wfs_draw_t *d,const watchface_data_t *data)
{
    bool dim=data->aod;
    float h_t,m_t,s_t;noir_time_turns(data,&h_t,&m_t,&s_t);

    wfs_circle(d,233,233,222,1.1f,dim?0x181b22:0x1f232c);
    for(int i=0;i<60;i++){
        bool is_h=(i%5)==0,is_c=(i%15)==0;
        if(dim&&!is_h)continue;
        float turn=i/60.0f;
        float r_in=is_c?196.0f:(is_h?202.0f:210.0f);
        wfs_point_t p0=noir_polar(233,233,r_in,turn),p1=noir_polar(233,233,216.0f,turn);
        uint32_t col=dim?0x454a56:(is_c?0xf5f4ee:(is_h?0xa8b0bf:0x343a47));
        wfs_line(d,p0.x,p0.y,p1.x,p1.y,is_c?4.2f:(is_h?2.6f:1.1f),col);
    }

    if(!dim){
        wfs_disc(d,233,18,3.2f,NOIR_RED);
        wfs_text(d,"CHRONOGRAPH",233,96,11,0x7e8696,1.6f);

        // Date window
        wfs_rect(d,197,108,72,24,4,0x0b0d12);
        noir_box_outline(d,197,108,72,24,1.0f,0x282e3b);
        char dt[16];snprintf(dt,sizeof dt,"%s %02d",k_days[LV_CLAMP(0,data->time.tm_wday,6)],data->time.tm_mday%32);
        wfs_heavy_text(d,dt,233,124,12,0xe5e7eb,0.8f);

        // 9 o'clock subdial: Weather Temp (or 24H when offline)
        const float lx=136,ly=233;
        wfs_disc(d,lx,ly,52,0x090b0f);
        wfs_circle(d,lx,ly,52,1.2f,0x222733);
        wfs_circle(d,lx,ly,43,0.8f,0x141820);
        noir_arc_cap(d,lx,ly,40,135,405,3.0f,0x1d2330);
        if(data->weather_valid){
            float tf=fminf(1.0f,fmaxf(0.0f,(data->temperature+5.0f)/45.0f));
            noir_arc_cap(d,lx,ly,40,135,135+270*tf,3.0f,0xe2e6ee);
            noir_temp_30(d,lx,ly+9,data->temperature,0xf5f4ee);
            wfs_text(d,"TEMP",lx,ly+26,10,0x6c7587,1.0f);
        } else {
            float hf=(data->time.tm_hour%24+data->time.tm_min/60.0f)/24.0f;
            noir_arc_cap(d,lx,ly,40,135,135+270*hf,3.0f,0xe2e6ee);
            char h24[4];snprintf(h24,sizeof h24,"%02d",data->time.tm_hour%24);
            wfs_text(d,h24,lx,ly+9,30,0xf5f4ee,0);
            wfs_text(d,"24H",lx,ly+26,10,0x6c7587,1.0f);
        }

        // 3 o'clock subdial: Power Reserve with mechanical red reserve zone
        const float rx=330,ry=233;
        wfs_disc(d,rx,ry,52,0x090b0f);
        wfs_circle(d,rx,ry,52,1.2f,0x222733);
        wfs_circle(d,rx,ry,43,0.8f,0x141820);
        noir_arc_cap(d,rx,ry,40,135,405,3.0f,0x1d2330);
        noir_arc_cap(d,rx,ry,40,135,189,3.0f,0x7f1d1d);
        if(data->battery_valid){
            float bf=LV_CLAMP(0,data->battery,100)/100.0f;
            uint32_t bc=noir_batt_color(data,0xf5f4ee);
            if(bf>0)noir_arc_cap(d,rx,ry,40,135,135+270*bf,3.0f,bc);
            char bs[8];snprintf(bs,sizeof bs,"%d",LV_CLAMP(0,data->battery,100));
            wfs_text(d,bs,rx,ry+9,30,bc,0);
        } else {
            wfs_text(d,"--",rx,ry+6,14,0x6c7587,1.0f);
        }
        wfs_text(d,"PWR",rx,ry+26,10,0x6c7587,1.0f);

        // 6 o'clock subdial: Independent Small Seconds with Swiss Crimson needle
        const float bx=233,by=330;
        wfs_disc(d,bx,by,52,0x090b0f);
        wfs_circle(d,bx,by,52,1.2f,0x222733);
        for(int k=0;k<12;k++){
            bool maj=(k%3)==0;
            wfs_point_t p0=noir_polar(bx,by,maj?38.0f:42.0f,k/12.0f);
            wfs_point_t p1=noir_polar(bx,by,46.0f,k/12.0f);
            wfs_line(d,p0.x,p0.y,p1.x,p1.y,maj?1.8f:1.0f,maj?0x9ca3af:0x333a48);
        }
        wfs_text(d,"60",bx,by-23,10,0x6c7587,0.5f);
        noir_taper_hand(d,bx,by,s_t,39,10,2.4f,1.2f,NOIR_RED);
        wfs_disc(d,bx,by,3.2f,NOIR_RED);
    }

    // Main Sword Lume Hands
    noir_sword_hand(d,233,233,h_t,122,24,11.0f,7.5f,dim?0x2c313c:0x3a404d,dim?0x8c919b:0xf6f5ef);
    noir_sword_hand(d,233,233,m_t,178,28,9.0f,5.8f,dim?0x2c313c:0x3a404d,dim?0xa5aab4:0xffffff);
    wfs_disc(d,233,233,8.0f,dim?0x555c6a:0xe5e7eb);
    wfs_disc(d,233,233,3.5f,0x0a0c10);
}

/* ==================== 02. 红点骨架 · Swiss Dot ==================== */
static void noir_swiss_dot(const wfs_draw_t *d,const watchface_data_t *data)
{
    bool dim=data->aod;
    float h_t,m_t,s_t;noir_time_turns(data,&h_t,&m_t,&s_t);

    for(int i=0;i<60;i++){
        bool is_h=(i%5)==0,is_c=(i%15)==0;
        float turn=i/60.0f;
        if(is_h){
            wfs_point_t p0=noir_polar(233,233,is_c?190.0f:197.0f,turn);
            wfs_point_t p1=noir_polar(233,233,212.0f,turn);
            wfs_line(d,p0.x,p0.y,p1.x,p1.y,is_c?5.2f:3.6f,dim?0x484e5a:NOIR_IVORY);
        } else if(!dim){
            wfs_point_t p=noir_polar(233,233,207.0f,turn);
            wfs_disc(d,p.x,p.y,1.8f,0x323846);
        }
    }

    char top[24];snprintf(top,sizeof top,"%s %02d.%02d",k_days[LV_CLAMP(0,data->time.tm_wday,6)],
                          (data->time.tm_mon+1)%13,data->time.tm_mday%32);
    wfs_heavy_text(d,top,233,122,13,dim?0x484e5a:0x808899,1.2f);

    if(!dim){
        char bot[32];
        if(data->weather_valid && data->battery_valid)
            snprintf(bot,sizeof bot,"%dC \xc2\xb7 %d%%",data->temperature,LV_CLAMP(0,data->battery,100));
        else if(data->battery_valid)
            snprintf(bot,sizeof bot,"BATT %d%%",LV_CLAMP(0,data->battery,100));
        else
            snprintf(bot,sizeof bot,"%04d",data->time.tm_year+1900);
        wfs_text(d,bot,233,352,14,0x7a8294,0.8f);
        wfs_disc(d,233,366,2.8f,noir_batt_color(data,NOIR_GREEN));
    }

    // Industrial Baton Hands (Hollow skeleton in AOD, solid crisp white in Active)
    wfs_point_t h0=noir_polar(233,233,-26.0f,h_t),h1=noir_polar(233,233,120.0f,h_t);
    wfs_point_t m0=noir_polar(233,233,-30.0f,m_t),m1=noir_polar(233,233,174.0f,m_t);
    if(dim){
        wfs_line(d,h0.x,h0.y,h1.x,h1.y,11.0f,0x888e9c);
        wfs_line(d,h0.x,h0.y,h1.x,h1.y,6.6f,0x000000);
        wfs_line(d,m0.x,m0.y,m1.x,m1.y,8.5f,0xb0b6c2);
        wfs_line(d,m0.x,m0.y,m1.x,m1.y,4.6f,0x000000);
    } else {
        wfs_line(d,h0.x,h0.y,h1.x,h1.y,11.0f,NOIR_IVORY);
        wfs_line(d,m0.x,m0.y,m1.x,m1.y,8.5f,0xffffff);

        // Iconic Swiss Red Lollipop Second Hand
        wfs_point_t s0=noir_polar(233,233,-42.0f,s_t),s1=noir_polar(233,233,162.0f,s_t);
        wfs_point_t lol=noir_polar(233,233,148.0f,s_t);
        wfs_line(d,s0.x,s0.y,s1.x,s1.y,2.6f,NOIR_RED);
        wfs_disc(d,lol.x,lol.y,8.5f,NOIR_RED);
    }

    wfs_disc(d,233,233,6.2f,dim?0x666d7a:NOIR_RED);
    wfs_disc(d,233,233,2.4f,0x000000);
}

/* ==================== 03. 暗夜航电 · Cockpit HUD ==================== */
static void noir_cockpit_hud(const wfs_draw_t *d,const watchface_data_t *data)
{
    bool dim=data->aod;
    uint32_t amber=dim?0x785316:NOIR_AMBER;
    uint32_t white=dim?0x9aa0ac:NOIR_IVORY;
    uint32_t muted=dim?0x383e4a:0x677082;
    int sec=data->time.tm_sec%60;

    // Top curved compass/seconds arc (-60..+60 deg from 12 o'clock)
    for(int i=0;i<=30;i++){
        float turn=(-60.0f+i*4.0f)/360.0f;
        bool maj=(i%5)==0;
        bool active=!dim && (i*2<=sec);
        wfs_point_t p0=noir_polar(233,233,maj?196.0f:204.0f,turn);
        wfs_point_t p1=noir_polar(233,233,213.0f,turn);
        uint32_t col=active?amber:(maj?0x343b4a:0x1d222c);
        wfs_line(d,p0.x,p0.y,p1.x,p1.y,maj?2.2f:1.1f,col);
    }

    char eyb[32];
    if(dim)snprintf(eyb,sizeof eyb,"AOD \xc2\xb7 %s %02d",k_days[LV_CLAMP(0,data->time.tm_wday,6)],data->time.tm_mday%32);
    else snprintf(eyb,sizeof eyb,"SYS \xc2\xb7 %s %s %02d",k_days[LV_CLAMP(0,data->time.tm_wday,6)],
                  k_months[LV_CLAMP(0,data->time.tm_mon,11)],data->time.tm_mday%32);
    wfs_heavy_text(d,eyb,233,93,12,amber,1.4f);

    // HUD Reticle Corner Brackets
    uint32_t brk=dim?0x252933:0x2f3644;
    const float bx1=60,bx2=406,by1=132,by2=248,bl=16;
    wfs_bar(d,bx1,by1,bx1+bl,by1,1.6f,brk);wfs_bar(d,bx1,by1,bx1,by1+bl,1.6f,brk);
    wfs_bar(d,bx2,by1,bx2-bl,by1,1.6f,brk);wfs_bar(d,bx2,by1,bx2,by1+bl,1.6f,brk);
    wfs_bar(d,bx1,by2,bx1+bl,by2,1.6f,brk);wfs_bar(d,bx1,by2,bx1,by2-bl,1.6f,brk);
    wfs_bar(d,bx2,by2,bx2-bl,by2,1.6f,brk);wfs_bar(d,bx2,by2,bx2,by2-bl,1.6f,brk);

    char hm[8];wfs_time(data,hm,sizeof hm);
    if(dim){
        wfs_text(d,hm,233,225,96,white,-1.0f);
    } else {
        wfs_heavy_text(d,hm,198,225,96,white,-2.0f);
        char ss[4];snprintf(ss,sizeof ss,"%02d",sec);
        wfs_text(d,ss,364,191,30,amber,0);
        wfs_heavy_text(d,"SEC",356,216,11,0x6c7588,1.0f);
        wfs_disc(d,384,212,3.0f,(sec&1)?0x154025:NOIR_GREEN);

        // Hairline Avionics Dividers
        wfs_bar(d,78,270,388,270,1.0f,0x222733);
        wfs_bar(d,178,284,178,350,1.0f,0x1d212b);
        wfs_bar(d,288,284,288,350,1.0f,0x1d212b);

        // Left Column: Temp (or Link)
        if(data->weather_valid){
            wfs_heavy_text(d,"TEMP",124,296,11,muted,1.0f);
            noir_temp_30(d,124,330,data->temperature,white);
            char rng[16];snprintf(rng,sizeof rng,"%d/%d",data->low,data->high);
            wfs_text(d,rng,124,352,11,0x565e70,0.5f);
        } else {
            wfs_heavy_text(d,"LINK",124,296,11,muted,1.0f);
            wfs_heavy_text(d,data->wifi?"WIFI":"OFF",124,328,14,data->wifi?NOIR_GREEN:0x6c7588,1.2f);
            wfs_text(d,"2.4G",124,352,11,0x565e70,0.5f);
        }

        // Center Column: Date
        wfs_heavy_text(d,"DATE",233,296,11,muted,1.0f);
        char md[8];snprintf(md,sizeof md,"%02d:%02d",(data->time.tm_mon+1)%13,data->time.tm_mday%32);
        char mstr[8],dstr[8];snprintf(mstr,sizeof mstr,"%02d",(data->time.tm_mon+1)%13);
        snprintf(dstr,sizeof dstr,"%02d",data->time.tm_mday%32);
        (void)md;
        wfs_text(d,mstr,211,330,30,amber,0);
        wfs_disc(d,233,327,2.0f,amber);
        wfs_text(d,dstr,255,330,30,amber,0);
        char yr[8];snprintf(yr,sizeof yr,"%04d",data->time.tm_year+1900);
        wfs_text(d,yr,233,352,11,0x565e70,0.8f);

        // Right Column: Battery + 5 precision bars
        wfs_heavy_text(d,"BATT",342,296,11,muted,1.0f);
        uint32_t bc=noir_batt_color(data,white);
        int batt=data->battery_valid?LV_CLAMP(0,data->battery,100):0;
        if(data->battery_valid){
            char bs[8];snprintf(bs,sizeof bs,"%d",batt);
            wfs_text(d,bs,336,330,30,bc,0);
            wfs_text(d,"%",366,326,12,muted,0);
        } else {
            wfs_text(d,"--",342,326,14,muted,1.0f);
        }
        int lit=data->battery_valid?(batt+19)/20:0;
        uint32_t bar_col=noir_batt_color(data,NOIR_GREEN);
        for(int b=0;b<5;b++)wfs_rect(d,315+b*11,344,8,5,1.5f,b<lit?bar_col:0x222733);
    }

    // Bottom Curved Battery Horizon Arc (50..130 deg; fills left-to-right from 130 down to 50)
    noir_arc_cap(d,233,233,206,50,130,4.0f,0x1a1e26);
    if(data->battery_valid && data->battery>0){
        float bf=LV_CLAMP(0,data->battery,100)/100.0f;
        uint32_t ac=dim?0x3e4552:noir_batt_color(data,amber);
        noir_arc_cap(d,233,233,206,130-80*bf,130,4.0f,ac);
    }
}

/* ==================== 04. 曜石巨字 · Obsidian Giant ==================== */
static void noir_obsidian_giant(const wfs_draw_t *d,const watchface_data_t *data)
{
    bool dim=data->aod;
    char hh[3],mm[3];
    snprintf(hh,sizeof hh,"%02u",(unsigned)data->time.tm_hour%24u);
    snprintf(mm,sizeof mm,"%02u",(unsigned)data->time.tm_min%60u);

    char top[32];
    if(data->weather_valid)
        snprintf(top,sizeof top,"%s %02d \xc2\xb7 %dC",k_days[LV_CLAMP(0,data->time.tm_wday,6)],
                 data->time.tm_mday%32,data->temperature);
    else
        snprintf(top,sizeof top,"%s %s %02d",k_days[LV_CLAMP(0,data->time.tm_wday,6)],
                 k_months[LV_CLAMP(0,data->time.tm_mon,11)],data->time.tm_mday%32);
    wfs_heavy_text(d,top,233,52,13,dim?0x424854:0x7c8496,1.4f);

    const lv_font_t *big=wft_font(200,d->preview,WFT_BLACK);
    if(big){
        float num_x=dim?233.0f:204.0f;
        wfs_label_font(d,hh,num_x,224,big,dim?0x7c8290:NOIR_IVORY,-4.0f);
        wfs_label_font(d,mm,num_x,384,big,dim?0x3a404c:0x4b5262,-4.0f);
    }

    if(!dim){
        // Vertical Swiss Red Seconds Progress Slit
        const float sx=338,sy=104,sw=10,sh=248;
        wfs_rect(d,sx,sy,sw,sh,5,0x161922);
        float sf=(data->time.tm_sec%60)/60.0f;
        float fh=fmaxf(12.0f,sh*sf);
        wfs_rect(d,sx,sy+sh-fh,sw,fh,5,NOIR_RED);

        char ss[4];snprintf(ss,sizeof ss,"%02d",data->time.tm_sec%60);
        wfs_text(d,ss,376,204,30,NOIR_RED,0);
        if(data->battery_valid){
            char bs[8];snprintf(bs,sizeof bs,"%d%%",LV_CLAMP(0,data->battery,100));
            wfs_heavy_text(d,bs,376,274,13,0x6c7486,0.5f);
        }
    }

    // Bottom thin battery arc (62..118 deg, grows left-to-right from 118 down to 62)
    noir_arc_cap(d,233,233,214,62,118,3.5f,0x1a1e26);
    if(data->battery_valid && data->battery>0){
        float bf=LV_CLAMP(0,data->battery,100)/100.0f;
        uint32_t ac=dim?0x3e4552:noir_batt_color(data,NOIR_IVORY);
        noir_arc_cap(d,233,233,214,118-56*bf,118,3.5f,ac);
    }
}

static void noir_eclipse_corona(const wfs_draw_t *d,float gx_u,float gy_u,float r_inner_u,float r_glow_u)
{
    if(d->size<1 || d->size>466)return;
    float scale=d->size/466.0f;
    float cx=233.0f*scale,cy=233.0f*scale,gx=gx_u*scale,gy=gy_u*scale;
    float ri2=(r_inner_u*scale)*(r_inner_u*scale);
    float ro2=(231.5f*scale)*(231.5f*scale);
    float gr=r_glow_u*scale,gr2=gr*gr,inv_gr=1.0f/gr;
    const lv_area_t *clip=&d->layer->_clip_area;
    int y0=LV_MAX(LV_MAX(0,clip->y1-d->y),(int)floorf(gy-gr));
    int y1=LV_MIN(LV_MIN(d->size-1,clip->y2-d->y),(int)ceilf(gy+gr));
    int x0=LV_MAX(LV_MAX(0,clip->x1-d->x),(int)floorf(gx-gr));
    int x1=LV_MIN(LV_MIN(d->size-1,clip->x2-d->x),(int)ceilf(gx+gr));
    if(y0>y1 || x0>x1)return;
    wfs_spans_begin();
    lv_draw_rect_dsc_t rect;lv_draw_rect_dsc_init(&rect);
    rect.bg_color=lv_color_hex(0xff7236);
    for(int y=y0;y<=y1;y++){
        float fy=y+0.5f,dyg=fy-gy,dyg2=dyg*dyg,dyc=fy-cy,dyc2=dyc*dyc;
        if(dyg2>=gr2 || dyc2>=ro2)continue;
        float gx_reach=sqrtf(gr2-dyg2),oc_reach=sqrtf(ro2-dyc2);
        int left=LV_MAX(x0,(int)floorf(fmaxf(gx-gx_reach,cx-oc_reach)));
        int right=LV_MIN(x1,(int)ceilf(fminf(gx+gx_reach,cx+oc_reach)));
        if(left>right)continue;
        int run_start=-1;lv_opa_t run_opa=0;
        for(int x=left;x<=right;x++){
            float fx=x+0.5f,dxc=fx-cx,dc2=dxc*dxc+dyc2;
            lv_opa_t opa=0;
            if(dc2>ri2 && dc2<ro2){
                float dxg=fx-gx,dg2=dxg*dxg+dyg2;
                if(dg2<gr2){
                    float f=1.0f-sqrtf(dg2)*inv_gr;
                    // 24 级平滑二次衰减，在 RGB565 AMOLED 上彻底消除分层色带。
                    int lvl=(int)(f*f*24.0f+0.5f);
                    if(lvl>24)lvl=24;
                    opa=(lv_opa_t)(lvl*6);
                }
            }
            if(opa!=run_opa){
                if(run_opa && run_start>=0)wfs_span(d,&rect,run_start,x-1,y,run_opa);
                run_start=opa?x:-1;run_opa=opa;
            }
        }
        if(run_opa && run_start>=0)wfs_span(d,&rect,run_start,right,y,run_opa);
    }
    wfs_spans_end(d,&rect);
}

/* ==================== 05. 辉光日蚀 · Eclipse Halo ==================== */
static void noir_eclipse_halo(const wfs_draw_t *d,const watchface_data_t *data)
{
    bool dim=data->aod;
    const float r=160.0f;
    float s_turn=(data->time.tm_sec%60)/60.0f;
    float s_deg=-90.0f+s_turn*360.0f;

    if(!dim){
        // Outward AMOLED Solar Corona strictly outside the pure-black eclipse disc (zero banding)
        wfs_point_t gp=noir_polar(233,233,r,s_turn);
        noir_eclipse_corona(d,gp.x,gp.y,r-0.5f,92.0f);
    }

    // Base razor-thin eclipse rim
    wfs_circle(d,233,233,r,dim?1.4f:1.6f,dim?0x222630:0x252932);

    if(!dim){
        // Segmented glowing tail sweeping 76 degrees behind the orbiting ember
        static const uint32_t tail_cols[8]={0x3d1916,0x66221b,0x992b22,0xc8392b,0xe85a32,0xff8645,0xffb86c,0xffe4b8};
        const float span=76.0f;
        for(int i=0;i<8;i++){
            float a0=s_deg-span+(span*i)/8.0f;
            float a1=s_deg-span+(span*(i+1))/8.0f+0.8f;
            wfs_arc(d,233,233,r,a0,a1,1.6f+i*0.26f,tail_cols[i]);
        }
        wfs_point_t ep=noir_polar(233,233,r,s_turn);
        wfs_disc(d,ep.x,ep.y,4.4f,0xfff7ed);
    }

    // Whisper-clean centered time inside the pure black eclipse core
    char hm[8];wfs_time(data,hm,sizeof hm);
    wfs_text(d,hm,233,254,86,dim?0x8c929e:NOIR_IVORY,-1.0f);

    char dt[24];
    if(dim)snprintf(dt,sizeof dt,"%s %02d",k_days[LV_CLAMP(0,data->time.tm_wday,6)],data->time.tm_mday%32);
    else snprintf(dt,sizeof dt,"%s %02d \xc2\xb7 %s",k_months[LV_CLAMP(0,data->time.tm_mon,11)],
                  data->time.tm_mday%32,k_days[LV_CLAMP(0,data->time.tm_wday,6)]);
    wfs_text(d,dt,233,294,14,dim?0x454c5a:0x7c8596,1.6f);

    if(!dim){
        if(data->weather_valid){
            char ts[12];snprintf(ts,sizeof ts,"%dC",data->temperature);
            wfs_text(d,ts,233,44,13,0x767e90,1.0f);
        } else {
            wfs_text(d,data->wifi?"ONLINE":"STANDBY",233,44,12,0x586070,2.0f);
        }
        if(data->battery_valid){
            char bs[8];snprintf(bs,sizeof bs,"%d%%",LV_CLAMP(0,data->battery,100));
            wfs_text(d,bs,233,428,13,noir_batt_color(data,0x767e90),1.0f);
        }
    }
}

/* ==================== 06. 钛金偏心 · Titanium Regulator ==================== */
static void noir_titanium_regulator(const wfs_draw_t *d,const watchface_data_t *data)
{
    bool dim=data->aod;
    uint32_t gold=dim?0x70624b:NOIR_GOLD;
    uint32_t gold_dim=dim?0x2e2922:0x4a4033;
    uint32_t ivory=dim?0x9ca1ac:0xf5f3ec;
    float h_t,m_t,s_t;noir_time_turns(data,&h_t,&m_t,&s_t);

    wfs_circle(d,233,233,220,1.2f,dim?0x1a1815:0x28231d);

    // 1. Off-Center Main Dial (Upper-Left, inspired by A. Lange & Sohne Lange 1)
    const float mx=188.0f,my=204.0f,mr=136.0f;
    wfs_disc(d,mx,my,mr,0x060608);
    wfs_circle(d,mx,my,mr,1.4f,gold_dim);
    wfs_circle(d,mx,my,mr-14.0f,0.9f,dim?0x191714:0x23201b);

    for(int i=0;i<60;i++){
        bool is_h=(i%5)==0,is_c=(i%15)==0;
        if(dim&&!is_h)continue;
        float turn=i/60.0f;
        float r_in=is_c?mr-26.0f:(is_h?mr-18.0f:mr-10.0f);
        wfs_point_t p0=noir_polar(mx,my,r_in,turn),p1=noir_polar(mx,my,mr-4.0f,turn);
        uint32_t col=is_c?gold:(is_h?(dim?0x4a453c:0x9c8d75):0x2d2a24);
        wfs_line(d,p0.x,p0.y,p1.x,p1.y,is_c?3.2f:(is_h?2.0f:0.9f),col);
    }

    wfs_heavy_text(d,"12",mx,my-93,13,gold,0);
    wfs_heavy_text(d,"6",mx,my+103,13,gold,0);
    wfs_heavy_text(d,"9",mx-98,my+5,13,gold,0);
    wfs_heavy_text(d,"3",mx+98,my+5,13,gold,0);

    if(!dim){
        // 2. Iconic Outsize Big-Date Twin Window (Upper-Right)
        const float dx=316,dy=112,dw=66,dh=44;
        wfs_rect(d,dx,dy,dw,dh,4,0x0c0c0e);
        noir_box_outline(d,dx,dy,dw,dh,1.4f,gold);
        wfs_bar(d,dx+dw*.5f,dy+2,dx+dw*.5f,dy+dh-2,1.0f,0x3a3328);
        char d0[2]={(char)('0'+(data->time.tm_mday%32)/10),0};
        char d1[2]={(char)('0'+(data->time.tm_mday%32)%10),0};
        wfs_text(d,d0,dx+17,dy+33,30,ivory,0);
        wfs_text(d,d1,dx+49,dy+33,30,ivory,0);
        wfs_heavy_text(d,k_days[LV_CLAMP(0,data->time.tm_wday,6)],dx+33,dy-8,11,0x7a705f,1.2f);

        // 3. Curved Power Reserve Gauge (Lower-Right 12..72 deg, climbs upward toward UP)
        noir_arc_cap(d,233,233,196,12,72,5.0f,0x24211b);
        if(data->battery_valid && data->battery>0){
            float bf=LV_CLAMP(0,data->battery,100)/100.0f;
            noir_arc_cap(d,233,233,196,72-60*bf,72,5.0f,noir_batt_color(data,gold));
        }
        wfs_heavy_text(d,"UP",394,262,11,gold,0.8f);
        if(data->battery_valid){
            char bs[8];snprintf(bs,sizeof bs,"%d%%",LV_CLAMP(0,data->battery,100));
            wfs_heavy_text(d,bs,342,340,12,0x6e6556,0.5f);
        }

        // 4. Bottom Micro Telemetry (Weather/Month + Live Seconds)
        char foot[32];
        if(data->weather_valid)snprintf(foot,sizeof foot,"%dC \xc2\xb7 %02ds",data->temperature,data->time.tm_sec%60);
        else snprintf(foot,sizeof foot,"%s \xc2\xb7 %02ds",k_months[LV_CLAMP(0,data->time.tm_mon,11)],data->time.tm_sec%60);
        wfs_heavy_text(d,foot,233,392,13,0x8a806f,1.0f);
    }

    // Champagne & Ivory Lance Hands
    noir_lance_hand(d,mx,my,h_t,82,18,9.0f,gold);
    noir_lance_hand(d,mx,my,m_t,118,22,7.5f,ivory);
    if(!dim)noir_taper_hand(d,mx,my,s_t,122,24,1.8f,1.0f,NOIR_RED);
    wfs_disc(d,mx,my,6.0f,gold);
    wfs_disc(d,mx,my,2.2f,0x000000);
}

void watchface_noir_render(lv_layer_t *layer,const lv_area_t *area,
                           const watchface_data_t *data,int kind,bool preview)
{
    if(!data || !area || kind<0 || kind>=WATCHFACE_NOIR_COUNT)return;
    wfs_draw_t d=wfs_make(layer,area,preview);
    switch(kind){
    case 0:noir_chrono(&d,data);break;
    case 1:noir_swiss_dot(&d,data);break;
    case 2:noir_cockpit_hud(&d,data);break;
    case 3:noir_obsidian_giant(&d,data);break;
    case 4:noir_eclipse_halo(&d,data);break;
    case 5:noir_titanium_regulator(&d,data);break;
    }
}
