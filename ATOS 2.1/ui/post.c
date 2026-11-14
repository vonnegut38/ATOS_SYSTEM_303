#include "console.h"
#include "system.h"
#include "diagnostics.h"
#include "ide.h"
#include "lang.h"
#include "rtc.h"
#include "isa_pnp.h"
#include "boot_protocol.h"
#include "version.h"

system_info_t g_system;
/* Reported to the kernel (handoff.bios_version) and shown by SYSINFO. */
const char g_bios_version[]=ATOS_VERSION_STRING "  " __DATE__;

/* ---- small formatters (the ROM is freestanding, no libc) ---------------- */
static uint16_t slen(const char *s){uint16_t n=0;while(s[n])++n;return n;}
static void scat(char *d,const char *s,unsigned cap){unsigned k=slen(d);while(*s&&k+1u<cap)d[k++]=*s++;d[k]=0;}
static void sput(char *d,const char *s,unsigned cap){d[0]=0;scat(d,s,cap);}
static void sdec(char *d,uint32_t v,unsigned cap)
{char t[11];unsigned n=0;do{t[n++]=(char)('0'+v%10u);v/=10u;}while(v&&n<10u);
 {unsigned k=slen(d);while(n&&k+1u<cap)d[k++]=t[--n];d[k]=0;}}
static void sdec2(char *d,uint32_t v,unsigned cap){if(v<10u)scat(d,"0",cap);sdec(d,v,cap);}
static void shex3(char *d,uint16_t v,unsigned cap)
{static const char h[]="0123456789ABCDEF";char t[4];t[0]=h[(v>>8)&15u];t[1]=h[(v>>4)&15u];t[2]=h[v&15u];t[3]=0;scat(d,t,cap);}

/* ---- POST diagnostics: run once, cache ---------------------------------- */
#define POST_TEST_COUNT 9
enum {T_CPU,T_STRAM,T_RAMPAT,T_SHIFTER,T_BLITTER,T_MFP,T_IKBD,T_RTC,T_ROM};
static enum diag_result post_test_result[POST_TEST_COUNT];
static uint8_t post_tests_done;
static void post_run_tests(void)
{
    if(post_tests_done)return;
    post_test_result[T_CPU]=diag_cpu();
    post_test_result[T_STRAM]=diag_stram();
    post_test_result[T_RAMPAT]=diag_ram_pattern();
    post_test_result[T_SHIFTER]=diag_shifter();
    post_test_result[T_BLITTER]=diag_blitter();
    post_test_result[T_MFP]=diag_mfp();
    post_test_result[T_IKBD]=diag_ikbd();
    post_test_result[T_RTC]=diag_rtc();
    post_test_result[T_ROM]=diag_rom_checksum();
    post_tests_done=1u;
}
int post_tests_failed(void)
{
    unsigned i;
    for(i=0u;i<POST_TEST_COUNT;++i)if(post_test_result[i]==DIAG_FAIL)return 1;
    return 0;
}

/* ---- layout ---------------------------------------------------------------
   One screen from power-on to the desktop.  It is laid out on a 640x400 grid
   of 16-pixel LOGICAL rows: on the Shifter (mono, 16-pixel text rows) that is
   the whole screen, on the card (800x600, 8-pixel text rows) the same block
   is centred, so both look alike and nothing moves between BIOS, BOOT.SYS
   and the kernel (the kernel reports through post_boot_progress()).

       rows 0-4   logo                    row 5   ATOS <version>
       rows 7-17  check list: NAME  value ............. [ OK ]
       row 19     progress bar            row 20  current step
       row 21     hint / countdown        row 22  boot messages
       row 24     F-keys (only while the BIOS waits for a key)          */
#define L_TITLE   5u
#define L_LIST    7u
#define L_LIST_N  11u
#define L_BAR     19u
#define L_LABEL   20u
#define L_HINT    21u
#define L_STATUS  22u
#define L_KEYS    24u
#define LIST_COLS 64u

