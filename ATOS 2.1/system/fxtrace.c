/* FXTRACE.APP - diagnostyka "proces STARTED, ale okno nie wstaje".
 *
 * Aplikacja robi DOKLADNIE te same kroki startowe co efekty z demofx.c i po
 * kazdym udanym kroku zapisuje maly plik \FXTn.TXT (0..9).  Ostatni plik na
 * dysku mowi, dokad doszedl app_main, a brak nastepnego - ktory krok padl.
 * To rozroznia "nie ma okna, bo app_main nie doszedl do GFX_WINDOW" od
 * "okno powstalo, ale proces zginal zaraz potem" (to drugie bylo prawdziwa
 * przyczyna DEMOS: libgcc __divsi3 wykonywal absolutne `jsr 0x660`).
 *
 * Celowo NIE uzywa dzielenia ani modulo (n<10), zeby sam nie mogl zginac na
 * tym, co diagnozuje.  Nie jest czescia \DEMOS; buduje go `make fxprobe`.
 *
 * Pliki: \FXT0.TXT .. \FXT9.TXT, kazdy z jedna linia etapu.  Aplikacja konczy
 * sie ESC (tak jak efekty) albo po ~8 s, zeby test nie wisial.
 */
#include "gui_app.h"
#include "app_abi.h"

#define W 160u
#define H 100u
#define WW W
#define WH (H+16u)
#define CLIENT_H H

#define KKEY 0x4b4b4559u
#define WCLS 0x57434c53u
#define GFX_WINDOW 20u
#define GFX_TITLE 21u
#define GFX_CONTENT 29u
#define GFX_VIDEO_MODE 30u
#define GUI_BEGIN_KEYS 6u
#define GUI_END_KEYS 7u

static gui_message_t m;
static int32_t gfx_pid=-1,gui_pid=-1;
static uint8_t quit;
static int16_t wx=40,wy=40;
static uint16_t scrw=640,scrh=400;
static uint8_t buf[W*H];
static uint16_t pal[16];
static char path[10]="\\FXT0.TXT";   /* cyfra etapu lezy pod indeksem 4 */
static gui_message_t pend[16];
static unsigned pend_head,pend_tail;

static int pend_push(const gui_message_t *s)
{
    unsigned j;
    if(pend_tail-pend_head>=16u)return 0;
    {gui_message_t *d=&pend[pend_tail++%16];for(j=0;j<sizeof(*d);++j)((uint8_t *)d)[j]=((const uint8_t *)s)[j];}
    return 1;
}
static int pend_pop(gui_message_t *d)
{
    unsigned j;
    if(pend_head==pend_tail)return 0;
    {gui_message_t *s=&pend[pend_head++%16];for(j=0;j<sizeof(*d);++j)((uint8_t *)d)[j]=((const uint8_t *)s)[j];}
    return 1;
}
static int32_t gfx(uint32_t op,uint32_t a,uint32_t b,uint32_t c)
{
    if(gfx_pid<0||send((uint32_t)gfx_pid,op,a,b,c))return -1;
    for(;;){
        if(receive(&m,1))return -1;
        if(m.sender==(uint32_t)gfx_pid)return (int32_t)m.v[1];
        if(!pend_push(&m))return -1;
    }
}
static int32_t gui_op(uint32_t op)
{
    if(gui_pid<0||send((uint32_t)gui_pid,op,0,0,0))return -1;
    for(;;){
        if(receive(&m,1))return -1;
        if(m.sender==(uint32_t)gui_pid)return (int32_t)m.v[1];
        if(!pend_push(&m))return -1;
    }
}
static uint32_t slen(const char *s){uint32_t n=0;while(s[n])++n;return n;}
/* Jeden etap = jeden plik.  Bez dzielenia: etap < 10. */
static void mark(unsigned stage,const char *what)
{
    path[4]=(char)('0'+(char)(stage<10u?stage:9u));
    (void)gui_call(ATOS_CALL_SAVE,slen(what),0u,path,(void *)what);
}
static void fill_pattern(void)
{
    unsigned x,y;
    for(y=0;y<H;++y)for(x=0;x<W;++x){
        unsigned v=(x*3u+y*5u+x*y)&15u;
        buf[y*W+x]=(uint8_t)(236u+v);
    }
}
static void set_pal(void)
{
    static const uint16_t wheel[16]={
        0x000u,0x211u,0x422u,0x633u,0x844u,0xa55u,0xc66u,0xe77u,
        0xf88u,0xfa9u,0xfbau,0xfcbu,0xfdcu,0xfedu,0xffeu,0xfffu
    };
    unsigned i;for(i=0;i<16u;++i)pal[i]=wheel[i];
    (void)gui_call(ATOS_CALL_PALETTE,236u,16u,pal,0u);
}

