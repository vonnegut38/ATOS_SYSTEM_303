/* kernel_floppy.c - formatting a floppy in drive A:/B: (FILE -> FORMAT).
 *
 * The BIOS module only READS floppies (hw/fdc.c, hw/fat12.c).  Formatting
 * is done here, in the kernel, one step per system call so the desktop stays
 * alive between tracks (ATOS_CALL_FLOPPY_FORMAT, op in d1):
 *
 *   op 0  low-level format of one track (d2 = drive<<16 | track<<8 | side):
 *         the WD1772 "write track" with the same raw track image EmuTOS
 *         builds in flopfmt() (9 x 512-byte sectors, DD, interleave 1);
 *   op 1  write the empty file system (d2 = drive<<16 | sides<<8, a0 = label):
 *         boot sector with an Atari BPB (720 KB: 2 sides, 80 tracks, 9 spt,
 *         2 sectors/cluster, 112 root entries, 5 sectors/FAT, media F9),
 *         both FATs and the root directory, by "write sector";
 *   op 2  done (d2 = drive): head back to track 0, deselect.
 *
 * Hatari cannot "write track" into .ST/.MSA images (FDC lost data); the caller
 * then skips op 0 and does op 1 only - a quick format of an already formatted
 * disk, which is also what a real ST user does with a used diskette.
 *
 * Register protocol as in hw/fdc.c and EmuTOS bios/floppy.c: DMA control
 * 0xffff8606 selects the FDC register, 0xffff8604 is the data; write commands
 * set the DMA write bit (0x100) and toggle it once to flush the DMA FIFO.
 */
#include <stdint.h>
#include "hardware.h"
#include "psg.h"
#include "kernel_memory.h"

#define FDC_CS      0x0080u
#define FDC_TR      0x0082u
#define FDC_SR      0x0084u
#define FDC_DR      0x0086u
#define DMA_SC      0x0090u          /* sector count register, FDC side */
#define DMA_WR      0x0100u
#define CMD_RESTORE 0x03u            /* restore, 3 ms step */
#define CMD_SEEK    0x13u            /* seek, 3 ms step */
#define CMD_WRITE   0xA0u            /* write sector */
#define CMD_WTRACK  0xF0u            /* write track */
#define CMD_IRUPT   0xD0u
#define ST_BUSY     0x01u
#define ST_LOST     0x04u
#define ST_CRC      0x08u
#define ST_RNF      0x10u
#define ST_WPROT    0x40u

#define SPT         9u
#define TRACKS      80u
#define TRACK_SIZE  6250u            /* DD raw track */
#define LEADER      60u

uint32_t kdbg_floppy_status,kdbg_floppy_op,kdbg_floppy_back[4];

static uint8_t *dma_buf;             /* ST-RAM: the DMA chip sees 24 bits only */

static void fdelay(void){volatile unsigned i;for(i=0u;i<40u;++i)__asm__ volatile("nop");}
static void fset(uint16_t reg,uint16_t v){REG16(DMA_CONTROL)=reg;fdelay();REG16(DMA_DATA)=v;}
static uint16_t fget(uint16_t reg){REG16(DMA_CONTROL)=reg;fdelay();return REG16(DMA_DATA);}
static void faddr(const void *p)
{
    uint32_t a=(uint32_t)(uintptr_t)p;
    REG8(DMA_ADDR_LOW)=(uint8_t)a;REG8(DMA_ADDR_MID)=(uint8_t)(a>>8);REG8(DMA_ADDR_HIGH)=(uint8_t)(a>>16);
}
static void fselect(unsigned drive,unsigned side)
{
    uint8_t n=0x07u;
    n=(uint8_t)(n&(drive?~4u:~2u));
    if(side)n=(uint8_t)(n&~1u);
    psg_port_a_modify(0x07u,n);
}
/* Wait for the end of a command: polling BUSY, long enough for a spin-up
   (~1 s) plus a full revolution of write track at 32 MHz. */
/* ctl = the DMA control word to poll with: during a WRITE it must keep the
   write bit (0x100) set - toggling it resets the DMA (sector count -> 0), and
   the FDC then writes zeros (Hatari models this exactly like the hardware). */