static uint16_t cell_h(void){return g_system.video_mode==VIDEO_ST_MONO?16u:8u;}
static uint16_t screen_w(void){return (uint16_t)(shifter_text_columns()*8u);}
static uint16_t screen_h(void)
{uint16_t l=shifter_line_bytes();uint16_t h=l?(uint16_t)(shifter_frame_bytes()/l):400u;return h<200u?400u:h;}
static uint16_t top_px(void){uint16_t h=screen_h();return h>400u?(uint16_t)((h-400u)/2u):0u;}
/* Logical row height: 16 pixels on a 400-line (or taller) screen.  The
   colour Shifter has only 200 lines: there a logical row is one 8-pixel text
   row, else rows 13-24 fell below the frame buffer - the hint, status and
   F-key rows and the progress bar were drawn over the memory the loader
   then filled with KERNEL.SYS ("KERNEL IMAGE INVALID" on every boot after
   a card failover). */
static uint16_t lpx(void){return screen_h()<400u?8u:16u;}
static uint16_t lrow(uint16_t l){return (uint16_t)((top_px()+l*lpx())/cell_h());}
static uint16_t col0(void){uint16_t c=shifter_text_columns();return c>LIST_COLS?(uint16_t)((c-LIST_COLS)/2u):0u;}
static void clear_lrow(uint16_t l)
{uint16_t r=lrow(l),n=(uint16_t)(lpx()/cell_h()),i;for(i=0;i<n;++i)console_clear_text_row((uint16_t)(r+i));}
static void at(uint16_t col,uint16_t l){console_set_cursor(col,lrow(l));}
static void centered(uint16_t l,const char *text)
{
    uint16_t cols=shifter_text_columns(),len=slen(text);
    clear_lrow(l);
    console_set_cursor(cols>len?(uint16_t)((cols-len)/2u):0u,lrow(l));
    console_puts_thin(text);
}
/* Rectangle fill straight into the ROM's framebuffer (the console's own
   target): the console already paints glyphs there, both on the Shifter
   (planar mono, 1 bpp) and on the card (8 bpp chunky). */
static void post_fill_rect(int x,int y,int w,int h,uint8_t ink)
{
    volatile uint8_t *screen=console_screen_ptr();
    uint16_t line=shifter_line_bytes();
    int row;
    if(!screen||w<=0||h<=0)return;
    if(x<0){w+=x;x=0;}
    if(y<0){h+=y;y=0;}
    if(shifter_chunky()){
        for(row=0;row<h;row++){
            volatile uint8_t *d=screen+(uint32_t)(y+row)*line+(uint32_t)x;
            int cx;
            for(cx=0;cx<w;cx++)d[cx]=(uint8_t)(ink?1u:0u);
        }
        return;
    }
    {   /* planar mono: one word per 16 pixels of plane 0 */
        uint16_t group=shifter_group_bytes();
        uint16_t first=(uint16_t)(x>>4),last=(uint16_t)((x+w-1)>>4);
        uint16_t left=(uint16_t)(0xffffu>>(x&15));
        uint16_t right=(uint16_t)(0xffffu<<(15u-((x+w-1)&15u)));
        uint16_t g;
        if(first==last)left&=right;
        for(row=0;row<h;row++){
            volatile uint8_t *p=screen+(uint32_t)(y+row)*line+(uint32_t)first*group;
            for(g=first;g<=last;g++,p+=group){
                uint16_t mask=(uint16_t)((g==first?left:0xffffu)&(g==last?right:0xffffu));
                volatile uint16_t *wd=(volatile uint16_t *)p;
                *wd=ink?(uint16_t)(*wd|mask):(uint16_t)(*wd&~mask);
            }
        }
    }
}

/* The mirrored-E mark (the same shape the kernel splash uses), inside
   logical rows 0-4. */
