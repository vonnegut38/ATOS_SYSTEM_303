#include "kernel_video.h"
#include "kgfx_planar4.h"
#include "kgfx_present16.h"
#include "kernel_graphics.h"
#include "kernel_memory.h"
/* Comparing against ST-RAM avoids slow VRAM reads and writes. Each dirty
 * scanline is bounded in word units; no scan happens on an idle frame.
 *
 * The geometry follows the active adapter mode: the Shifter and the ET4000
 * mono modes all store one byte per 8 pixels, so the compositor's front buffer
 * is width/8 bytes per row.  Both the Shifter profile (640x400) and the adapter
 * modes (640x480 view 640x400, 800x600, 1024x768) feed the same code. */
static const volatile uint8_t *front;
static volatile uint8_t *card;
/* Shadow copy of the card image. Allocated lazily from the kernel heap only
   when a VOFA adapter is actually activated, so machines without the card pay
   zero RAM for it. */
static uint16_t *shadow;
static uint32_t shadow_bytes;
/* Per-row damage map, in 16-bit words: up to KVIDEO_SPANS disjoint [lo..hi)
   ranges, kept sorted and merged.  ONE [left,right) pair per row turned a
   window OUTLINE into a scan of the whole interior: the left and right edges
   widened the single range to span the window (a 600x400 border scanned 245 KB
   instead of ~5.6 KB).  Empty rows have row_span_n == 0. */
#define KVIDEO_SPANS 8u
static uint16_t *row_span_lo,*row_span_hi;   /* [mode_h*KVIDEO_SPANS] words */
static uint8_t *row_span_n;                  /* damaged range count per row */
/* Tryb 4 bpp PLANARNY (VOFA_MODE_640_4): obraz trzeba konwertowac z 8 bpp
   chunky do czterech planow, a nie kopiowac slowami jak tryby ST/mono. */
static uint8_t mode_planar4;
/* Tryb 16 bpp HICOLOR (VOFA_MODE_800_16): 5:6:5 pakowane, 2 bajty na piksel. */
static uint8_t mode_packed16;
/* 32 bpp xRGB (PCI cards, RADEON.SYS): one 32-bit store per pixel; the card's
   aperture byte swapper turns the big-endian store into its little-endian
   pixel.  pal32 follows the system palette like pal565. */
static uint8_t mode_packed32;
static uint32_t pal32[256];
/* Paleta 256 -> 5:6:5 dla trybu 16 bpp.  Nalezy do TEJ warstwy, bo tylko ona
   konwertuje obraz; kernel_graphics wola kvideo_set_palette565() przy kazdej
   zmianie palety systemowej.  Dzieki temu konwerter jest inline z naglowka
   (kgfx_present16.h) i test warstwy wideo nie musi linkowac kernel_graphics.c. */
static uint16_t pal565[256];
/* Tablica 256 -> 16 dla trybu 4 bpp (16 kolorow).  Budowana leniwie przy
   pierwszym uzyciu po zmianie palety.  Indeksy 0..15 zostaja BEZ ZMIAN, zeby
   kolory systemowe (tekst, tlo, ramki) byly dokladne; wyzsze mapujemy na
   najblizszy z 16 wpisow (odleglosc w 5:6:5 z waga oka). */
static uint8_t map16[256];
static uint8_t map16_dirty=1u;
static uint16_t row_capacity;
static uint16_t mode_w=640u,mode_h=400u,mode_pitch=80u; /* pitch: bytes/row */
static uint8_t mode_bpp=1u;                              /* 1 = planar, 8 = chunky */
static uint8_t full,pending;
/* Colour monitor on the Shifter (a Mega ST without the card, or a failed card
   boot): the desktop is a 640x400 mono frame, which the colour Shifter cannot
   show.  It stays in ST-RAM as the front buffer and every flush presents it in
   medium resolution (640x200, 2 planes) on a frame of its own: lines 2r and
   2r+1 become planes 0 and 1 of line r, so a pixel is 0 (both paper), 3 (both
   ink) or 1/2 (one of each) - the palette gives those a mid tone, which keeps
   one-pixel lines and the 16-pixel text readable at half height.  The copy is
   one word move per plane word: no bit shuffling. */
static uint8_t cshift,cs_check;
static volatile uint16_t *cs_frame;           /* medium frame, ST-RAM, 256-aligned */
static uint16_t cs_pal[2]={0x000u,0xfffu};     /* system entries 0/1 (12-bit RGB) */
/* Damaged row range, so a flush touches only the rows that changed instead of
   walking every scanline (768 of them at 1024x768) on each small repaint. */