static int fwait_ctl(uint16_t ctl)
{
    uint32_t t;
    fdelay();fdelay();
    for(t=0u;t<4000000u;++t){
        REG16(DMA_CONTROL)=ctl;
        {volatile unsigned i;for(i=0u;i<4u;++i)__asm__ volatile("nop");}
        if(!(REG16(DMA_DATA)&ST_BUSY))return 1;
    }
    fset(FDC_CS,CMD_IRUPT);fdelay();
    return 0;
}
static int fwait(void){return fwait_ctl(FDC_CS);}
static int fseek(unsigned track)
{
    fset(FDC_DR,(uint16_t)track);
    fset(FDC_CS,CMD_SEEK);
    if(!fwait())return -2;
    (void)fget(FDC_CS);
    return 0;
}
static int ferr(uint16_t st)
{
    kdbg_floppy_status=st;
    if(st&ST_WPROT)return -13;       /* write protected */
    if(st&ST_RNF)return -8;          /* sector not found: unformatted disk */
    if(st&ST_CRC)return -4;
    if(st&ST_LOST)return -100;       /* lost data: write track not possible */
    return 0;
}
static void dma_write_start(unsigned count)
{
    REG16(DMA_CONTROL)=DMA_SC;fdelay();          /* toggle the write bit: */
    REG16(DMA_CONTROL)=DMA_SC|DMA_WR;fdelay();   /* flushes the DMA FIFO */
    REG16(DMA_DATA)=(uint16_t)count;
}
static int buffer(void)
{
    if(!dma_buf)dma_buf=(uint8_t *)kmem_alloc(8192u,2u,KMEM_OWNER_KERNEL,KMEM_READ|KMEM_WRITE,0);
    return dma_buf&&(uint32_t)(uintptr_t)dma_buf<0x01000000u;
}
static void fill(uint8_t **s,uint8_t v,unsigned n){while(n--)*(*s)++=v;}

static int format_track(unsigned drive,unsigned track,unsigned side)
{
    uint8_t *s;unsigned i,j;
    if(!buffer())return -39;
    s=dma_buf;                       /* only now: buffer() allocates it */
    fill(&s,0x4e,LEADER);
    for(i=0;i<SPT;++i){
        fill(&s,0x00,12);fill(&s,0xf5,3);
        *s++=0xfe;*s++=(uint8_t)track;*s++=(uint8_t)side;*s++=(uint8_t)(i+1u);*s++=2;*s++=0xf7;
        fill(&s,0x4e,22);fill(&s,0x00,12);fill(&s,0xf5,3);
        *s++=0xfb;
        for(j=0;j<512u;j+=2){*s++=0xe5;*s++=0xe5;}
        *s++=0xf7;
        fill(&s,0x4e,40);
    }
    fill(&s,0x4e,TRACK_SIZE-LEADER-614u*SPT);
    fselect(drive,side);
    (void)fget(FDC_CS);
    if(fseek(track))return -2;
    faddr(dma_buf);
    dma_write_start((TRACK_SIZE+511u)/512u);
    fset(FDC_CS|DMA_WR,CMD_WTRACK);
    if(!fwait_ctl(FDC_CS|DMA_WR))return -2;
    return ferr(fget(FDC_CS|DMA_WR));
}

static int write_sector(unsigned drive,unsigned lba,unsigned sides,const uint8_t *data)
{
    unsigned sector=lba%SPT+1u,head=(lba/SPT)%sides,track=lba/(SPT*sides),i;
    if(!buffer())return -39;
    for(i=0;i<512u;++i)dma_buf[i]=data?data[i]:0u;
    fselect(drive,head);
    (void)fget(FDC_CS);
    if(fseek(track))return -2;
    fset(FDC_SR,(uint16_t)sector);
    faddr(dma_buf);
    dma_write_start(1u);
    fset(FDC_CS|DMA_WR,CMD_WRITE);
    if(!fwait_ctl(FDC_CS|DMA_WR))return -2;
    return ferr(fget(FDC_CS|DMA_WR));
}