static void post_draw_logo_pixels(void)
{
    int32_t W=(int32_t)screen_w(),lw,lh,lx,ly,tw;
    lw=W/7;if(lw>96)lw=96;
    if(lpx()==8u&&lw>48)lw=48;      /* 200 lines: the logo keeps to rows 0-4 */
    lh=(lw*3)/4;lx=(W-lw)/2;ly=(int32_t)top_px()+(int32_t)(5u*lpx()-(uint32_t)lh)/2;
    tw=lw/5;if(tw<2)tw=2;
    post_fill_rect(lx+lw-tw,ly,tw,lh,1);              /* right vertical */
    post_fill_rect(lx,ly,lw,tw,1);                    /* top bar */
    post_fill_rect(lx+lw/4,ly+lh/2-tw/2,lw-lw/4,tw,1);/* middle bar, shorter */
    post_fill_rect(lx,ly+lh-tw,lw,tw,1);              /* bottom bar */
}
void post_draw_logo(void)
{
    post_draw_logo_pixels();
    centered(L_TITLE,ATOS_VERSION_STRING);
}

/* ---- check list ---------------------------------------------------------- */
enum {S_WAIT,S_OK,S_FAIL,S_NONE,S_WARN,S_BLANK};
static const char *status_text(uint8_t s)
{
    switch(s){case S_OK:return "[ OK ]";case S_FAIL:return "[FAIL]";case S_NONE:return "[ -- ]";
              case S_WARN:return "[ !! ]";case S_WAIT:return "[ .. ]";default:return "      ";}
}
static void item(uint16_t i,const char *name,const char *value,uint8_t st)
{
    char v[48];unsigned k;
    if(i>=L_LIST_N)return;
    clear_lrow((uint16_t)(L_LIST+i));
    at(col0(),(uint16_t)(L_LIST+i));
    console_puts_thin(name);
    at((uint16_t)(col0()+9u),(uint16_t)(L_LIST+i));
    sput(v,value,sizeof v);
    for(k=slen(v);k<46u;++k)v[k]=' ';
    v[46]=0;
    console_puts_thin(v);
    at((uint16_t)(col0()+LIST_COLS-6u),(uint16_t)(L_LIST+i));
    console_puts_thin(status_text(st));
}
static uint8_t worst(enum diag_result a,enum diag_result b)
{
    if(a==DIAG_FAIL||b==DIAG_FAIL)return S_FAIL;
    if(a==DIAG_PASS||b==DIAG_PASS)return S_OK;
    return S_NONE;
}
static uint8_t of(enum diag_result r){return r==DIAG_PASS?S_OK:r==DIAG_FAIL?S_FAIL:S_NONE;}

#define R_CPU 0u
#define R_MEM 1u
#define R_VIDEO 2u
#define R_CLOCK 3u
#define R_INPUT 4u
#define R_DISK 5u
#define R_ISA 6u
#define R_ISADEV 7u                 /* rows 7-9: up to three PnP devices */
#define R_START 10u
static uint8_t video_note;          /* 1 = card disabled after a failed boot, 2 = unsupported */
void post_video_note(uint8_t why){video_note=why;}