static unsigned row_min=400u,row_max;
uint32_t kvideo_dbg_active,kvideo_dbg_calls,kvideo_dbg_copies;
uint32_t kdbg_dmg_px,kdbg_flush_words,kdbg_flush_calls,kdbg_flush_area;

static uint16_t row_words(void){return (uint16_t)(mode_pitch>>1);}

/* The card hangs off the 68000 bus, so a 16-bit store puts the HIGH byte at the
   lower address.  On the big-endian target the native store already produces
   exactly that, which is why the fast path can stay one wide access per
   word/pair.  On a little-endian host (the host test) the same native store
   would swap the bytes, so the two bytes are written explicitly instead - the
   VRAM byte contract stays checked rather than becoming an artefact of the
   toolchain.  Byte stores are order-independent, so the fallback is correct on
   any host; it is only skipped when big endian is known at compile time. */
#if defined(__BYTE_ORDER__)&&(__BYTE_ORDER__==__ORDER_BIG_ENDIAN__)
#define KVIDEO_CARD_BIG_ENDIAN 1u
#else
#define KVIDEO_CARD_BIG_ENDIAN 0u
#endif
static void card_put16(volatile uint8_t *card,unsigned offset,uint16_t v)
{
#if KVIDEO_CARD_BIG_ENDIAN
 *(volatile uint16_t *)(card+offset*2)=v;
#else
 card[offset*2]=(uint8_t)(v>>8);card[offset*2+1]=(uint8_t)v;
#endif
}
static __attribute__((unused)) void card_put32(volatile uint8_t *card,unsigned offset,uint16_t lo,uint16_t hi)
{
#if KVIDEO_CARD_BIG_ENDIAN
 *(volatile uint32_t *)(card+offset*2)=((uint32_t)lo<<16)|(uint32_t)hi;
#else
 card[offset*2]=(uint8_t)(lo>>8);card[offset*2+1]=(uint8_t)lo;
 card[offset*2+2]=(uint8_t)(hi>>8);card[offset*2+3]=(uint8_t)hi;
#endif
}

static void damage_clear_rows(void)
{
 uint16_t y;
 if(!row_span_n)return;
 for(y=0;y<mode_h;y++)row_span_n[y]=0;
 row_min=mode_h;row_max=0;
}
/* Insert [first,last) into the damaged set of one row, merging anything it
   touches and keeping the list sorted.  When all KVIDEO_SPANS ranges are in
   use the pair with the smallest gap is bridged - that widens the scan by the
   gap, but never loses a change (an "emergency widen", as the audit asked). */
static void span_add(uint16_t y,uint16_t first,uint16_t last)
{
 uint16_t *lo=row_span_lo+(uint32_t)y*KVIDEO_SPANS;
 uint16_t *hi=row_span_hi+(uint32_t)y*KVIDEO_SPANS;
 uint8_t n=row_span_n[y],i,j;
 if(first>=last)return;
 for(;;){
  for(i=0;i<n;){
   if(last<lo[i]||first>hi[i]){++i;continue;}
   if(lo[i]<first)first=lo[i];
   if(hi[i]>last)last=hi[i];
   for(j=i;j+1u<n;++j){lo[j]=lo[j+1u];hi[j]=hi[j+1u];}
   --n;
  }
  if(n<KVIDEO_SPANS)break;
  {uint8_t best=0;uint32_t bg=0xffffffffu;
   for(i=0;i+1u<n;++i){uint32_t gap=(uint32_t)lo[i+1u]-(uint32_t)hi[i];if(gap<bg){bg=gap;best=i;}}
   hi[best]=hi[best+1u];
   for(j=best+1u;j+1u<n;++j){lo[j]=lo[j+1u];hi[j]=hi[j+1u];}
   --n;}
 }
 for(i=0;i<n&&lo[i]<first;++i){}
 for(j=n;j>i;--j){lo[j]=lo[j-1u];hi[j]=hi[j-1u];}
 lo[i]=first;hi[i]=last;
 row_span_n[y]=(uint8_t)(n+1u);
}

