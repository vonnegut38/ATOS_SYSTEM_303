/* ARABENCH.APP - native ATOS twin of ARABENCH.PRG (aramis_v5/bench).
 *
 * Same tests and the same units as the TOS program, so the two result files
 * can be laid side by side:
 *   ST-RAM / TT-RAM   write, read, copy (KB/s) on a 256 KB block
 *                     (ATOS_CALL_ALLOC with prefer_tt 0 / 1; the block's
 *                      address decides which RAM it really is)
 *   GFX               SYSTEM.GFX broker: fill 100x100, copy 128x128, glyph
 *                     (operations/s, the path every ATOS window uses)
 *   PCI               raw write/read KB/s on the first PCI display device's
 *                     memory BAR, taken from the ROM PnP scan (HW_REPORT)
 *   DISK              ATOS_CALL_SAVE 1 MB file, ATOS_CALL_OPEN/READ back (KB/s)
 * Timing: ATOS_CALL_HIRES_CLOCK (12288 counts/s).  Every memory test runs for
 * at least 0.5 s.  Results go to the console and to \ARABENCH.TXT.
 */
#include "gui_app.h"
#include "hw_report.h"

#define HZ 12288u
#define MIN_COUNTS (HZ/2u)
#define BLOCK (256u*1024u)
#define DISK_SIZE (1024u*1024u)

static char out[2048];
static unsigned outn;
static gui_message_t reply;
static int32_t broker;
static hw_report_t hw;

static void put(const char *s){gui_call(1,0,0,(void *)s,0);while(*s&&outn+1<sizeof(out))out[outn++]=*s++;out[outn]=0;}
static void putn(uint32_t n){char d[12];number(d,n);put(d);}
static void puthex(uint32_t v,unsigned digits){static const char h[]="0123456789ABCDEF";char t[9];unsigned i;
    for(i=0;i<digits;i++){t[i]=h[(v>>(4u*(digits-1u-i)))&15u];}
    t[digits]=0;put(t);}
static void line(const char *name,uint32_t value,const char *unit){
    unsigned l=0;put(name);while(name[l])l++;while(l++<22u)put(" ");putn(value);put(" ");put(unit);put("\n");}
/* KB/s from bytes and hires counts without overflow (bytes up to ~300 MB). */
static uint32_t kbps(uint32_t bytes,uint32_t counts){if(!counts)counts=1;return (bytes>>10)*HZ/counts;}
static uint32_t perS(uint32_t n,uint32_t counts){if(!counts)counts=1;return n*HZ/counts;}

/* ---- memory ------------------------------------------------------------- */
static void fill(volatile uint32_t *p,uint32_t bytes,uint32_t v){
    uint32_t n=bytes>>5;
    while(n--){p[0]=v;p[1]=v;p[2]=v;p[3]=v;p[4]=v;p[5]=v;p[6]=v;p[7]=v;p+=8;}
}
static uint32_t sum(const volatile uint32_t *p,uint32_t bytes){
    uint32_t n=bytes>>5,s=0;
    while(n--){s+=p[0];s^=p[1];s+=p[2];s^=p[3];s+=p[4];s^=p[5];s+=p[6];s^=p[7];p+=8;}
    return s;
}
/* movem.l copy, 40 bytes per step (ARABENCH.PRG uses 48; a5/a6 are not ours here) */
static void copy(void *dst,const void *src,uint32_t bytes){
    register const void *s __asm__("a0")=src;register void *d __asm__("a1")=dst;register uint32_t n __asm__("d0")=bytes/40u;
    __asm__ __volatile__(
        "1: movem.l (%0)+,%%d1-%%d7/%%a2-%%a4\n\t"
        "movem.l %%d1-%%d7/%%a2-%%a4,(%1)\n\t"
        "lea 40(%1),%1\n\t"
        "subq.l #1,%2\n\t"
        "bne.s 1b"
        :"+a"(s),"+a"(d),"+d"(n)::"d1","d2","d3","d4","d5","d6","d7","a2","a3","a4","memory");
}
static volatile uint32_t sink;
static void ram_test(const char *tag,unsigned prefer_tt)
{
    char name[24];uint32_t t0,t,bytes;int32_t p=gui_call(16,BLOCK*2u,prefer_tt,0,0);uint8_t *a;
    if(p<=0||((uint32_t)p>=0x01000000u)!=(prefer_tt!=0u)){
        put(tag);put(": not available\n");if(p>0)gui_call(17,0,0,(void *)(uintptr_t)(uint32_t)p,0);return;}
    a=(uint8_t *)(uintptr_t)(uint32_t)p;
    put(tag);put(" block at $");puthex((uint32_t)p,8);put("\n");
    copytext(name,tag,sizeof name);
    t0=hires();bytes=0;do{fill((volatile uint32_t *)a,BLOCK,bytes);bytes+=BLOCK;t=hires()-t0;}while(t<MIN_COUNTS);
    copytext(name+6," write",18);line(name,kbps(bytes,t),"KB/s");
    t0=hires();bytes=0;do{sink+=sum((volatile uint32_t *)a,BLOCK);bytes+=BLOCK;t=hires()-t0;}while(t<MIN_COUNTS);
    copytext(name+6," read",18);line(name,kbps(bytes,t),"KB/s");
    t0=hires();bytes=0;do{copy(a+BLOCK,a,BLOCK-BLOCK%40u);bytes+=BLOCK-BLOCK%40u;t=hires()-t0;}while(t<MIN_COUNTS);
    copytext(name+6," copy",18);line(name,kbps(bytes,t),"KB/s");
    gui_call(17,0,0,a,0);
}