static void row_cpu(void)
{
    char v[48];
    sput(v,cpu_type_name(g_system.cpu_type),sizeof v);
    if(g_system.clock_known){scat(v,"  ",sizeof v);sdec(v,g_system.clock_mhz,sizeof v);scat(v," MHZ",sizeof v);}
    if(g_system.fpu_type==BOOT_FPU_EXTERNAL)scat(v,"  FPU 6888X",sizeof v);
    else if(g_system.fpu_type==BOOT_FPU_INTEGRATED)scat(v,"  FPU",sizeof v);
    scat(v,"  ",sizeof v);scat(v,machine_name(g_system.machine_type),sizeof v);
    item(R_CPU,"CPU",v,worst(post_test_result[T_CPU],post_test_result[T_ROM]));
}
static void row_mem(void)
{
    char v[48];
    sput(v,"ST ",sizeof v);sdec(v,g_system.ram_bytes/1024u,sizeof v);scat(v," KB",sizeof v);
    if(g_system.tt_ram_bytes){scat(v,"   TT ",sizeof v);sdec(v,g_system.tt_ram_bytes/1048576u,sizeof v);scat(v," MB",sizeof v);}
    else scat(v,"   TT NONE",sizeof v);
    item(R_MEM,"MEMORY",v,worst(post_test_result[T_STRAM],post_test_result[T_RAMPAT]));
}
static void row_video(void)
{
    char v[48];uint8_t st=S_OK;
    if(g_system.nova_initialized){
        /* short names: the full ones ("ET4000/W32 FAMILY VOFA/VOLKSFARBEN")
           do not fit the row; F3 HARDWARE shows them */
        sput(v,g_system.nova_chipset==NOVA_CHIP_ET4000_FAMILY?"ET4000":nova_chipset_name(g_system.nova_chipset),sizeof v);
        scat(v,g_system.nova_adapter==NOVA_ADAPTER_VOFA?" ON VOFA":"",sizeof v);
        scat(v,"  ",sizeof v);sdec(v,screen_w(),sizeof v);scat(v,"X",sizeof v);sdec(v,screen_h(),sizeof v);
        scat(v,shifter_chunky()?" 256 COLOURS":" MONO",sizeof v);
    }else{
        sput(v,"SHIFTER ",sizeof v);scat(v,shifter_mode_name((video_mode_t)g_system.video_mode),sizeof v);
        if(video_note==1u){scat(v,"  CARD OFF (FAILED BOOT)",sizeof v);st=S_WARN;}
        else if(video_note==2u){scat(v,"  CARD NOT SUPPORTED",sizeof v);st=S_WARN;}
        else if(post_test_result[T_SHIFTER]==DIAG_FAIL)st=S_FAIL;
    }
    if(g_system.blitter_present)scat(v,g_system.blitter_enabled?"  BLITTER":"  BLITTER OFF",sizeof v);
    item(R_VIDEO,"VIDEO",v,st);
}
static void row_clock(void)
{
    char v[48];const rtc_datetime_t *d=&g_system.datetime;
    sput(v,rtc_type_name(g_system.rtc_type),sizeof v);
    if(g_system.rtc_type!=RTC_NONE&&d->year){
        scat(v,"  ",sizeof v);sdec(v,d->year,sizeof v);scat(v,"-",sizeof v);sdec2(v,d->month,sizeof v);
        scat(v,"-",sizeof v);sdec2(v,d->day,sizeof v);scat(v," ",sizeof v);sdec2(v,d->hour,sizeof v);
        scat(v,":",sizeof v);sdec2(v,d->minute,sizeof v);
    }
    item(R_CLOCK,"CLOCK",v,of(post_test_result[T_RTC]));
}
static void row_input(void)
{
    item(R_INPUT,"INPUT","IKBD KEYBOARD + MOUSE, MFP 68901",
         worst(post_test_result[T_IKBD],post_test_result[T_MFP]));
}
static void mask_list(char *v,uint8_t mask,unsigned cap)
{unsigned i,first=1;for(i=0;i<8u;++i)if(mask&(1u<<i)){if(!first)scat(v,",",cap);sdec(v,i,cap);first=0;}}
static void row_disk(void)
{
    char v[48];uint8_t st=S_OK;
    v[0]=0;
    if(g_system.ide_units){scat(v,"IDE ",sizeof v);mask_list(v,g_system.ide_units,sizeof v);}
    if(g_system.acsi_devices){if(v[0])scat(v,"   ",sizeof v);scat(v,"ACSI ",sizeof v);mask_list(v,g_system.acsi_devices,sizeof v);}
    if(!v[0]){sput(v,"NO HARD DISK FOUND YET",sizeof v);st=S_WARN;}
    item(R_DISK,"DISK",v,st);
}
static void dev_line(char *v,const isa_pnp_dev_t *d,unsigned cap)
{
    char id[8];unsigned k;
    isa_pnp_id_string(d->id,id);
    sput(v,id,cap);scat(v," ",cap);
    {char n[20];unsigned i;for(i=0;i<17u&&d->name[i];++i)n[i]=d->name[i];n[i]=0;scat(v,n,cap);}
    for(k=slen(v);k<27u&&k+1u<cap;++k){v[k]=' ';v[k+1]=0;}
    if(d->problem==ISA_PNP_NO_RESOURCES){scat(v,"NO FREE RESOURCES",cap);return;}
    if(d->problem==ISA_PNP_NOT_ACTIVE){scat(v,"DID NOT ACTIVATE",cap);return;}
    if(d->problem==ISA_PNP_UNSUPPORTED){scat(v,"NOT CONFIGURABLE",cap);return;}
    for(k=0;k<d->nio&&k<2u;++k){if(k)scat(v,",",cap);shex3(v,d->io[k],cap);}
    if(d->irq!=ISA_PNP_NONE){scat(v," IRQ",cap);sdec(v,d->irq,cap);}
    if(d->dma!=ISA_PNP_NONE){scat(v," DMA",cap);sdec(v,d->dma,cap);}
}
static void row_isa(void)
{
    char v[48];unsigned i;uint8_t st;
    switch(g_isa_pnp_state){
    case ISA_PNP_STATE_NOT_RUN: item(R_ISA,"ISA PNP","SCANNING VOFA BUS",S_WAIT);break;
    case ISA_PNP_STATE_NO_BUS:  item(R_ISA,"ISA PNP","NO ISA BUS",S_NONE);break;
    case ISA_PNP_STATE_EMPTY:   item(R_ISA,"ISA PNP","VOFA BUS: NO PNP CARDS",S_NONE);break;
    default:
        sput(v,"VOFA BUS: ",sizeof v);sdec(v,g_isa_pnp.ncards,sizeof v);
        scat(v,g_isa_pnp.ncards==1u?" CARD, ":" CARDS, ",sizeof v);
        sdec(v,g_isa_pnp.nactive,sizeof v);scat(v," OF ",sizeof v);sdec(v,g_isa_pnp.ndevs,sizeof v);
        scat(v," DEVICES ON",sizeof v);
        item(R_ISA,"ISA PNP",v,g_isa_pnp.nactive==g_isa_pnp.ndevs?S_OK:S_WARN);
        break;
    }
    for(i=0;i<3u;++i){
        if(g_isa_pnp_state!=ISA_PNP_STATE_CARDS||i>=g_isa_pnp.ndevs){clear_lrow((uint16_t)(L_LIST+R_ISADEV+i));continue;}
        if(i==2u&&g_isa_pnp.ndevs>3u){
            sput(v,"+ ",sizeof v);sdec(v,(uint32_t)(g_isa_pnp.ndevs-2u),sizeof v);scat(v," MORE - F3 HARDWARE",sizeof v);
            item((uint16_t)(R_ISADEV+i),"",v,S_BLANK);continue;
        }
        dev_line(v,&g_isa_pnp.dev[i],sizeof v);
        st=g_isa_pnp.dev[i].problem==ISA_PNP_OK?S_OK:S_FAIL;
        item((uint16_t)(R_ISADEV+i),"",v,st);
    }
}
static char start_label[40];
static uint8_t start_state=S_BLANK;
static void row_start(void){item(R_START,"START",start_label,start_state);}

