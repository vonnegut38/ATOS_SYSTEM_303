/* RADEON7K.SYS / RADEON9K.SYS - ATI Radeon on an Aramis v5 PCI slot, for ATOS (22.12.2026,
 * split per family 25.12.2026: RADEON7K = R100/RV100/RV200 (7000, 7200, 7500), RADEON9K = RV250/RV280 (9000,
 * 9200, 9250) - the same source, built with -DRADEON_FAMILY_9K for the second one).
 *
 * A native mode setter: no x86 video BIOS is run.  The card is placed by the
 * ROM's PCI Plug and Play; this driver
 *   - finds the first ATI display controller in the PnP result (vendor 1002),
 *   - reads the reference clock, reference divider and PPLL VCO limits from the
 *     PLL information table of the card's expansion ROM (the same table the
 *     Linux radeonfb driver uses); without a readable ROM it uses the RV100
 *     defaults 27 MHz / 12 / 125-350 MHz,
 *   - reads the monitor's EDID over DDC (VGA DDC pins, then the DVI ones),
 *   - builds the mode list: VESA DMT / CEA timings from 640x480 to 1920x1200
 *     that the monitor accepts (established + standard timings, or inside its
 *     range limits) plus its detailed (native) timings; one refresh per size,
 *     the highest the monitor takes up to 85 Hz; each size in 8, 16 and 32 bpp
 *     when it fits the VRAM.  Without EDID: every size at 60 Hz - the kernel's
 *     mode guard rolls a mode the monitor cannot show back after a few seconds,
 *   - programs CRTC, PPLL, palette and the aperture byte swapper.
 * The kernel draws an 8 bpp chunky desktop and presents it as 8 bpp (palette),
 * 16 bpp 5:6:5 (little endian bytes, swapper off) or 32 bpp xRGB (32-bit
 * stores, AP0 32 bpp swapper on).
 *
 * To verify on a real card: sync position fudge (hsync_adj), RV100 PLL errata
 * reads, DAC power bits, memory size register, DDC pin choice per board.
 * The 2D engine is not used yet.
 *
 * Module rules (see vofa_module.c): loaded at any address, no relocation - no
 * pointers in initialised data; strings are returned by functions.
 * SPDX-License-Identifier: BSD-2-Clause.
 */
#include <stdint.h>
#include "kernel_module.h"
#include "kernel_video_service.h"
#include "pci_pnp.h"
#include "radeon_regs.h"

/* Aramis PCI option: PLX 9054 configuration cycles (hw/pci_bus.c) */
#define PLX_DMCFGA   0xE80000ACUL
#define PCI_CFG_DATA 0xC0000000UL

static volatile uint8_t *mmio;
static uintptr_t fb_cpu;
static uint32_t fb_size,vram_bytes;
static uint16_t chip_id;
static uint8_t pci_dev,pci_fn;
static uint32_t rom_pci,rom_cpu,rom_len;
/* PLL (10 kHz units) */
static uint32_t ref_clk=2700u,ref_div=12u,ppll_min=12500u,ppll_max=35000u;
static uint8_t rom_ok;
static const vofa_io_t *bus_io;

/* ---------------------------------------------------------------- access */
static uint32_t swap32(uint32_t v)
{return (v>>24)|((v>>8)&0xff00u)|((v<<8)&0xff0000u)|(v<<24);}
static uint32_t rd(uint32_t off){return swap32(*(volatile uint32_t *)(mmio+off));}
static void wr(uint32_t off,uint32_t v){*(volatile uint32_t *)(mmio+off)=swap32(v);}
static void wrp(uint32_t off,uint32_t v,uint32_t keep){wr(off,(rd(off)&keep)|v);}
static void pll_index(uint32_t idx,int write)
{
 uint32_t v=(rd(RADEON_CLOCK_CNTL_INDEX)&RADEON_PLL_DIV_SEL_MASK)|(idx&0x3fu)|(write?RADEON_PLL_WR_EN:0u);
 wr(RADEON_CLOCK_CNTL_INDEX,v);
 /* RV100/RV200 errata: dummy reads after touching the index */
 (void)rd(RADEON_CLOCK_CNTL_DATA);(void)rd(RADEON_CRTC_GEN_CNTL);
}
static uint32_t pll_rd(uint32_t idx){uint32_t v;pll_index(idx,0);v=rd(RADEON_CLOCK_CNTL_DATA);return v;}
static void pll_wr(uint32_t idx,uint32_t v){pll_index(idx,1);wr(RADEON_CLOCK_CNTL_DATA,v);pll_index(0,0);}
static void pll_wrp(uint32_t idx,uint32_t v,uint32_t keep){pll_wr(idx,(pll_rd(idx)&keep)|v);}
static void delay_us(uint32_t us)
{
 volatile uint32_t i;
 /* 68040 at 25-40 MHz: ~10 loop turns per microsecond is generous */
 for(i=0;i<us*10u;++i)__asm__ volatile("nop");
}
static void cfg_write(uint8_t reg,uint32_t v)
{
 *(volatile uint32_t *)PLX_DMCFGA=0x80000000UL|(uint32_t)pci_dev<<11|(uint32_t)pci_fn<<8|(reg&0xfcu);
 *(volatile uint32_t *)PCI_CFG_DATA=swap32(v);
 *(volatile uint32_t *)PLX_DMCFGA=0;
}