static int damage_rows_ensure(uint16_t rows)
{
 if(rows<=row_capacity)return 1;
 if(row_span_lo){kmem_free(row_span_lo,KMEM_OWNER_KERNEL);row_span_lo=0;}
 if(row_span_hi){kmem_free(row_span_hi,KMEM_OWNER_KERNEL);row_span_hi=0;}
 if(row_span_n){kmem_free(row_span_n,KMEM_OWNER_KERNEL);row_span_n=0;}
 row_capacity=0;
 {uint32_t spans=(uint32_t)rows*KVIDEO_SPANS;
  row_span_lo=(uint16_t *)kmem_alloc(spans*(uint32_t)sizeof(uint16_t),4u,KMEM_OWNER_KERNEL,KMEM_READ|KMEM_WRITE,0);
  row_span_hi=(uint16_t *)kmem_alloc(spans*(uint32_t)sizeof(uint16_t),4u,KMEM_OWNER_KERNEL,KMEM_READ|KMEM_WRITE,0);
  row_span_n=(uint8_t *)kmem_alloc(rows,4u,KMEM_OWNER_KERNEL,KMEM_READ|KMEM_WRITE,0);}
 if(!row_span_lo||!row_span_hi||!row_span_n){
  if(row_span_lo){kmem_free(row_span_lo,KMEM_OWNER_KERNEL);row_span_lo=0;}
  if(row_span_hi){kmem_free(row_span_hi,KMEM_OWNER_KERNEL);row_span_hi=0;}
  if(row_span_n){kmem_free(row_span_n,KMEM_OWNER_KERNEL);row_span_n=0;}
  return 0;}
 row_capacity=rows;
 return 1;
}

static int shadow_ensure(void)
{
 uint32_t need=(uint32_t)mode_pitch*(uint32_t)mode_h;
 /* the 16/32 bpp presenters convert whole damaged rows and never compare, so
    they need no card-sized shadow (32 bpp 1920x1200 would be 9 MB) */
 if(mode_packed16||mode_packed32)need=16u;
 if(shadow&&shadow_bytes>=need)return 1;
 if(shadow){kmem_free(shadow,KMEM_OWNER_KERNEL);shadow=0;shadow_bytes=0;}
 /* TT-RAM: cien jest czystym cache'em CPU (porownanie slow i zapis tylko
    zmian do karty), bez DMA i bez blittera.  W 8 bpp to 480000 B, czyli
    ponad 10% ST-RAM, a na akceleratorze TT-RAM jest szybszy od ST. */
 shadow=(uint16_t *)kmem_alloc(need,16u,KMEM_OWNER_KERNEL,KMEM_READ|KMEM_WRITE,1);
 if(!shadow)return 0;
 shadow_bytes=need;
 return 1;
}

void kvideo_reset(const volatile uint8_t *screen)
{
 front=screen;card=0;full=0;pending=0;damage_clear_rows();
 if(cshift)full=1;
}
/* 12-bit 0xRGB (4 bits a gun) -> Shifter 0x0RGB (3 bits a gun, Mega ST) */
static uint16_t cs_st_colour(uint16_t c)
{return (uint16_t)(((c>>1)&0x700u)|((c>>1)&0x070u)|((c>>1)&0x007u));}
static void cs_palette(void)
{
 volatile uint16_t *pal=(volatile uint16_t *)(uintptr_t)0xffff8240UL;
 uint16_t a=cs_st_colour(cs_pal[0]),b=cs_st_colour(cs_pal[1]),m;
 m=(uint16_t)((((a&0x700u)+(b&0x700u))>>1&0x700u)|(((a&0x070u)+(b&0x070u))>>1&0x070u)|
              (((a&0x007u)+(b&0x007u))>>1&0x007u));
 if(pal[0]!=a)pal[0]=a;
 if(pal[1]!=m)pal[1]=m;
 if(pal[2]!=m)pal[2]=m;
 if(pal[3]!=b)pal[3]=b;
}
int kvideo_colour_shifter_active(void){return cshift;}
/* After the card path: a colour monitor (MFP GPIP 7 high) and no card -> the
   medium-resolution presenter.  Returns 1 when it took over the screen. */
int kvideo_colour_shifter_auto(void)
{
 uint8_t *raw;
 if(card||cshift)return cshift;
 if(!(*(volatile uint8_t *)(uintptr_t)0xfffffa01UL&0x80u))return 0;   /* mono monitor */
 if(mode_w!=640u||mode_h!=400u||mode_bpp!=1u)return 0;
 if(!damage_rows_ensure(mode_h))return 0;
 raw=(uint8_t *)kmem_alloc(32000u,256u,KMEM_OWNER_KERNEL,KMEM_READ|KMEM_WRITE,0);
 if(!raw)return 0;
 if((uint32_t)(uintptr_t)raw>=0x01000000UL){                  /* the Shifter sees ST-RAM only */
  (void)kmem_free(raw,KMEM_OWNER_KERNEL);return 0;}
 cs_frame=(volatile uint16_t *)(void *)raw;
 cshift=1u;full=1;pending=0;damage_clear_rows();
 cs_palette();
 *(volatile uint8_t *)(uintptr_t)0xffff8260UL=1u;            /* medium */
 kvideo_shifter_base((const volatile uint8_t *)cs_frame);
 return 1;
}
/* Present the damaged row pairs (all of them on a full repaint).  Every 64th
   flush also compares the whole frame: the kernel console and a few direct
   writers paint the front buffer without reporting damage. */