int app_main(void)
{
    uint32_t t0;int32_t v;
    mark(0,"ENTER");
    gfx_pid=lookup("SYSTEM.GFX");
    if(gfx_pid<0)return 1;
    mark(1,"GFX");
    gui_pid=lookup("SYSTEM.GUI");
    if(gui_pid<0)return 1;
    mark(2,"GUI");
    /* Wynik BEGIN_KEYS bywa -0x400, gdy klawiatura sesji ma juz wlasciciela
       (pulpit bierze ja przy starcie).  demofx.c tez tego nie sprawdza -
       przerwanie tutaj znaczyloby "aplikacja nie doszla do okna" bez powodu. */
    (void)gui_op(GUI_BEGIN_KEYS);
    mark(3,"KEYS");
    v=gfx(GFX_VIDEO_MODE,0,0,0);
    if(v>0){scrw=(uint16_t)((uint32_t)v>>16);scrh=(uint16_t)((uint32_t)v&0xffffu);}
    mark(4,"MODE");
    wx=(int16_t)(((int)scrw-(int)WW)/2);if(wx<8)wx=8;
    wy=(int16_t)(((int)scrh-(int)WH)/2);if(wy<8)wy=8;
    (void)gfx(GFX_WINDOW,((uint32_t)(uint16_t)wx<<16)|(uint16_t)wy,((uint32_t)WW<<16)|WH,0u);
    mark(5,"WINDOW");
    (void)gfx(GFX_TITLE,(uint32_t)(uintptr_t)"FXTRACE",0,0);
    mark(6,"TITLE");
    (void)gfx(GFX_CONTENT,CLIENT_H,0,0);
    mark(7,"CONTENT");
    fill_pattern();
    (void)gui_call(ATOS_CALL_BLIT8,W,H,buf,0u);
    mark(8,"BLIT8");
    set_pal();
    mark(9,"READY");

    t0=hires();
    while(!quit){
        unsigned events;
        for(events=0;events<16u;++events){
            if(!pend_pop(&m)&&receive(&m,0))break;
            if(m.sender)continue;
            if(m.v[0]==KKEY&&((m.v[1]>>24)&0xffu)==1u){
                uint32_t scan=m.v[1]&0x7fu;
                if(scan==1u||scan==0x44u)quit=1;
            }else if(m.v[0]==WCLS)quit=1;
            if(quit)break;
        }
        if(quit)break;
        /* Kazdy SAVE to zapis FAT (na sklonowanym obrazie ~1 s), wiec limit
           musi byc hojny; test zamyka okno klikiem w X albo ESC. */
        if((uint32_t)(hires()-t0)>30u*12288u)break;  /* 30 s: test nie wisi */
        pause_tick();
    }
    {uint16_t z[16];unsigned i;for(i=0;i<16u;++i)z[i]=0u;
     (void)gui_call(ATOS_CALL_PALETTE,236u,16u,z,0u);}
    (void)gui_op(GUI_END_KEYS);
    return 0;
}