/* ---------------------------------------------------------------- ROM PLL table */
static uint8_t rom8(uint32_t o){return o<rom_len?*(volatile uint8_t *)(uintptr_t)(rom_cpu+o):0xffu;}
static uint16_t rom16(uint32_t o){return (uint16_t)(rom8(o)|(uint16_t)rom8(o+1u)<<8);}
static uint32_t rom32(uint32_t o){return rom16(o)|(uint32_t)rom16(o+2u)<<16;}
static void read_rom(void)
{
 uint16_t hdr,pci,pl;uint32_t rc,rdv,mn,mx;
 rom_ok=0;
 if(!rom_cpu||!rom_pci)return;
 cfg_write(0x30,rom_pci|1u);                 /* enable the expansion ROM decoder */
 if(rom8(0)==0x55u&&rom8(1)==0xaau){
  pci=rom16(0x18);
  if(rom8(pci)=='P'&&rom8(pci+1u)=='C'&&rom8(pci+2u)=='I'&&rom8(pci+3u)=='R'&&rom16(pci+4u)==0x1002u){
   hdr=rom16(0x48);pl=rom16(hdr+0x30u);
   rc=rom16(pl+0x0eu);rdv=rom16(pl+0x10u);mn=rom32(pl+0x12u);mx=rom32(pl+0x16u);
   /* accept only sane values (10 kHz units): ref 10-50 MHz, VCO limits 50-600 MHz */
   if(hdr&&pl&&rc>=1000u&&rc<=5000u&&rdv>=2u&&rdv<=1023u&&mn>=5000u&&mx>mn&&mx<=60000u){
    ref_clk=rc;ref_div=rdv;ppll_min=mn;ppll_max=mx;rom_ok=1;}
  }
 }
 cfg_write(0x30,rom_pci);                    /* and off again */
}

/* ---------------------------------------------------------------- DDC / EDID */
static uint32_t ddc_reg;
static void ddc_set(uint32_t bit_en,int level)
{
 uint32_t v=rd(ddc_reg)&~(RADEON_DDC_DATA_OUT|RADEON_DDC_CLK_OUT);
 if(level)v&=~bit_en;else v|=bit_en;                  /* drive low, or release */
 wr(ddc_reg,v);delay_us(5);
}
static void scl(int l){ddc_set(RADEON_DDC_CLK_OUT_EN,l);}
static void sda(int l){ddc_set(RADEON_DDC_DATA_OUT_EN,l);}
static int sda_in(void){return (rd(ddc_reg)&RADEON_DDC_DATA_IN)!=0;}
static int scl_in(void){return (rd(ddc_reg)&RADEON_DDC_CLK_IN)!=0;}
static void i2c_start(void){sda(1);scl(1);sda(0);scl(0);}
static void i2c_stop(void){sda(0);scl(1);sda(1);}
static int i2c_tx(uint8_t b)
{
 int i,ack;
 for(i=7;i>=0;--i){sda((b>>i)&1);scl(1);scl(0);}
 sda(1);scl(1);ack=!sda_in();scl(0);
 return ack;
}
static uint8_t i2c_rx(int ack)
{
 int i;uint8_t b=0;
 sda(1);
 for(i=0;i<8;++i){scl(1);b=(uint8_t)(b<<1|sda_in());scl(0);}
 sda(ack?0:1);scl(1);scl(0);sda(1);
 return b;
}
static uint8_t edid[128];
static uint8_t edid_ok;
static int read_edid_on(uint32_t reg)
{
 unsigned i,sum=0,try_;
 ddc_reg=reg;
 for(try_=0;try_<3u;++try_){
  wr(ddc_reg,rd(ddc_reg)&~(RADEON_DDC_DATA_OUT|RADEON_DDC_CLK_OUT|RADEON_DDC_DATA_OUT_EN|RADEON_DDC_CLK_OUT_EN));
  delay_us(20);
  if(!scl_in())continue;                                /* clock held low: nothing sane on the bus */
  i2c_start();
  if(!i2c_tx(0xa0u)){i2c_stop();continue;}
  (void)i2c_tx(0x00u);
  i2c_start();
  if(!i2c_tx(0xa1u)){i2c_stop();continue;}
  for(i=0;i<128u;++i)edid[i]=i2c_rx(i<127u);
  i2c_stop();
  for(i=0,sum=0;i<128u;++i)sum+=edid[i];
  if((sum&0xffu)==0u&&edid[0]==0&&edid[1]==0xffu&&edid[7]==0)return 1;
 }
 return 0;
}