static void cs_present(void)
{
 const volatile uint32_t *src=(const volatile uint32_t *)front;
 unsigned r,g;
 if(!front||!cs_frame)return;
 cs_palette();
 if(++cs_check>=64u){cs_check=0;full=1;}
 if(!full&&!pending)return;
 for(r=0;r<200u;++r){
  const volatile uint32_t *a,*b;volatile uint32_t *d;
  if(!full&&!row_span_n[2u*r]&&!row_span_n[2u*r+1u])continue;
  a=src+(uint32_t)r*40u;b=a+20u;d=(volatile uint32_t *)(void *)(cs_frame+(uint32_t)r*80u);
  /* 40 words a source line; each word pair of the destination is
     (line 2r word, line 2r+1 word): plane 0, plane 1 */
  for(g=0;g<20u;++g){
   uint32_t wa=a[g],wb=b[g];
   d[2u*g]=(wa&0xffff0000u)|(wb>>16);
   d[2u*g+1u]=(wa<<16)|(wb&0x0000ffffu);
  }
 }
 full=0;pending=0;damage_clear_rows();
}
int kvideo_is_vofa(void){return card!=0;}
const void *kvideo_front(void){return (const void *)front;}
const void *kvideo_scanout(void){return (const void *)card;}
uint8_t kvideo_mode_bpp(void){return mode_bpp;}
uint16_t kvideo_mode_width(void){return mode_w;}
uint16_t kvideo_mode_height(void){return mode_h;}
/* Adopt a mode before (or after) the adapter scans it out.  The row arrays and
   the shadow are resized to the new geometry; the next flush repaints all of
   it, which is exactly what a mode switch needs. */
