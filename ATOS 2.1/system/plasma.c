/* PLASMA (demoscene): 320x200, 8bpp, klasyczny interferencyjny wzor.
   Wzor rysujemy RAZ (BLIT8), a animacja to wylacznie 12 wpisow DAC
   4..15 - zero kopiowania pikseli na klatke, ~50 fps. */
#include "gui_app.h"
#include "app_abi.h"
#include "icons_ids.h"

#define FRAME_COUNTS 246u      /* ~50 fps */
#define W 320u
#define H 200u
#define WW W
#define WH (H+16u)
#define CLIENT_H H

#define KKEY 0x4b4b4559u
#define KMOU 0x4b4d4f55u
#define WMOV 0x574d4f56u
#define WCLS 0x57434c53u
#define WVIS 0x57564953u
#define GFX_RESTORE 6u
#define GFX_DESKTOP 13u
#define GFX_WINDOW 20u
#define GFX_TITLE 21u
#define GFX_CONTENT 29u
#define GFX_VIDEO_MODE 30u
#define GUI_BEGIN_KEYS 6u
#define GUI_END_KEYS 7u

static gui_message_t m;
static int32_t gfx_pid,gui_pid;
static uint8_t quit,fullscreen,chunky;
static int16_t wx=100,wy=80;
static uint16_t scrw=640,scrh=400;
static const signed char sin_tab[256]={
    0, 3, 6, 9, 12, 16, 19, 22, 25, 28, 31, 34, 37, 40, 43, 46,
    49, 51, 54, 57, 60, 63, 65, 68, 71, 73, 76, 78, 81, 83, 85, 88,
    90, 92, 94, 96, 98, 100, 102, 104, 106, 107, 109, 111, 112, 113, 115, 116,
    117, 118, 120, 121, 122, 122, 123, 124, 125, 125, 126, 126, 126, 127, 127, 127,
    127, 127, 127, 127, 126, 126, 126, 125, 125, 124, 123, 122, 122, 121, 120, 118,
    117, 116, 115, 113, 112, 111, 109, 107, 106, 104, 102, 100, 98, 96, 94, 92,
    90, 88, 85, 83, 81, 78, 76, 73, 71, 68, 65, 63, 60, 57, 54, 51,
    49, 46, 43, 40, 37, 34, 31, 28, 25, 22, 19, 16, 12, 9, 6, 3,
    0, -3, -6, -9, -12, -16, -19, -22, -25, -28, -31, -34, -37, -40, -43, -46,
    -49, -51, -54, -57, -60, -63, -65, -68, -71, -73, -76, -78, -81, -83, -85, -88,
    -90, -92, -94, -96, -98, -100, -102, -104, -106, -107, -109, -111, -112, -113, -115, -116,
    -117, -118, -120, -121, -122, -122, -123, -124, -125, -125, -126, -126, -126, -127, -127, -127,
    -127, -127, -127, -127, -126, -126, -126, -125, -125, -124, -123, -122, -122, -121, -120, -118,
    -117, -116, -115, -113, -112, -111, -109, -107, -106, -104, -102, -100, -98, -96, -94, -92,
    -90, -88, -85, -83, -81, -78, -76, -73, -71, -68, -65, -63, -60, -57, -54, -51,
    -49, -46, -43, -40, -37, -34, -31, -28, -25, -22, -19, -16, -12, -9, -6, -3,
};

static gui_message_t pend[16];static unsigned pend_head,pend_tail;
static void pend_push(const gui_message_t *s)
{unsigned j;if(pend_tail-pend_head<16u){gui_message_t *d=&pend[pend_tail++%16];
 for(j=0;j<sizeof(*d);++j)((uint8_t *)d)[j]=((const uint8_t *)s)[j];}}
static int pend_pop(gui_message_t *d)
{unsigned j;if(pend_head==pend_tail)return 0;
 {gui_message_t *s=&pend[pend_head++%16];for(j=0;j<sizeof(*d);++j)((uint8_t *)d)[j]=((const uint8_t *)s)[j];}
 return 1;}
static int32_t gfx(uint32_t op,uint32_t a,uint32_t b,uint32_t c)
{
    if(send((uint32_t)gfx_pid,op,a,b,c))return -1;
    for(;;){
        if(receive(&m,1))return -1;
        if(m.sender==(uint32_t)gfx_pid)return (int32_t)m.v[1];
        pend_push(&m);
    }
}
static int32_t gui_op(uint32_t op)
{
    if(gui_pid<0)return -1;
    if(send((uint32_t)gui_pid,op,0,0,0))return -1;
    for(;;){
        if(receive(&m,1))return -1;
        if(m.sender==(uint32_t)gui_pid)return (int32_t)m.v[1];
        pend_push(&m);
    }
}
/* 16-stopniowe kolo barw (12-bit RGB); prywatny zakres TOS 236..251 -
   nie koliduje z UI (0..19), ikonami (20..235) ani rampem (252..255). */