/* ---- graphics: an ordinary ATOS window ----------------------------------
   Same path every application uses: draw lists (GFX_BATCH, 32 items) into
   our own window, presented with GFX_CONTENT.  Counted per drawn item. */
#define GFX_BATCH 18u
#define GFX_WINDOW 20u
#define GFX_TITLE 21u
#define GFX_CONTENT 29u
#define GFX_VIDEO_MODE 30u
#define WIN_W 400u
#define WIN_H 300u
static gui_draw_t list[32];
static int32_t gfx(uint32_t op,uint32_t a,uint32_t b,uint32_t c)
{
    uint32_t t0=hires();
    if(send((uint32_t)broker,op,a,b,c))return -1;
    for(;;){                            /* window events from the WM are dropped */
        if(!receive(&reply,0)){if(reply.sender==(uint32_t)broker)return (int32_t)reply.v[1];continue;}
        if(hires()-t0>2u*HZ)return -1;
        pause_tick();
    }
}
static void gfx_run(const char *name,uint16_t kind,uint16_t w,uint16_t h,const char *text)
{
    uint32_t t0,t,n=0;unsigned i;
    for(i=0;i<32u;i++){gui_draw_t *d=&list[i];zero(d,sizeof *d);d->kind=kind;
        d->x=(int16_t)(8+(i*37u)%(WIN_W-16u-w));d->y=(int16_t)(4+(i*23u)%(WIN_H-24u-h));
        d->w=w;d->h=h;d->color=(uint16_t)(i&1u);d->background=(uint16_t)(!(i&1u));if(text)copytext(d->text,text,sizeof d->text);}
    t0=hires();
    do{if(gfx(GFX_BATCH,(uint32_t)(uintptr_t)list,32u,0)<0||gfx(GFX_CONTENT,WIN_H-16u,0,0)<0){put(name);put(": request failed\n");return;}
       n+=32u;t=hires()-t0;}while(t<MIN_COUNTS);
    line(name,perS(n,t),"/s");
}
static void gfx_test(void)
{
    int32_t v;
    broker=lookup("SYSTEM.GFX");
    if(broker<0){put("GFX: SYSTEM.GFX not available\n");return;}
    v=gfx(GFX_VIDEO_MODE,0,0,0);
    if(v>0){put("GFX ");putn((uint32_t)v>>16);put("x");putn((uint32_t)v&0xffffu);put(" planes ");putn((uint32_t)gfx(35u,0,0,0));put("\n");}
    if(gfx(GFX_WINDOW,(200u<<16)|120u,(WIN_W<<16)|WIN_H,0)<0){put("GFX: no window\n");return;}
    (void)gfx(GFX_TITLE,(uint32_t)(uintptr_t)"ARABENCH",0,0);
    gfx_run("GFX box 100x100",GUI_FILL,100u,100u,0);
    gfx_run("GFX frame 200x100",GUI_FRAME,200u,100u,0);
    gfx_run("GFX text 32 chars",GUI_TEXT,256u,16u,"ARAMIS 68040 PCI BENCH 0123456");
}