void kvideo_set_mode_format(uint16_t width,uint16_t height,uint8_t bpp)
{
 if(width<16u)width=16u;
 if(height<16u)height=16u;
 if(width==mode_w&&height==mode_h&&mode_bpp==bpp&&row_span_lo)return;
 if(!damage_rows_ensure(height))return;
 mode_w=width;mode_h=height;mode_bpp=bpp;
 /* 8 bpp chunky: one byte per pixel, so the pitch is the pixel width. */
 /* 4 bpp PLANARNY: wiersz karty to 4 bajty na grupe 8 pikseli. */
 mode_planar4=(uint8_t)(bpp==4u);
 mode_packed16=(uint8_t)(bpp==16u);
 mode_packed32=(uint8_t)(bpp==32u);
 mode_pitch=(uint16_t)((bpp==8u)?width:(mode_packed32?((uint32_t)width*4u):(mode_packed16?((uint32_t)width*2u):(mode_planar4?(((width+7u)/8u)*4u):((width+7u)/8u)))));
 if(card)(void)shadow_ensure();
 full=1;pending=0;damage_clear_rows();
}
int kvideo_activate_vofa(volatile uint8_t *vram)
{
 if(!shadow_ensure())return 0; /* no shadow -> stay on Shifter */
 if(!damage_rows_ensure(mode_h))return 0; /* no damage map -> cannot flush */
 card=vram;full=1;pending=0;damage_clear_rows();kvideo_dbg_active=1u;return 1;
}
void kvideo_set_mode(uint16_t width,uint16_t height){kvideo_set_mode_format(width,height,1u);}
void kvideo_deactivate_vofa(void){if(card){card=0;full=1;pending=0;}}
void kvideo_select(const volatile uint8_t *screen)
{
 if(front==screen)return;
 front=screen;
 if(card||cshift)full=1;else kvideo_shifter_base(screen);
}
void kvideo_damage(int32_t x,int32_t y,int32_t w,int32_t h)
{
 unsigned first,last,end,pixel_shift;uint16_t maxw;
 if((!card&&!cshift)||!row_span_lo||w<=0||h<=0||x>=(int32_t)mode_w||y>=(int32_t)mode_h)return;
 if(x<0){if(x<=-w)return;w+=x;x=0;}
 if(y<0){if(y<=-h)return;h+=y;y=0;}
 if(w>(int32_t)mode_w-x)w=(int32_t)mode_w-x;
 if(h>(int32_t)mode_h-y)h=(int32_t)mode_h-y;
 maxw=mode_bpp==1u?row_words():(uint16_t)(mode_w>>1);
 pixel_shift=mode_bpp==1u?4u:1u;   /* chunky 8 bpp front for every colour depth */
 first=(unsigned)x>>pixel_shift;
 last=((unsigned)(x+w)+(1u<<pixel_shift)-1u)>>pixel_shift;end=(unsigned)(y+h);
 if(last>maxw)last=maxw;
 if(first>=last)return;
 pending=1;
 kdbg_dmg_px+=(uint32_t)w*(uint32_t)h;
 {unsigned start=(unsigned)y;
  if(start<row_min)row_min=start;
  if(end>row_max)row_max=end;
  for(; (unsigned)y<end;y++)span_add((uint16_t)y,(uint16_t)first,(uint16_t)last);}
}
static int (*flush_gate)(void);
static uint8_t flush_gated;
void kvideo_set_flush_gate(int (*gate)(void)){flush_gate=gate;}
volatile uint8_t *kvideo_card8(uint16_t *pitch)
{
 if(!card||mode_bpp!=8u)return 0;
 if(pitch)*pitch=mode_pitch;
 return card;
}
void kvideo_set_palette565(uint8_t index,uint16_t color12)
{
 pal565[index]=kgfx_rgb12_to_565(color12);
 {uint32_t r=(color12>>8)&15u,g=(color12>>4)&15u,b=color12&15u;
  pal32[index]=(r*17u)<<16|(g*17u)<<8|(b*17u);}
 /* 16/32 bpp: the colour is in the pixel, so a palette change repaints */
 if((mode_packed16||mode_packed32)&&card)full=1;
 map16_dirty=1u;
 if(index<2u)cs_pal[index]=color12;
 /* kgfx_set_palette() has just written the Shifter entry: on the colour
    presenter entries 0-3 are the paper/mid/ink ramp, not system colours */
 if(cshift&&index<4u)cs_palette();
}
static void rebuild_map16(void)
{
 unsigned i,k;
 for(i=0;i<256u;++i){
  if(i<16u){map16[i]=(uint8_t)i;continue;}   /* systemowe BEZ ZMIAN */
  {unsigned best=0;uint32_t bestd=0xffffffffu;
   for(k=0;k<16u;++k){
    int dr=(int)((pal565[i]>>11)&31u)-(int)((pal565[k]>>11)&31u);
    int dg=(int)((pal565[i]>>5)&63u)-(int)((pal565[k]>>5)&63u);
    int db=(int)(pal565[i]&31u)-(int)(pal565[k]&31u);
    uint32_t d=(uint32_t)(dr*dr*4+dg*dg*2+db*db*4);
    if(d<bestd){bestd=d;best=k;}
   }
   map16[i]=(uint8_t)best;}
 }
 map16_dirty=0u;
}

uint32_t kdbg_vflush_cyc,kdbg_vflush_max,kdbg_vring[16],kdbg_vring_i;
static void kvideo_flush_inner(void);
void kvideo_flush(void)
{
    extern uint32_t kernel_user_hires_clock(void);
    uint32_t t0,a0=kdbg_flush_area;
    /* Time only flushes that have something to do: the main loop calls this
       on every pass, and timing the empty calls buried the real cost. */
    if(card&&!full&&!pending&&!flush_gated){++kvideo_dbg_calls;++kdbg_flush_calls;return;}
    t0=kernel_user_hires_clock();
    kvideo_flush_inner();
    t0=kernel_user_hires_clock()-t0;kdbg_vflush_cyc+=t0;if(t0>kdbg_vflush_max)kdbg_vflush_max=t0;
    /* ring of the last 16 flushes that did work: hi16 = hires, lo16 = words/16 */
    if(kdbg_flush_area!=a0){kdbg_vring[kdbg_vring_i++&15u]=(t0<<16)|((kdbg_flush_area-a0)>>4);}
}
/* One-off bus benchmark (probe): hires counts for 32768 long reads of the
   front buffer, of the shadow, and 8192 long writes to the card (rewriting
   what the shadow says is already there, so nothing visible changes). */