/* ---------------------------------------------------------------- timings */
/* width, height, refresh, pixel clock kHz, htotal, hsync start, hsync width,
   vtotal, vsync start, vsync width, flags (1 = hsync negative, 2 = vsync negative) */
typedef struct {uint16_t w,h,hz;uint32_t khz;uint16_t ht,hs,hw,vt,vs,vw;uint8_t fl;} timing_t;
static const timing_t dmt[]={
 { 640, 480,60, 25175, 800, 656, 96, 525, 490,2,3},
 { 640, 480,72, 31500, 832, 664, 40, 520, 489,3,3},
 { 640, 480,75, 31500, 840, 656, 64, 500, 481,3,3},
 { 640, 480,85, 36000, 832, 696, 56, 509, 481,3,3},
 { 800, 600,56, 36000,1024, 824, 72, 625, 601,2,0},
 { 800, 600,60, 40000,1056, 840,128, 628, 601,4,0},
 { 800, 600,72, 50000,1040, 856,120, 666, 637,6,0},
 { 800, 600,75, 49500,1056, 816, 80, 625, 601,3,0},
 { 800, 600,85, 56250,1048, 832, 64, 631, 601,3,0},
 {1024, 768,60, 65000,1344,1048,136, 806, 771,6,3},
 {1024, 768,70, 75000,1328,1048,136, 806, 771,6,3},
 {1024, 768,75, 78750,1312,1040, 96, 800, 769,3,0},
 {1024, 768,85, 94500,1376,1072, 96, 808, 769,3,0},
 {1152, 864,75,108000,1600,1216,128, 900, 865,3,0},
 {1280, 720,60, 74250,1650,1390, 40, 750, 725,5,0},
 {1280, 800,60, 83500,1680,1352,128, 831, 803,6,1},
 {1280, 960,60,108000,1800,1376,112,1000, 961,3,0},
 {1280, 960,85,148500,1728,1344,160,1011, 961,3,0},
 {1280,1024,60,108000,1688,1328,112,1066,1025,3,0},
 {1280,1024,75,135000,1688,1296,144,1066,1025,3,0},
 {1280,1024,85,157500,1728,1344,160,1072,1025,3,0},
 {1360, 768,60, 85500,1792,1424,112, 795, 771,6,0},
 {1400,1050,60,121750,1864,1488,144,1089,1053,4,1},
 {1440, 900,60,106500,1904,1520,152, 934, 903,6,1},
 {1600,1200,60,162000,2160,1664,192,1250,1201,3,0},
 {1600,1200,75,202500,2160,1664,192,1250,1201,3,0},
 {1600,1200,85,229500,2160,1664,192,1250,1201,3,0},
 {1680,1050,60,146250,2240,1784,176,1089,1053,6,1},
 {1920,1080,60,148500,2200,2008, 44,1125,1084,5,0},
 {1920,1200,60,154000,2080,1968, 32,1235,1203,6,2},
};
#define NDMT (sizeof(dmt)/sizeof(dmt[0]))
#define MAX_DTD 4u
static timing_t dtd[MAX_DTD];
static unsigned ndtd;
/* monitor limits from EDID (0 = not given) */
static uint16_t lim_vmin,lim_vmax,lim_hmin,lim_hmax;static uint32_t lim_pclk_khz;
static char monitor[14];

typedef struct {uint16_t w,h,hz;uint8_t bpp,src;uint8_t idx;} mode_t;   /* src 0 = dmt, 1 = dtd */
#define MAX_MODES 120u
static mode_t modes[MAX_MODES];
static unsigned nmodes;

