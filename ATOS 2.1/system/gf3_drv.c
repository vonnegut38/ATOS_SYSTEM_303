/* GF3.SYS - NVIDIA GeForce3 / GeForce4 Ti (NV20/NV25/NV28) on an Aramis v5 PCI slot, for ATOS (25.12.2026).
 *
 * A native mode setter in the style of RADEON7K.SYS: no x86 video BIOS is run.
 *   - finds the first NVIDIA NV2x display controller in the PCI Plug and Play result,
 *   - keeps the card little endian (PMC_BOOT_1 untouched) and swaps 32-bit register values itself;
 *     8 and 16 bpp pixels are byte/LE-word stores, so no framebuffer swapping is needed,
 *   - crystal from PEXTDEV_BOOT_0 bit 6 (13.5 / 14.318 MHz), VRAM size from PFB_CSTATUS ($10020C),
 *   - EDID over DDC port 0 (CR3F write: bit 5 SCL, bit 4 SDA; CR3E read: bit 2 SCL, bit 3 SDA),
 *   - the same VESA DMT / EDID mode list as RADEON7K.SYS, 8 and 16 bpp (5:6:5),
 *   - programs the VGA CRTC with the NV extended registers (CR19, CR25, CR28, CR2D, CR42), PCRTC_START,
 *     the VPLL (xf86-video-nv CalcVClock: VCO 128-350 MHz) and PRAMDAC_GENERAL_CONTROL.
 * To verify on a real card: whether NV20 needs PMC_ENABLE / PFB setup when the x86 BIOS never ran (the memory
 * controller of a cold GeForce3 is set up by the BIOS - without POST the VRAM may not work at all; see the
 * README), sync polarity, the DDC port number on each board.
 * Module rules as RADEON7K.SYS: position independent, no pointers in initialised data.
 * SPDX-License-Identifier: BSD-2-Clause.
 */
#include <stdint.h>
#include "kernel_module.h"
#include "kernel_video_service.h"
#include "pci_pnp.h"

static volatile uint8_t *mmio;
static uintptr_t fb_cpu;
static uint32_t fb_size,vram_bytes,xtal_khz=14318u;
static uint16_t chip_id;
static const vofa_io_t *bus_io;

/* ---------------------------------------------------------------- access */
static uint32_t swap32(uint32_t v)
{return (v>>24)|((v>>8)&0xff00u)|((v<<8)&0xff0000u)|(v<<24);}
static uint32_t rd(uint32_t off){return swap32(*(volatile uint32_t *)(mmio+off));}
static void wr(uint32_t off,uint32_t v){*(volatile uint32_t *)(mmio+off)=swap32(v);}
static uint8_t rd8(uint32_t off){return *(volatile uint8_t *)(mmio+off);}
static void wr8(uint32_t off,uint8_t v){*(volatile uint8_t *)(mmio+off)=v;}
#define NV_PRMCIO_CRX 0x6013d4u
#define NV_PRMCIO_CR  0x6013d5u
#define NV_PRMVIO_SRX 0x0c03c4u
#define NV_PRMVIO_SR  0x0c03c5u
#define NV_PRMVIO_MISC 0x0c03c2u
#define NV_PRMDIO_WIDX 0x6813c8u
#define NV_PRMDIO_DATA 0x6813c9u
#define NV_PCRTC_START 0x600800u
#define NV_PRAMDAC_VPLL 0x680508u
#define NV_PRAMDAC_PLLSEL 0x68050cu
#define NV_PRAMDAC_GENERAL 0x680600u
static void crtc_w(uint8_t i,uint8_t v){wr8(NV_PRMCIO_CRX,i);wr8(NV_PRMCIO_CR,v);}
static uint8_t crtc_r(uint8_t i){wr8(NV_PRMCIO_CRX,i);return rd8(NV_PRMCIO_CR);}
static void seq_w(uint8_t i,uint8_t v){wr8(NV_PRMVIO_SRX,i);wr8(NV_PRMVIO_SR,v);}
static uint8_t seq_r(uint8_t i){wr8(NV_PRMVIO_SRX,i);return rd8(NV_PRMVIO_SR);}
static void delay_us(uint32_t us)
{
 volatile uint32_t i;
 for(i=0;i<us*10u;++i)__asm__ volatile("nop");
}