#ifdef KVIDEO_BENCH
uint32_t kdbg_vbench[4];
static void vbench(void)
{
    extern uint32_t kernel_user_hires_clock(void);
    uint32_t t,i,acc=0;
    const volatile uint32_t *f=(const volatile uint32_t *)front;
    const volatile uint32_t *sh=(const volatile uint32_t *)(const void *)shadow;
    volatile uint32_t *c=(volatile uint32_t *)(void *)card;
    t=kernel_user_hires_clock();for(i=0;i<32768u;++i)acc+=f[i];kdbg_vbench[0]=kernel_user_hires_clock()-t;
    t=kernel_user_hires_clock();for(i=0;i<32768u;++i)acc+=sh[i];kdbg_vbench[1]=kernel_user_hires_clock()-t;
    t=kernel_user_hires_clock();for(i=0;i<8192u;++i)c[i]=sh[i];kdbg_vbench[2]=kernel_user_hires_clock()-t;
    kdbg_vbench[3]=acc;
}
#endif /* KVIDEO_BENCH: debug probe, off in release builds */
/* One damaged scanline of the 8 bpp / mono word path: compare the front
   buffer with the shadow and write the changed words to the card. */
/* Number of leading equal longs of a[] and b[] (n <= 65536). */
static inline __attribute__((unused,always_inline)) unsigned scan_equal(const uint32_t *a,const uint32_t *b,unsigned n)
{
#if defined(__m68k__)
    const uint32_t *pa=a,*pb=b;uint32_t cnt;
    if(!n)return 0u;
    cnt=n-1u;
    __asm__ volatile(
        "1:\tcmpm.l (%0)+,(%1)+\n\t"
        "dbne %2,1b"
        :"+a"(pa),"+a"(pb),"+d"(cnt)::"cc","memory");
    /* dbne falls through without decrementing on a mismatch, and with the
       low word at 0xffff when the count ran out (all equal). */
    if((cnt&0xffffu)==0xffffu)return n;
    return (unsigned)(pa-a)-1u;
#else
    unsigned i=0;
    while(i<n&&a[i]==b[i])++i;
    return i;
#endif
}
static void flush_row(unsigned y)
{
 unsigned x;const volatile uint16_t *src=(const volatile uint16_t *)front;
 uint16_t maxw=row_words();
   /* Step over every DISJOINT damaged range of this row.  A full repaint is
      just one range covering the whole scanline. */
   uint8_t k,n=full?1u:row_span_n[y];
   const uint16_t *slo=row_span_lo+(uint32_t)y*KVIDEO_SPANS;
   const uint16_t *shi=row_span_hi+(uint32_t)y*KVIDEO_SPANS;
   for(k=0;k<n;++k){
   unsigned begin=full?0u:slo[k],end=full?maxw:shi[k];
   /* Copy TWO words per store.  The card is on a 16-bit bus, so the bus cycles
      are the same, but the CPU issues half as many stores - and in the
      256-colour mode a full frame is 240000 words, where that matters.  An
      even word index keeps the 32-bit store aligned (every mode's words-per-row
      is even), so a leading odd word and a trailing one are done 16-bit. */
   if((begin&1u)&&begin<end){
    unsigned offset=y*(unsigned)maxw+begin;uint16_t v=src[offset];
    if(full||shadow[offset]!=v){card_put16(card,offset,v);shadow[offset]=v;++kdbg_flush_words;}
    ++begin;
   }
   kdbg_flush_area+=(uint32_t)(end-begin);
#if KVIDEO_CARD_BIG_ENDIAN
   /* Pointer walk, four pairs compared per step: a changed-window flush is
      mostly UNCHANGED words (white list background), and the per-pair index
      arithmetic + volatile loads cost ~3x the memory traffic itself
      (95 ms for a 105K-word My Atari folder change). */
   {const unsigned rowbase=y*(unsigned)maxw;
    const uint32_t *s32=(const uint32_t *)(const void *)(src+rowbase+begin);
    uint32_t *h32=(uint32_t *)(void *)(shadow+rowbase+begin);
    volatile uint32_t *c32=(volatile uint32_t *)(void *)(card+(uint32_t)(rowbase+begin)*2u);
    unsigned pairs=(end-begin)>>1,written=0;
    x=begin+(pairs<<1);
    if(full){
     written=pairs<<1;
     while(pairs--){uint32_t v=*s32++;*c32++=v;*h32++=v;}
    }else{
     /* Skip runs of equal longs with scan_equal() (cmpm.l/dbne: two
        instructions per long, cache-resident on the 030), then write the one
        that differs.  The C loop it replaces cost ~2 us per word in Hatari. */
     while(pairs){
      unsigned e=scan_equal(s32,h32,pairs);
      s32+=e;h32+=e;c32+=e;pairs-=e;
      /* Changes come in runs (a new window, a line of text): write the whole
         run here and go back to the scanner only at the next equal long. */
      while(pairs){
       uint32_t v=*s32;
       if(v==*h32)break;
       *c32=v;*h32=v;written+=2u;
       ++s32;++h32;++c32;--pairs;
      }
     }
    }
    kdbg_flush_words+=written;}
#else
   {const unsigned rowbase=y*(unsigned)maxw;   /* one multiply per row, not per word pair */
   for(x=begin;x+1u<end;x+=2u){
    unsigned offset=rowbase+x;
    /* Para slow: jedno porownanie 32-bit zamiast czterech odczytow 16-bit
       (front i cien sa w RAM; karta dostaje zapis tylko przy zmianie). */
    const volatile uint32_t *s32=(const volatile uint32_t *)(const void *)(src+offset);
    const uint32_t *sh32=(const uint32_t *)(const void *)(shadow+offset);
    uint32_t v=*s32;
    if(full||*sh32!=v){
     /* Kolejnosc slow zalezy od endianness HOSTA: na big-endian v ma
        najpierw slowo spod offsetu, na little-endian odwrotnie.  Wczesniej
        LE dostawalo slowa zamienione (czerwony CI: test_video_output). */
#if KVIDEO_CARD_BIG_ENDIAN
     card_put32(card,offset,(uint16_t)(v>>16),(uint16_t)v);
#else
     card_put32(card,offset,(uint16_t)v,(uint16_t)(v>>16));
#endif
     *((uint32_t *)(void *)(shadow+offset))=v;kdbg_flush_words+=2u;
    }
   }}
#endif
   if(x<end){
    unsigned offset=y*(unsigned)maxw+x;uint16_t v=src[offset];
    if(full||shadow[offset]!=v){card_put16(card,offset,v);shadow[offset]=v;++kdbg_flush_words;}
   }
   }
   row_span_n[y]=0;
}
/* Flush rows [y0,y1) now (only the damaged ones).  Used by the pointer hook,
   from inside a long flush or a draw batch. */