static uint16_t hz_of(const timing_t *t){return (uint16_t)((t->khz*1000u/t->ht*10u/t->vt+5u)/10u);}
/* established timing bits: byte 35 bit 7..0, byte 36 bit 7..0 */
static const uint16_t est[16][3]={
 {720,400,70},{720,400,88},{640,480,60},{640,480,67},{640,480,72},{640,480,75},{800,600,56},{800,600,60},
 {800,600,72},{800,600,75},{832,624,75},{1024,768,87},{1024,768,60},{1024,768,70},{1024,768,75},{1280,1024,75}};
static int edid_lists(uint16_t w,uint16_t h,uint16_t hz)
{
 unsigned i;
 for(i=0;i<16u;++i){
  uint8_t byte=edid[35u+i/8u],bit=(uint8_t)(0x80u>>(i%8u));
  if((byte&bit)&&est[i][0]==w&&est[i][1]==h&&est[i][2]==hz)return 1;
 }
 for(i=0;i<8u;++i){
  uint8_t a=edid[38u+2u*i],b=edid[39u+2u*i];uint16_t sw,sh;
  if(a<=1u)continue;
  sw=(uint16_t)((a+31u)*8u);
  switch(b>>6){case 0:sh=(uint16_t)(edid[18]==1&&edid[19]<3?sw:sw*10u/16u);break;
   case 1:sh=(uint16_t)(sw*3u/4u);break;case 2:sh=(uint16_t)(sw*4u/5u);break;default:sh=(uint16_t)(sw*9u/16u);}
  if(sw==w&&sh==h&&(uint16_t)((b&63u)+60u)==hz)return 1;
 }
 return 0;
}
static void parse_edid(void)
{
 unsigned i,k;
 ndtd=0;lim_vmin=lim_vmax=lim_hmin=lim_hmax=0;lim_pclk_khz=0;
 monitor[0]=0;
 for(i=0;i<4u;++i){
  const uint8_t *d=edid+54u+18u*i;
  uint32_t pc=(uint32_t)(d[0]|d[1]<<8)*10u;
  if(pc){
   timing_t *t;uint16_t ha,hb,va,vb,ho,hw,vo,vw;
   if(ndtd>=MAX_DTD)continue;
   ha=(uint16_t)(d[2]|(d[4]>>4)<<8);hb=(uint16_t)(d[3]|(d[4]&15u)<<8);
   va=(uint16_t)(d[5]|(d[7]>>4)<<8);vb=(uint16_t)(d[6]|(d[7]&15u)<<8);
   ho=(uint16_t)(d[8]|((d[11]>>6)&3u)<<8);hw=(uint16_t)(d[9]|((d[11]>>4)&3u)<<8);
   vo=(uint16_t)((d[10]>>4)|((d[11]>>2)&3u)<<4);vw=(uint16_t)((d[10]&15u)|(d[11]&3u)<<4);
   if((d[17]&0x80u)||(ha&7u)||ha<640u||va<400u||!hb||!vb)continue;   /* interlaced or odd widths: skip */
   t=&dtd[ndtd++];
   t->w=ha;t->h=va;t->khz=pc;t->ht=(uint16_t)(ha+hb);t->hs=(uint16_t)(ha+ho);t->hw=hw?hw:1u;
   t->vt=(uint16_t)(va+vb);t->vs=(uint16_t)(va+vo);t->vw=vw?vw:1u;
   t->fl=(uint8_t)(((d[17]&0x18u)==0x18u)?(((d[17]&2u)?0u:1u)|((d[17]&4u)?0u:2u)):0u);
   t->hz=hz_of(t);
   continue;
  }
  if(d[3]==0xfdu){lim_vmin=d[5];lim_vmax=d[6];lim_hmin=d[7];lim_hmax=d[8];lim_pclk_khz=(uint32_t)d[9]*10000u;}
  if(d[3]==0xfcu){
   for(k=0;k<13u&&d[5u+k]!='\n';++k)monitor[k]=(char)d[5u+k];
   while(k&&monitor[k-1u]==' ')--k;
   monitor[k]=0;
  }
 }
}
static int monitor_takes(const timing_t *t)
{
 uint32_t hkhz;
 if(!edid_ok)return t->hz==60u;
 if(edid_lists(t->w,t->h,t->hz))return 1;
 if(!lim_vmax||!lim_hmax)return 0;
 hkhz=t->khz/t->ht;                                     /* kHz */
 return t->hz>=lim_vmin&&t->hz<=lim_vmax&&hkhz>=lim_hmin&&hkhz<=lim_hmax&&
        (!lim_pclk_khz||t->khz<=lim_pclk_khz);
}
static int card_takes(const timing_t *t)
{
 return t->khz/10u<=ppll_max&&t->w<=2048u&&t->h<=2048u&&(t->w&7u)==0u;
}
static void add_modes(uint16_t w,uint16_t h,uint16_t hz,uint8_t src,uint8_t idx)
{
 static const uint8_t depths[3]={8u,16u,32u};
 unsigned d;
 for(d=0;d<3u&&nmodes<MAX_MODES;++d){
  if((uint32_t)w*h*(depths[d]/8u)>vram_bytes)continue;
  modes[nmodes].w=w;modes[nmodes].h=h;modes[nmodes].hz=hz;
  modes[nmodes].bpp=depths[d];modes[nmodes].src=src;modes[nmodes].idx=idx;nmodes++;
 }
}
static void build_modes(void)
{
 unsigned i,j;
 nmodes=0;
 /* one entry per size: native (detailed) timing first, else the highest refresh */
 for(i=0;i<NDMT;++i){
  int best=-1,dup=0;
  for(j=0;j<i;++j)if(dmt[j].w==dmt[i].w&&dmt[j].h==dmt[i].h)dup=1;
  if(dup)continue;
  for(j=0;j<ndtd;++j)if(dtd[j].w==dmt[i].w&&dtd[j].h==dmt[i].h&&card_takes(&dtd[j]))break;
  if(j<ndtd){add_modes(dtd[j].w,dtd[j].h,dtd[j].hz,1u,(uint8_t)j);continue;}
  for(j=i;j<NDMT;++j)
   if(dmt[j].w==dmt[i].w&&dmt[j].h==dmt[i].h&&dmt[j].hz<=85u&&card_takes(&dmt[j])&&monitor_takes(&dmt[j])&&
      (best<0||dmt[j].hz>dmt[best].hz))best=(int)j;
  if(best>=0)add_modes(dmt[best].w,dmt[best].h,dmt[best].hz,0u,(uint8_t)best);
 }
 /* detailed timings of sizes the DMT table does not know (panels) */
 for(j=0;j<ndtd;++j){
  int known=0;
  for(i=0;i<NDMT;++i)if(dmt[i].w==dtd[j].w&&dmt[i].h==dtd[j].h)known=1;
  if(!known&&card_takes(&dtd[j]))add_modes(dtd[j].w,dtd[j].h,dtd[j].hz,1u,(uint8_t)j);
 }
}
static const timing_t *mode_timing(unsigned i)
{return modes[i].src?&dtd[modes[i].idx]:&dmt[modes[i].idx];}