/* ---- PCI framebuffer (Aramis v5 option) --------------------------------- */
static void pci_test(void)
{
    unsigned i,j;
    if(hw.magic!=HWREPORT_MAGIC||hw.version<2u||hw.size<sizeof(hw)){put("PCI: not reported by this kernel\n");return;}
    if(hw.pci_state!=HW_PCI_DEVICES){put(hw.pci_state==HW_PCI_EMPTY?"PCI: PLX 9054, no card\n":"PCI: no PCI option\n");return;}
    put("PCI: ");putn(hw.pci_n);put(" device(s)\n");
    for(i=0;i<hw.pci_n&&i<HWREPORT_PCI;i++){
        const hw_pci_dev_t *d=&hw.pci[i];
        put("  ");puthex(d->vendor,4);put(":");puthex(d->device,4);put(" class ");puthex(d->class_rev>>8,6);put("\n");
    }
    for(i=0;i<hw.pci_n&&i<HWREPORT_PCI;i++){
        const hw_pci_dev_t *d=&hw.pci[i];
        if((d->class_rev>>24)!=0x03u)continue;            /* display controller */
        for(j=0;j<d->nranges&&j<3u;j++){
            volatile uint32_t *fb;uint32_t t0,t,bytes,blk;
            if(d->is_io[j]||d->size[j]<65536u)continue;
            /* the card may be the screen (RADEON.SYS): test 12 MB in, past the
               largest visible frame (1920x1200x32 = 9 MB), when the window allows */
            {uint32_t off=d->size[j]>=(32u<<20)?(12u<<20):0u;
             fb=(volatile uint32_t *)(uintptr_t)(d->base[j]+off);blk=d->size[j]-off>BLOCK?BLOCK:d->size[j]-off;
             put("PCI FB at $");puthex(d->base[j]+off,8);put("\n");}
            t0=hires();bytes=0;do{fill(fb,blk,bytes);bytes+=blk;t=hires()-t0;}while(t<MIN_COUNTS);
            line("PCI FB write",kbps(bytes,t),"KB/s");
            t0=hires();bytes=0;do{sink+=sum(fb,blk);bytes+=blk;t=hires()-t0;}while(t<MIN_COUNTS);
            line("PCI FB read",kbps(bytes,t),"KB/s");
            return;
        }
    }
    put("PCI: no display device with a memory window\n");
}

/* ---- disk --------------------------------------------------------------- */
static void disk_test(void)
{
    static const char path[]="\\ARABENCH.DAT";
    int32_t p=gui_call(16,DISK_SIZE,1u,0,0),fd,r;uint8_t *b;uint32_t t0,t,i,total;
    if(p<=0){put("DISK: no buffer\n");return;}
    b=(uint8_t *)(uintptr_t)(uint32_t)p;for(i=0;i<DISK_SIZE;i+=4)*(uint32_t *)(b+i)=i*2654435761u;
    t0=hires();r=gui_call(60,DISK_SIZE,0,(void *)path,b);t=hires()-t0;
    if(r<0){put("DISK: save failed\n");gui_call(17,0,0,b,0);return;}
    line("DISK write 1 MB",kbps(DISK_SIZE,t),"KB/s");
    fd=gui_call(2,0,0,(void *)path,0);
    if(fd<0){put("DISK: open failed\n");gui_call(17,0,0,b,0);return;}
    t0=hires();total=0;
    for(;;){r=gui_call(3,(uint32_t)fd,65536u,b,0);if(r<=0)break;total+=(uint32_t)r;}
    t=hires()-t0;gui_call(4,(uint32_t)fd,0,0,0);
    line("DISK read",kbps(total,t),"KB/s");
    if(total!=DISK_SIZE){put("DISK: read ");putn(total);put(" bytes\n");}
    gui_call(51,0,0,(void *)path,0);
    gui_call(17,0,0,b,0);
}

int app_main(void)
{
    uint32_t info[6];
    put("ARABENCH 1.0 (ATOS native)\n");
    if(gui_call(94,sizeof(hw),0,&hw,0))hw.magic=0;
    if(!gui_call(12,0,0,info,0)){put("RAM free: ST ");putn(info[4]>>10);put(" KB, TT ");putn(info[5]>>10);put(" KB\n");}
    ram_test("ST-RAM",0u);
    ram_test("TT-RAM",1u);
    (void)gui_call(60,outn,0,(void *)"\\ARABENCH.TXT",out);
    (void)gui_call(60,outn,0,(void *)"\\ARABENCH.TXT",out);
    gfx_test();
    (void)gui_call(60,outn,0,(void *)"\\ARABENCH.TXT",out);   /* saved before PCI: a bad window would end us */
    disk_test();
    (void)gui_call(60,outn,0,(void *)"\\ARABENCH.TXT",out);
    pci_test();
    put("ARABENCH DONE\n");
    (void)gui_call(60,outn,0,(void *)"\\ARABENCH.TXT",out);
    return 0;
}