void post_isa_scan(void)
{
    g_isa_pnp_state=ISA_PNP_STATE_NOT_RUN;
    row_isa();
    (void)isa_pnp_bios_scan();
    row_isa();
}

/* ---- progress bar, hint, messages --------------------------------------- */
static uint16_t progress_fill;
static uint8_t progress_ready;
/* The loader reports completed bytes/stages, never a timed animation.  One
   bar for the whole boot; only its growing span and the step label change. */
void post_draw_progress(uint16_t percent,const char *label)
{
    uint16_t W=screen_w(),width=LIST_COLS*8u,x=(uint16_t)((W-width)/2u);
    uint16_t bh=lpx()==16u?10u:6u,pad=lpx()==16u?2u:1u;   /* bar inside one logical row */
    uint16_t y=(uint16_t)(top_px()+L_BAR*lpx()+(lpx()-bh)/2u),fill;
    if(percent>100u)percent=100u;
    fill=(uint16_t)((uint32_t)width*percent/100u);
    if(!progress_ready){
        post_fill_rect(x-pad,y-pad,width+2u*pad,bh+2u*pad,1);
        post_fill_rect(x,y,width,bh,0);
        progress_fill=0;progress_ready=1;
    }
    if(fill>progress_fill){
        post_fill_rect(x+progress_fill,y,fill-progress_fill,bh,1);
        progress_fill=fill;
    }
    /* the step goes into the START row; under the bar only the percentage */
    {char t[8];t[0]=0;sdec(t,percent,sizeof t);scat(t," %",sizeof t);centered(L_LABEL,t);}
    if(label){sput(start_label,label,sizeof start_label);}
    start_state=percent>=100u?S_OK:S_WAIT;
    row_start();
}
uint16_t post_status_row(void){return lrow(L_STATUS);}
/* A boot error: the message goes on the status row, START shows [FAIL]. */
void post_status_line(void)
{
    clear_lrow(L_STATUS);at(col0(),L_STATUS);
    start_state=S_FAIL;row_start();
    at(col0(),L_STATUS);
}
void post_notice(const char *text){centered(L_STATUS,text);}