static const uint16_t wheel[16]={
    0xf00u,0xf40u,0xf80u,0xfc0u,0xff0u,0xcf0u,0x8f0u,0x0f0u,
    0x0f8u,0x0ffu,0x0cfu,0x08fu,0x00fu,0x40fu,0x80fu,0xf0fu
};
static uint16_t rgb[16];
static void apply_palette(unsigned phase)
{
    unsigned i;
    for(i=0;i<16u;++i)rgb[i]=wheel[(i+phase)%16u];
    (void)gui_call(ATOS_CALL_PALETTE,236u,16u,rgb,0u);
}
static void restore_palette(void)
{
    unsigned i;for(i=0;i<16u;++i)rgb[i]=0u;
    (void)gui_call(ATOS_CALL_PALETTE,236u,16u,rgb,0u);
}
static unsigned isqrt_u(unsigned n)
{
    unsigned r=0u,bit=1u<<15;
    while(bit>n)bit>>=2;
    while(bit){
        if(n>=r+bit){n-=r+bit;r=(r>>1)+bit;}
        else r>>=1;
        bit>>=2;
    }
    return r;
}
/* atan2 w 0..255 (8 bitow na pelne kolo), bez zmiennych zmiennoprzecinkowych. */
static unsigned atan2_8(int y,int x)
{
    int ax=x<0?-x:x,ay=y<0?-y:y;unsigned a;
    if(!ax&&!ay)return 0u;
    if(ax>=ay)a=(unsigned)(32*ay/ax);          /* 0..32 */
    else a=(unsigned)(64-32*ax/ay);            /* 32..64 */
    if(x<0)a=128u-a;
    if(y<0)a=256u-a;
    return a&255u;
}
static int draw_pattern(void)
{
    uint8_t *buf;unsigned x,y;
    buf=(uint8_t *)(uintptr_t)gui_call(ATOS_CALL_ALLOC,W*H,1u,0u,0u);
    if(!buf)return -1;
    for(y=0;y<H;++y)for(x=0;x<W;++x){
        int dx=(int)x-160,dy=(int)y-100;
        unsigned r=isqrt_u((unsigned)(dx*dx+dy*dy));  /* 0..190 */
        unsigned ang=atan2_8(dy,dx);                 /* 0..255 */
        /* Spirala: kat + promien.  Obrót palety przewija kolory po spirali,
           co daje jednoczesny obrot i zoom bez rysowania pikseli. */
        int v=(int)(ang*3u+r*3u)+ (sin_tab[(ang*2u+r*5u)&255]>>1);
        v&=255;
        buf[y*W+x]=(uint8_t)(236+(v>>4));            /* 16 poziomow */
    }
    (void)gui_call(ATOS_CALL_BLIT8,W,H,buf,0u);
    (void)gui_call(ATOS_CALL_FREE,(uint32_t)(uintptr_t)buf,0u,0u,0u);
    return 0;
}

int app_main(void)
{
    uint32_t phase=0,last;uint8_t visible=1;
    gfx_pid=lookup("SYSTEM.GFX");if(gfx_pid<0)return 1;
    gui_pid=lookup("SYSTEM.GUI");if(gui_pid<0)return 1;
    {int32_t v=gfx(GFX_VIDEO_MODE,0,0,0);
     if(v>0){scrw=(uint16_t)((uint32_t)v>>16);scrh=(uint16_t)((uint32_t)v&0xffffu);}
     chunky=(uint8_t)(gfx(35u,0,0,0)>=8);   /* 8, 16 and 32 bpp all draw into an 8 bpp chunky frame */}
    if(!chunky)return 1;
    if(gui_op(GUI_BEGIN_KEYS)==0){
        if(gfx(GFX_DESKTOP,0,0,0)==0)fullscreen=1;
        else (void)gui_op(GUI_END_KEYS);
    }
    wx=(int16_t)(((int)scrw-(int)WW)/2);if(wx<8)wx=8;
    wy=(int16_t)(((int)scrh-(int)WH)/2);if(wy<8)wy=8;
    if(!fullscreen){
        (void)gfx(GFX_WINDOW,((uint32_t)(uint16_t)wx<<16)|(uint16_t)wy,((uint32_t)WW<<16)|WH,0u);
        (void)gfx(GFX_TITLE,(uint32_t)(uintptr_t)"PLASMA",0,0);
    }
    if(draw_pattern()!=0)return 1;
    apply_palette(0);
    (void)gfx(GFX_CONTENT,CLIENT_H,0,0);
    last=hires();
    while(!quit){
        unsigned events;
        for(events=0;events<16u;++events){
            if(!pend_pop(&m)&&receive(&m,0))break;
            if(m.sender)continue;
            if(m.v[0]==KKEY&&((m.v[1]>>24)&0xffu)==1u){
                uint32_t scan=m.v[1]&0x7fu;
                if(scan==1u||scan==0x44u)quit=1;
            }else if(m.v[0]==WCLS)quit=1;
            else if(m.v[0]==WVIS){
                unsigned nv=m.v[1]&1u;
                if(nv&&!visible){visible=1;apply_palette(phase);last=hires();}
                else if(!nv){visible=0;restore_palette();}
            }else if(m.v[0]==WMOV){wx=(int16_t)(m.v[1]>>16);wy=(int16_t)m.v[1];}
            if(quit)break;
        }
        if(quit)break;
        if(!visible){pause_tick();continue;}
        {uint32_t now=hires(),elapsed=now-last;
         if(elapsed>=FRAME_COUNTS){
             uint32_t steps=elapsed/FRAME_COUNTS;
             last+=steps*FRAME_COUNTS;
             phase=(phase+steps)%16u;
             apply_palette(phase);
             (void)gui_call(ATOS_CALL_SLEEP,0u,0u,0u,0u);
         }else pause_tick();}
    }
    restore_palette();
    if(fullscreen){(void)gui_op(GUI_END_KEYS);(void)gfx(GFX_RESTORE,0,0,0);}
    return 0;
}