/* ---------------------------------------------------------------- DDC / EDID (port 0: CR3E/CR3F) */
static void ddc_put(int c,int d){crtc_w(0x3fu,(uint8_t)((c?0x20u:0u)|(d?0x10u:0u)|0x01u));delay_us(5);}
static int cur_scl=1,cur_sda=1;
static void scl(int l){cur_scl=l;ddc_put(cur_scl,cur_sda);}
static void sda(int l){cur_sda=l;ddc_put(cur_scl,cur_sda);}
static int sda_in(void){return (crtc_r(0x3eu)&8u)!=0;}
static int scl_in(void){return (crtc_r(0x3eu)&4u)!=0;}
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
static int read_edid(void)
{
 unsigned i,sum=0,try_;
 for(try_=0;try_<3u;++try_){
  cur_scl=cur_sda=1;ddc_put(1,1);delay_us(20);
  if(!scl_in())continue;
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
 return t->khz<=350000u&&t->w<=2048u&&t->h<=2048u&&(t->w&7u)==0u;
}
static void add_modes(uint16_t w,uint16_t h,uint16_t hz,uint8_t src,uint8_t idx)
{
 static const uint8_t depths[2]={8u,16u};   /* 32 bpp needs a byte swapper path: not offered */
 unsigned d;
 for(d=0;d<2u&&nmodes<MAX_MODES;++d){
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
/* xf86-video-nv CalcVClock: VCO 128-350 MHz, M 7..13 (13.5 MHz) or 8..14 (14.318 MHz), N <= 255, P 0..4 */
static uint32_t calc_vpll(uint32_t khz)
{
 uint32_t best=0,best_err=0xffffffffu,P,M,lowM=xtal_khz==13500u?7u:8u,highM=xtal_khz==13500u?13u:14u;
 for(P=0;P<=4u;++P){
  uint32_t f=khz<<P;
  if(f<128000u||f>350000u)continue;
  for(M=lowM;M<=highM;++M){
   uint32_t N=(f*M+xtal_khz/2u)/xtal_khz,got,err;
   if(N<1u||N>255u)continue;
   got=(xtal_khz*N/M)>>P;
   err=got>khz?got-khz:khz-got;
   if(err<best_err){best_err=err;best=P<<16|N<<8|M;}
  }
 }
 return best;
}
static uint8_t cur_bpp;static uint16_t cur_w,cur_h;
#define BIT(v,n) ((((uint32_t)(v))>>(n))&1u)
static int program(unsigned index)
{
 const timing_t *t;uint8_t bpp;
 uint32_t hd,hs,he,ht,hbs,hbe,vd,vs,ve,vt,vbs,vbe,pitch,off;
 if(!mmio||index>=nmodes)return VOFA_ABSENT;
 t=mode_timing(index);bpp=modes[index].bpp;
 hd=t->w/8u-1u;hs=t->hs/8u-1u;he=(t->hs+t->hw)/8u-1u;ht=t->ht/8u-5u;hbs=hd;hbe=t->ht/8u-1u;
 vd=t->h-1u;vs=t->vs-1u;ve=t->vs+t->vw-1u;vt=t->vt-2u;vbs=vd;vbe=t->vt-1u;
 pitch=(uint32_t)t->w*(bpp/8u);off=pitch/8u;
 crtc_w(0x1fu,0x57u);                                    /* unlock the extended registers */
 seq_w(0x01u,(uint8_t)(seq_r(0x01u)|0x20u));             /* screen off */
 wr8(NV_PRMVIO_MISC,(uint8_t)(0x2fu|((t->fl&1u)?0x40u:0u)|((t->fl&2u)?0x80u:0u)));
 crtc_w(0x11u,(uint8_t)(crtc_r(0x11u)&0x7fu));           /* CR0-7 write protect off */
 crtc_w(0x00u,(uint8_t)ht);crtc_w(0x01u,(uint8_t)hd);crtc_w(0x02u,(uint8_t)hbs);
 crtc_w(0x03u,(uint8_t)((hbe&0x1fu)|0x80u));crtc_w(0x04u,(uint8_t)hs);
 crtc_w(0x05u,(uint8_t)(((hbe&0x20u)<<2)|(he&0x1fu)));
 crtc_w(0x06u,(uint8_t)vt);
 crtc_w(0x07u,(uint8_t)(BIT(vt,8)|BIT(vd,8)<<1|BIT(vs,8)<<2|BIT(vbs,8)<<3|1u<<4|BIT(vt,9)<<5|BIT(vd,9)<<6|BIT(vs,9)<<7));
 crtc_w(0x08u,0);crtc_w(0x09u,(uint8_t)(BIT(vbs,9)<<5|0x40u));
 crtc_w(0x10u,(uint8_t)vs);crtc_w(0x11u,(uint8_t)((ve&0x0fu)|0x20u));crtc_w(0x12u,(uint8_t)vd);
 crtc_w(0x13u,(uint8_t)off);crtc_w(0x14u,0);crtc_w(0x15u,(uint8_t)vbs);crtc_w(0x16u,(uint8_t)vbe);
 crtc_w(0x17u,0xe3u);crtc_w(0x18u,0xffu);
 crtc_w(0x19u,(uint8_t)((off>>3)&0xe0u));                /* repaint0: offset bits 10:8 */
 crtc_w(0x1au,(uint8_t)(t->w<1280u?0x04u:0x00u));
 crtc_w(0x25u,(uint8_t)(BIT(vt,10)|BIT(vd,10)<<1|BIT(vs,10)<<2|BIT(vbs,10)<<3|BIT(hbe,6)<<4));
 crtc_w(0x2du,(uint8_t)(BIT(ht,8)|BIT(hd,8)<<1|BIT(hbs,8)<<2|BIT(hs,8)<<3));
 crtc_w(0x28u,(uint8_t)(bpp==8u?1u:2u));                 /* pixel depth */
 crtc_w(0x42u,(uint8_t)((crtc_r(0x42u)&~0x40u)|(BIT(off,11)<<6)));
 wr(NV_PCRTC_START,0);
 wr(NV_PRAMDAC_VPLL,calc_vpll(t->khz));
 wr(NV_PRAMDAC_PLLSEL,0x10000700u);                      /* VCLK from the programmed VPLL */
 wr(NV_PRAMDAC_GENERAL,bpp==16u?0x00101100u:0x00100100u);/* 8 bit DAC; 5:6:5 in 16 bpp */
 delay_us(5000);
 seq_w(0x01u,(uint8_t)(seq_r(0x01u)&~0x20u));            /* screen on */
 cur_bpp=bpp;cur_w=t->w;cur_h=t->h;
 return VOFA_OK;
}

/* ---------------------------------------------------------------- service */
static kernel_video_service_t service;
static vofa_mode_info_t info;
static int nv_chip(uint16_t d)
{
 return (d>=0x0200u&&d<=0x0203u)||(d>=0x0250u&&d<=0x025bu)||(d>=0x0280u&&d<=0x028cu);
}
static int nv_attach(const void *p)
{
 const pci_pnp_result_t *r=(const pci_pnp_result_t *)p;unsigned i,k;
 if(!r)return -1;
 for(i=0;i<r->nfuncs&&i<PCI_MAX_FUNCS;++i){
  const pci_func_t *f=&r->func[i];
  if(f->vendor!=0x10deu||(f->class_rev>>24)!=0x03u||f->problem||!nv_chip(f->device))continue;
  mmio=0;fb_cpu=0;
  for(k=0;k<f->nranges&&k<PCI_MAX_BARS;++k){
   const pci_range_t *g=&f->range[k];
   if(g->is_io)continue;
   if(g->bar==0u)mmio=(volatile uint8_t *)(uintptr_t)g->cpu_base;
   else if(g->bar==1u){fb_cpu=g->cpu_base;fb_size=g->size;}
  }
  if(!mmio||!fb_cpu)continue;
  chip_id=f->device;
  if((rd(0x000000u)>>20&0xffu)!=0x20u&&(rd(0x000000u)>>20&0xf0u)!=0x20u)continue;   /* PMC_BOOT_0: NV2x */
  xtal_khz=(rd(0x101000u)&0x40u)?14318u:13500u;
  vram_bytes=rd(0x10020cu)&0xff000000u;
  if(!vram_bytes||vram_bytes>fb_size)vram_bytes=fb_size>=(64u<<20)?(64u<<20):fb_size;
  crtc_w(0x1fu,0x57u);
  edid_ok=(uint8_t)read_edid();
  if(edid_ok)parse_edid();else{ndtd=0;monitor[0]=0;}
  build_modes();
  return nmodes?0:-1;
 }
 return -1;
}
static int nv_init(const vofa_io_t *io,uint8_t mode)
{
 int r;uint32_t n,i;
 bus_io=io;
 r=program(mode);
 if(r!=VOFA_OK)return r;
 n=(uint32_t)cur_w*cur_h*(cur_bpp/8u)/4u;
 for(i=0;i<n;++i)((volatile uint32_t *)fb_cpu)[i]=0;
 if(io&&io->render)io->render();
 return VOFA_OK;
}
static int nv_set_mode(const vofa_io_t *io,uint8_t mode){bus_io=io;return program(mode);}
static const vofa_mode_info_t *nv_mode_info(uint8_t mode)
{
 if(mode>=nmodes)return 0;
 info.width=modes[mode].w;info.height=modes[mode].h;
 info.bytes=(uint32_t)modes[mode].w*modes[mode].h*(modes[mode].bpp/8u);
 return &info;
}
static int nv_mode_index(uint16_t w,uint16_t h){(void)w;(void)h;return -1;}
static int nv_set_palette(const vofa_io_t *io,uint8_t index,uint8_t r,uint8_t g,uint8_t b)
{
 (void)io;
 if(!mmio)return -1;
 wr8(NV_PRMDIO_WIDX,index);
 wr8(NV_PRMDIO_DATA,(uint8_t)((r<<2)|(r>>4)));wr8(NV_PRMDIO_DATA,(uint8_t)((g<<2)|(g>>4)));wr8(NV_PRMDIO_DATA,(uint8_t)((b<<2)|(b>>4)));
 return 1;
}
static uint8_t nv_dac(void){return VOFA_DAC_24BIT;}
static const char *nv_dac_name(uint8_t t){(void)t;return "NV20 8-BIT RAMDAC";}
static uintptr_t nv_fb(void){return fb_cpu;}
static int nv_count(void){return (int)nmodes;}
static int nv_get(uint8_t i,uint16_t *w,uint16_t *h,uint8_t *bpp,uint16_t *hz)
{
 if(i>=nmodes)return -1;
 if(w)*w=modes[i].w;
 if(h)*h=modes[i].h;
 if(bpp)*bpp=modes[i].bpp;
 if(hz)*hz=modes[i].hz;
 return 0;
}
static int nv_find(uint16_t w,uint16_t h,uint8_t bpp)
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
static const char *nv_name(void)
{
 unsigned k=0;
 cat(name_buf,&k,"NVIDIA ");
 if(chip_id<=0x0203u)cat(name_buf,&k,"GEFORCE3 NV20 ");
 else cat(name_buf,&k,"GEFORCE4 TI NV25/28 ");
 catu(name_buf,&k,vram_bytes>>20);cat(name_buf,&k,"MB");
 return name_buf;
}
static const char *nv_monitor(void)
{
 if(!edid_ok)return "NO EDID (60 HZ MODES)";
 return monitor[0]?monitor:"EDID MONITOR";
}

int nv_module_main(const kernel_module_api_t *api)
{
 if(!api||api->magic!=KERNEL_MODULE_API_MAGIC||!api->register_service)return 0;
 service.magic=KERNEL_VIDEO_MAGIC;
 service.version=KERNEL_VIDEO_VERSION_PCI;
 service.size=(uint16_t)sizeof(service);
 service.init=nv_init;
 service.set_mode=nv_set_mode;
 service.mode_info=nv_mode_info;
 service.mode_index=nv_mode_index;
 service.set_palette=nv_set_palette;
 service.dac_type=nv_dac;
 service.dac_name=nv_dac_name;
 service.attach=nv_attach;
 service.fb_base=nv_fb;
 service.mode_count=nv_count;
 service.mode_get=nv_get;
 service.mode_find=nv_find;
 service.adapter_name=nv_name;
 service.monitor_name=nv_monitor;
 return api->register_service(KERNEL_SERVICE_VIDEO,KERNEL_VIDEO_VERSION_PCI,&service);
}