/* Read-back of the boot sector with the same DMA path (verification). */
static int read_sector0(unsigned drive)
{
    if(!buffer())return -39;
    fselect(drive,0);
    (void)fget(FDC_CS);
    if(fseek(0))return -2;
    fset(FDC_SR,1u);
    faddr(dma_buf);
    REG16(DMA_CONTROL)=DMA_SC|DMA_WR;fdelay();   /* toggle: flush, then read */
    REG16(DMA_CONTROL)=DMA_SC;fdelay();
    REG16(DMA_DATA)=1u;
    fset(FDC_CS,0x80u);
    if(!fwait())return -2;
    {int r=ferr(fget(FDC_CS));unsigned k;
     for(k=0;k<4u;++k)kdbg_floppy_back[k]=((uint32_t)dma_buf[k*4]<<24)|((uint32_t)dma_buf[k*4+1]<<16)|((uint32_t)dma_buf[k*4+2]<<8)|dma_buf[k*4+3];
     if(r)return r;}
    return (dma_buf[11]==0x00u&&dma_buf[12]==0x02u)?0:-20;
}
static void le16(uint8_t *p,unsigned v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}

static int write_filesystem(unsigned drive,unsigned sides,const char *label)
{
    static uint8_t sec[512];
    unsigned total=TRACKS*SPT*sides,spf=sides>1u?5u:2u,lba,i;int r;
    static uint32_t serial=0x2a5c71u;
    /* boot sector (not executable: checksum left alone) */
    for(i=0;i<512u;++i)sec[i]=0;
    sec[0]=0x60;sec[1]=0x38;                       /* bra.s, like TOS */
    {const char *o="ATOS  ";for(i=0;i<6u;++i)sec[2+i]=(uint8_t)o[i];}
    serial=serial*1103515245u+12345u;
    sec[8]=(uint8_t)serial;sec[9]=(uint8_t)(serial>>8);sec[10]=(uint8_t)(serial>>16);
    le16(sec+11,512u);sec[13]=2;le16(sec+14,1u);sec[16]=2;
    le16(sec+17,112u);le16(sec+19,total);sec[21]=sides>1u?0xf9:0xf8;
    le16(sec+22,spf);le16(sec+24,SPT);le16(sec+26,sides);le16(sec+28,0u);
    if((r=write_sector(drive,0,sides,sec))!=0)return r;
    /* two FATs */
    for(lba=1;lba<1u+2u*spf;++lba){
        for(i=0;i<512u;++i)sec[i]=0;
        if(lba==1u||lba==1u+spf){sec[0]=sides>1u?0xf9:0xf8;sec[1]=0xff;sec[2]=0xff;}
        if((r=write_sector(drive,lba,sides,sec))!=0)return r;
    }
    /* root directory: 112 entries = 7 sectors, optional volume label */
    for(i=0;i<7u;++i){
        unsigned k;
        for(k=0;k<512u;++k)sec[k]=0;
        if(i==0u&&label&&label[0]){
            for(k=0;k<11u;++k)sec[k]=' ';
            for(k=0;k<11u&&label[k];++k){char c=label[k];if(c>='a'&&c<='z')c=(char)(c-32);sec[k]=(uint8_t)c;}
            sec[11]=0x08;
        }
        if((r=write_sector(drive,1u+2u*spf+i,sides,sec))!=0)return r;
    }
    return 0;
}

/* op 0/1/2, see the top of the file.  label may be 0. */
int32_t kernel_floppy_format(uint32_t op,uint32_t arg,const char *label)
{
    unsigned drive=(arg>>16)&1u;
    int32_t r;
    kdbg_floppy_op=op;
    if(op==0u){
        unsigned track=(arg>>8)&0xffu,side=arg&1u;
        if(track>=TRACKS)return -1;
        r=format_track(drive,track,side);
    }else if(op==1u){
        unsigned sides=((arg>>8)&0xffu)==1u?1u:2u;
        r=write_filesystem(drive,sides,label);
    }else{
        r=read_sector0(drive);       /* verify with our own DMA read */
        fselect(drive,0);
        fset(FDC_CS,CMD_RESTORE);
        if(!fwait()&&!r)r=-2;
        (void)fget(FDC_CS);
    }
    return r;
}