void post_begin_boot(void)
{
    /* Keep the logo and the check list; drop the F-keys and the hint. */
    clear_lrow(L_HINT);clear_lrow(L_KEYS);clear_lrow(L_STATUS);
    post_fill_rect(0,(int)(top_px()+L_BAR*lpx()),screen_w(),lpx(),0);
    progress_ready=0;progress_fill=0;
    post_draw_progress(0u,"SCANNING BOOT DEVICE");
}

/* Direct F-key shortcuts on the bottom row. */
void post_draw_choices(uint8_t selected)
{
    static const char *const items[7]={
        "F1 SETUP","F2 TESTS","F3 HARDWARE","F4 BOOT",
        "F5 TOS","F10 SAVE","CONTINUE"};
    char line[96];uint8_t i;
    line[0]=0;
    /* Inverse video is invisible on the black ROM background, so the
       selection is bracketed instead. */
    for(i=0u;i<7u;++i){
        if(i)scat(line,"  ",sizeof line);
        if(i==selected)scat(line,"[",sizeof line);
        scat(line,items[i],sizeof line);
        if(i==selected)scat(line,"]",sizeof line);
    }
    centered(L_KEYS,line);
}

void post_draw_countdown(uint8_t seconds)
{
    char t[64];
    sput(t,"STARTING IN ",sizeof t);sdec(t,seconds,sizeof t);
    scat(t," S  -  ANY KEY OPENS THE BIOS MENU",sizeof t);
    centered(L_HINT,t);
}
void post_clear_hint(void){clear_lrow(L_HINT);}

void post_run(void)
{
    console_clear();
    post_draw_logo();
    progress_ready=0;
    post_run_tests();
    row_cpu();row_mem();row_video();row_clock();row_input();row_disk();row_isa();
    if(!start_label[0])sput(start_label,"WAITING",sizeof start_label);
    row_start();
    post_draw_choices(0);
    if(post_tests_failed())
        centered(L_HINT,"*** A SELF-TEST FAILED - F2 TESTS / F4 BOOT ***");
}

void post_boot_progress(uint16_t percent,const char *label)
{
    /* The boot screen is drawn once (post_run) and never cleared again: from
       here on only the bar, the step label and the START row change. */
    post_draw_progress(percent,label);
}