/* ---------------------------------------------------------------- mode setting */
static void wait_idle(void)
{
 unsigned n;
 for(n=0;n<100000u;++n){uint32_t s=rd(RADEON_RBBM_STATUS);
  if(!(s&RADEON_RBBM_ACTIVE)&&(s&RADEON_RBBM_FIFOCNT_MASK)>=64u)return;}
}
static void program_pll(uint32_t khz)
{
 static const uint8_t post[7]={1u,2u,4u,8u,3u,6u,12u};
 static const uint8_t code[7]={0u,1u,2u,3u,4u,6u,7u};
 uint32_t freq=khz/10u,fb=0,best_err=0xffffffffu;unsigned i,best=0;
 if(freq>ppll_max)freq=ppll_max;
 if(freq*12u<ppll_min)freq=ppll_min/12u;
 /* every post divider whose VCO is in range; keep the one closest to the
    wanted clock (the feedback divider is an integer, ref_clk/ref_div steps) */
 for(i=0;i<7u;++i){
  uint32_t out=freq*post[i],f,got,err;
  if(out<ppll_min||out>ppll_max)continue;
  f=(ref_div*out+ref_clk/2u)/ref_clk;
  if(f>RADEON_PPLL_FB3_DIV_MASK)continue;
  got=ref_clk*f/ref_div/post[i];
  err=got>freq?got-freq:freq-got;
  if(err<best_err){best_err=err;best=i;fb=f;}
 }
 if(best_err==0xffffffffu){best=0;fb=(ref_div*freq+ref_clk/2u)/ref_clk;}
 i=best;
 pll_wrp(RADEON_VCLK_ECP_CNTL,RADEON_VCLK_SRC_SEL_CPUCLK,~RADEON_VCLK_SRC_SEL_MASK);
 pll_wrp(RADEON_PPLL_CNTL,RADEON_PPLL_RESET|RADEON_PPLL_ATOMIC_UPDATE_EN|RADEON_PPLL_VGA_ATOMIC_UPDATE_EN,
         ~(RADEON_PPLL_RESET|RADEON_PPLL_ATOMIC_UPDATE_EN|RADEON_PPLL_VGA_ATOMIC_UPDATE_EN));
 wrp(RADEON_CLOCK_CNTL_INDEX,RADEON_PLL_DIV_SEL_3,~RADEON_PLL_DIV_SEL_MASK);
 pll_wrp(RADEON_PPLL_REF_DIV,ref_div,~RADEON_PPLL_REF_DIV_MASK);
 pll_wrp(RADEON_PPLL_DIV_3,fb|(uint32_t)code[i]<<16,~(RADEON_PPLL_FB3_DIV_MASK|RADEON_PPLL_POST3_DIV_MASK));
 /* atomic update: write W, wait until R reads back clear */
 pll_wrp(RADEON_PPLL_REF_DIV,RADEON_PPLL_ATOMIC_UPDATE_W,~RADEON_PPLL_ATOMIC_UPDATE_W);
 {unsigned n;for(n=0;n<10000u&&(pll_rd(RADEON_PPLL_REF_DIV)&RADEON_PPLL_ATOMIC_UPDATE_R);++n){}}
 pll_wr(RADEON_HTOTAL_CNTL,0);
 pll_wrp(RADEON_PPLL_CNTL,0,~(RADEON_PPLL_RESET|RADEON_PPLL_SLEEP|RADEON_PPLL_ATOMIC_UPDATE_EN|
                               RADEON_PPLL_VGA_ATOMIC_UPDATE_EN));
 delay_us(5000);
 pll_wrp(RADEON_VCLK_ECP_CNTL,RADEON_VCLK_SRC_SEL_PPLLCLK,~RADEON_VCLK_SRC_SEL_MASK);
}
static uint8_t cur_bpp;static uint16_t cur_w,cur_h;
static int program(unsigned index)
{
 const timing_t *t;uint8_t bpp,fmt;uint32_t gen,ext,pitch,hss,hsw,vsw,swap;
 static const uint8_t hsync_adj[6]={0u,0x12u,9u,9u,6u,5u};
 if(!mmio||index>=nmodes)return VOFA_ABSENT;
 t=mode_timing(index);bpp=modes[index].bpp;
 fmt=(uint8_t)(bpp==8u?RADEON_FMT_8BPP:bpp==16u?RADEON_FMT_16BPP:RADEON_FMT_32BPP);
 wait_idle();
 /* blank and stop display requests while the timing changes */
 wrp(RADEON_CRTC_EXT_CNTL,RADEON_CRTC_DISPLAY_DIS|RADEON_CRTC_HSYNC_DIS|RADEON_CRTC_VSYNC_DIS,
     ~(RADEON_CRTC_DISPLAY_DIS|RADEON_CRTC_HSYNC_DIS|RADEON_CRTC_VSYNC_DIS));
 wrp(RADEON_CRTC_GEN_CNTL,RADEON_CRTC_DISP_REQ_EN_B,~RADEON_CRTC_DISP_REQ_EN_B);
 gen=RADEON_CRTC_EXT_DISP_EN|RADEON_CRTC_EN|(uint32_t)fmt<<RADEON_CRTC_PIX_WIDTH_SHIFT;
 wr(RADEON_CRTC_GEN_CNTL,gen|RADEON_CRTC_DISP_REQ_EN_B);
 wr(RADEON_CRTC_H_TOTAL_DISP,(uint32_t)(t->ht/8u-1u)|(uint32_t)(t->w/8u-1u)<<16);
 hss=(uint32_t)(t->hs-8u+hsync_adj[fmt-1u]);hsw=(uint32_t)((t->hw+7u)/8u);if(!hsw)hsw=1;
 wr(RADEON_CRTC_H_SYNC_STRT_WID,(hss&0x1fffu)|(hsw&0x3fu)<<16|((t->fl&1u)?0x800000u:0u));
 wr(RADEON_CRTC_V_TOTAL_DISP,(uint32_t)(t->vt-1u)|(uint32_t)(t->h-1u)<<16);
 vsw=t->vw?t->vw:1u;
 wr(RADEON_CRTC_V_SYNC_STRT_WID,((uint32_t)(t->vs-1u)&0xfffu)|(vsw&0x1fu)<<16|((t->fl&2u)?0x800000u:0u));
 pitch=(uint32_t)t->w/8u;                                /* units of 8 pixels */
 wr(RADEON_CRTC_PITCH,pitch|pitch<<16);
 wr(RADEON_CRTC_OFFSET,0);wr(RADEON_CRTC_OFFSET_CNTL,0);
 wr(RADEON_DISPLAY_BASE_ADDR,(rd(RADEON_MC_FB_LOCATION)&0xffffu)<<16);
 /* 32 bpp: the kernel stores whole pixels, the swapper makes them little endian;
    8 and 16 bpp: byte stores, no swapping */
 swap=bpp==32u?RADEON_NONSURF_AP0_SWP_32BPP:0u;
 wrp(RADEON_SURFACE_CNTL,swap,~(RADEON_NONSURF_AP0_SWP_16BPP|RADEON_NONSURF_AP0_SWP_32BPP));
 program_pll(t->khz);
 wr(RADEON_CRTC_GEN_CNTL,gen);
 ext=RADEON_VGA_ATI_LINEAR|RADEON_XCRT_CNT_EN|RADEON_CRTC_CRT_ON;
 wrp(RADEON_CRTC_EXT_CNTL,ext,~(RADEON_CRTC_DISPLAY_DIS|RADEON_CRTC_HSYNC_DIS|RADEON_CRTC_VSYNC_DIS|ext));
 wr(RADEON_DAC_CNTL,(rd(RADEON_DAC_CNTL)&~RADEON_DAC_PDWN)|RADEON_DAC_8BIT_EN|RADEON_DAC_VGA_ADR_EN|RADEON_DAC_MASK_ALL);
 cur_bpp=bpp;cur_w=t->w;cur_h=t->h;
 return VOFA_OK;
}