void kvideo_flush_rows(unsigned y0,unsigned y1)
{
 unsigned y;
 if(!card||!front||!shadow||!row_span_lo||front==card||mode_packed16||mode_packed32||mode_planar4)return;
 if(flush_gate&&flush_gate())return;
 if(y1>mode_h)y1=mode_h;
 for(y=y0;y<y1;++y)if(full||row_span_n[y])flush_row(y);
}
static void (*pointer_hook)(void);
void kvideo_set_pointer_hook(void (*hook)(void)){pointer_hook=hook;}
static void kvideo_flush_inner(void)
{
 unsigned y;
 ++kvideo_dbg_calls;++kdbg_flush_calls;
 if(flush_gate&&flush_gate()){flush_gated=1u;return;}
 if(flush_gated){flush_gated=0;full=1;}
 if(cshift&&!card){cs_present();return;}
 if(!card||!front||!shadow||!row_span_lo||(!full&&!pending))return;
 /* The boot console draws straight into VRAM. Reading the aperture back
    into itself costs a full bus scan without presenting anything new.
    A later front-buffer switch sets full=1 and rebuilds the shadow. */
 if(front==card){full=0;pending=0;damage_clear_rows();return;}
 /* Tryb 4 bpp PLANARNY (VOFA_MODE_640_4): front jest obrazem 8 bpp chunky,
    a karta oczekuje czterech planow - 4 bajty na grupe 8 pikseli, bit 7-(x&7),
    piksel = b0 | b1<<1 | b2<<2 | b3<<3.  Uklad jest WSPOLNY z modelem karty
    w Hatari (src/vofa.c) i tabelami sterownika (seq4/gdc4/attr4).
    Konwertujemy wylacznie uszkodzone wiersze.  Shadow jest w jednostkach
    slow, wiec w tym trybie go nie porownujemy - i tak zapisujemy caly wiersz. */
 /* Tryb 16 bpp HICOLOR: front jest 8 bpp chunky, a karta oczekuje 5:6:5
    pakowanego po 2 bajty.  Kolor bierze sie z TABELI palety systemowej, bo
    w tym trybie DAC karty nie jest uzywany.  Uklad wspolny z modelem w Hatari
    (src/vofa.c) i tabelami sterownika (gdc16[6] = 0x08). */
 if(mode_packed32){
  const uint8_t *src8=(const uint8_t *)front;
  unsigned ry;
  for(ry=0;ry<mode_h;++ry){
   const uint8_t *srow;volatile uint32_t *drow;unsigned x,n;
   if(!full&&row_span_n[ry]==0u)continue;
   srow=src8+(uint32_t)ry*(uint32_t)mode_w;
   drow=(volatile uint32_t *)(void *)((uint8_t *)(uintptr_t)card+(uint32_t)ry*(uint32_t)mode_pitch);
   /* damaged spans are in 16-bit words of the 8 bpp front = 2 pixels each */
   n=full?1u:row_span_n[ry];
   for(x=0;x<n;++x){
    unsigned a=full?0u:(unsigned)row_span_lo[ry*KVIDEO_SPANS+x]*2u;
    unsigned e=full?mode_w:(unsigned)row_span_hi[ry*KVIDEO_SPANS+x]*2u,p;
    if(e>mode_w)e=mode_w;
    for(p=a;p<e;++p)drow[p]=pal32[srow[p]];
   }
   row_span_n[ry]=0;
  }
  full=0;pending=0;damage_clear_rows();
  return;
 }
 if(mode_packed16){
  /* Only the damaged spans (pairs of pixels), one 32-bit store per pair:
     the bytes land as lo0 hi0 lo1 hi1, the same little-endian 5:6:5 the
     ET4000 model and a Radeon with its swapper off expect - but with half the
     bus cycles of byte stores and without rewriting unchanged pixels. */
  const uint8_t *src8=(const uint8_t *)front;
  unsigned ry;
  for(ry=0;ry<mode_h;++ry){
   const uint8_t *srow;volatile uint32_t *drow;unsigned k,n;
   if(!full&&row_span_n[ry]==0u)continue;
   srow=src8+(uint32_t)ry*(uint32_t)mode_w;
   drow=(volatile uint32_t *)(void *)((uint8_t *)(uintptr_t)card+(uint32_t)ry*(uint32_t)mode_pitch);
   n=full?1u:row_span_n[ry];
   for(k=0;k<n;++k){
    unsigned a=full?0u:row_span_lo[ry*KVIDEO_SPANS+k];
    unsigned e=full?(unsigned)(mode_w>>1):row_span_hi[ry*KVIDEO_SPANS+k],u;
    if(e>(unsigned)(mode_w>>1))e=(unsigned)(mode_w>>1);
    for(u=a;u<e;++u){
     uint16_t c0=pal565[srow[2u*u]],c1=pal565[srow[2u*u+1u]];
     uint32_t v=((uint32_t)(c0&0xffu)<<24)|((uint32_t)(c0>>8)<<16)|((uint32_t)(c1&0xffu)<<8)|(uint32_t)(c1>>8);
#if KVIDEO_CARD_BIG_ENDIAN
     drow[u]=v;
#else
     {volatile uint8_t *b=(volatile uint8_t *)(drow+u);b[0]=(uint8_t)(v>>24);b[1]=(uint8_t)(v>>16);b[2]=(uint8_t)(v>>8);b[3]=(uint8_t)v;}
#endif
    }
   }
   row_span_n[ry]=0;
  }
  full=0;pending=0;damage_clear_rows();
  return;
 }
 if(mode_planar4){
  const uint8_t *src8=(const uint8_t *)front;
  uint16_t row_bytes=(uint16_t)(((mode_w+7u)/8u)*4u);
  unsigned ry;
  for(ry=0;ry<mode_h;++ry){
   if(!full&&row_span_n[ry]==0u)continue;
   if(map16_dirty)rebuild_map16();
   if(kgfx_present_planar4((uint8_t *)(uintptr_t)card+(uint32_t)ry*(uint32_t)row_bytes,
                           row_bytes,src8+(uint32_t)ry*(uint32_t)mode_w,mode_w,
                           map16,mode_w,1u)!=0)break;
  }
  full=0;pending=0;damage_clear_rows();
  return;
 }
 ++kvideo_dbg_copies;
#ifdef KVIDEO_BENCH
 {static uint8_t benched;if(!benched&&!full&&mode_w>=800u){benched=1u;vbench();}}
#endif
 {unsigned y0=full?0u:row_min,y1=full?mode_h:row_max;
  if(y0>=y1){full=0;pending=0;return;}
  for(y=y0;y<y1;y++){
   flush_row(y);
   /* Keep the pointer alive through a long flush (a new window is ~130K
      words, 0.2-0.5 s): every 32 rows the hook may move it and flush its
      rows at once. */
   if((y&31u)==31u&&pointer_hook)pointer_hook();
  }}
 row_min=mode_h;row_max=0;
 full=0;pending=0;
}