/* ---------------------------------------------------------------- service */
static kernel_video_service_t service;
static vofa_mode_info_t info;

/* chips this build takes (PCI device ids of vendor 1002) */
static int chip_ok(uint16_t d)
{
#ifdef RADEON_FAMILY_9K
 return d==0x4966u||d==0x4967u||d==0x4c66u||d==0x4c67u||(d>=0x5960u&&d<=0x5965u)||d==0x5c61u||d==0x5c63u;
#else
 return (d>=0x5144u&&d<=0x5147u)||d==0x5157u||d==0x5158u||d==0x5159u||d==0x515au||
        d==0x4c57u||d==0x4c59u||d==0x4c5au;
#endif
}
static int radeon_attach(const void *p)
{
 const pci_pnp_result_t *r=(const pci_pnp_result_t *)p;unsigned i,k;
 if(!r)return -1;
 for(i=0;i<r->nfuncs&&i<PCI_MAX_FUNCS;++i){
  const pci_func_t *f=&r->func[i];
  if(f->vendor!=0x1002u||(f->class_rev>>24)!=0x03u||f->problem||!chip_ok(f->device))continue;
  mmio=0;fb_cpu=0;rom_cpu=rom_pci=0;
  for(k=0;k<f->nranges&&k<PCI_MAX_BARS;++k){
   const pci_range_t *g=&f->range[k];
   if(g->is_io)continue;
   if(g->bar==0u){fb_cpu=g->cpu_base;fb_size=g->size;}
   else if(g->bar==2u)mmio=(volatile uint8_t *)(uintptr_t)g->cpu_base;
   else if(g->bar==6u){rom_cpu=g->cpu_base;rom_pci=g->pci_base;rom_len=g->size;}
  }
  if(!mmio||!fb_cpu)continue;
  chip_id=f->device;pci_dev=f->dev;pci_fn=f->fn;
  vram_bytes=rd(RADEON_CONFIG_MEMSIZE)&0x3ff00000u;
  if(!vram_bytes)vram_bytes=8u<<20;
  if(vram_bytes>fb_size/2u&&fb_size>=(16u<<20))vram_bytes=fb_size/2u;   /* AP0 only */
  read_rom();
  edid_ok=(uint8_t)(read_edid_on(RADEON_GPIO_VGA_DDC)||read_edid_on(RADEON_GPIO_DVI_DDC));
  if(edid_ok)parse_edid();else{ndtd=0;monitor[0]=0;}
  build_modes();
  return nmodes?0:-1;
 }
 return -1;
}
static int radeon_init(const vofa_io_t *io,uint8_t mode)
{
 int r;uint32_t n,i;
 bus_io=io;
 r=program(mode);
 if(r!=VOFA_OK)return r;
 n=(uint32_t)cur_w*cur_h*(cur_bpp/8u)/4u;               /* clear the visible frame */
 for(i=0;i<n;++i)((volatile uint32_t *)fb_cpu)[i]=0;
 if(io&&io->render)io->render();
 return VOFA_OK;
}
static int radeon_set_mode(const vofa_io_t *io,uint8_t mode){bus_io=io;return program(mode);}
static const vofa_mode_info_t *radeon_mode_info(uint8_t mode)
{
 if(mode>=nmodes)return 0;
 info.width=modes[mode].w;info.height=modes[mode].h;
 info.bytes=(uint32_t)modes[mode].w*modes[mode].h*(modes[mode].bpp/8u);
 return &info;
}
static int radeon_mode_index(uint16_t w,uint16_t h){(void)w;(void)h;return -1;}   /* no mono modes */
static int radeon_set_palette(const vofa_io_t *io,uint8_t index,uint8_t r,uint8_t g,uint8_t b)
{
 (void)io;
 if(!mmio)return -1;
 wr(RADEON_PALETTE_INDEX,index);
 wr(RADEON_PALETTE_DATA,(uint32_t)((r<<2)|(r>>4))<<16|(uint32_t)((g<<2)|(g>>4))<<8|(uint32_t)((b<<2)|(b>>4)));
 return 1;
}
static uint8_t radeon_dac(void){return VOFA_DAC_24BIT;}
static const char *radeon_dac_name(uint8_t t){(void)t;return "RADEON 8-BIT DAC";}
static uintptr_t radeon_fb(void){return fb_cpu;}
static int radeon_count(void){return (int)nmodes;}
static int radeon_get(uint8_t i,uint16_t *w,uint16_t *h,uint8_t *bpp,uint16_t *hz)
{
 if(i>=nmodes)return -1;
 if(w)*w=modes[i].w;
 if(h)*h=modes[i].h;
 if(bpp)*bpp=modes[i].bpp;
 if(hz)*hz=modes[i].hz;
 return 0;
}
static int radeon_find(uint16_t w,uint16_t h,uint8_t bpp)
{
 unsigned i;
 for(i=0;i<nmodes;++i)if(modes[i].w==w&&modes[i].h==h&&modes[i].bpp==bpp)return (int)i;
 return -1;
}
static char name_buf[48];
static void cat(char *d,unsigned *k,const char *s){while(*s&&*k<sizeof(name_buf)-1u)d[(*k)++]=*s++;d[*k]=0;}
static void catu(char *d,unsigned *k,uint32_t v)
{
 char t[11];unsigned n=0;
 do{t[n++]=(char)('0'+v%10u);v/=10u;}while(v&&n<10u);
 while(n&&*k<sizeof(name_buf)-1u){d[(*k)++]=t[--n];}
 d[*k]=0;
}
static const char *radeon_name(void)
{
 unsigned k=0;
 cat(name_buf,&k,"ATI RADEON ");
 switch(chip_id){
  case 0x5159u:case 0x515au:cat(name_buf,&k,"7000 RV100 ");break;
  case 0x5157u:case 0x5158u:cat(name_buf,&k,"7500 RV200 ");break;
  case 0x5960u:case 0x5961u:case 0x5962u:case 0x5964u:case 0x5965u:cat(name_buf,&k,"9200 RV280 ");break;
  case 0x4966u:case 0x4967u:cat(name_buf,&k,"9000 RV250 ");break;
  case 0x5144u:case 0x5145u:case 0x5146u:case 0x5147u:cat(name_buf,&k,"7200 R100 ");break;
  default:cat(name_buf,&k,"UNTESTED ");break;
 }
 catu(name_buf,&k,vram_bytes>>20);cat(name_buf,&k,"MB");
 cat(name_buf,&k,rom_ok?"":" NOROM");          /* PLL values not from the card's ROM */
 return name_buf;
}
static const char *radeon_monitor(void)
{
 if(!edid_ok)return "NO EDID (60 HZ MODES)";
 return monitor[0]?monitor:"EDID MONITOR";
}

int radeon_module_main(const kernel_module_api_t *api)
{
 if(!api||api->magic!=KERNEL_MODULE_API_MAGIC||!api->register_service)return 0;
 service.magic=KERNEL_VIDEO_MAGIC;
 service.version=KERNEL_VIDEO_VERSION_PCI;
 service.size=(uint16_t)sizeof(service);
 service.init=radeon_init;
 service.set_mode=radeon_set_mode;
 service.mode_info=radeon_mode_info;
 service.mode_index=radeon_mode_index;
 service.set_palette=radeon_set_palette;
 service.dac_type=radeon_dac;
 service.dac_name=radeon_dac_name;
 service.attach=radeon_attach;
 service.fb_base=radeon_fb;
 service.mode_count=radeon_count;
 service.mode_get=radeon_get;
 service.mode_find=radeon_find;
 service.adapter_name=radeon_name;
 service.monitor_name=radeon_monitor;
 return api->register_service(KERNEL_SERVICE_VIDEO,KERNEL_VIDEO_VERSION_PCI,&service);
}
