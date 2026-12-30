#include "kernel_partition.h"
#include "kernel_block.h"
#include "block_device.h"

#define AHDI_TABLE_OFFSET 0x1c6u
#define AHDI_ENTRY_SIZE 12u

typedef struct {char id[4];uint32_t start,size;uint8_t accessible,device;} volume_t;
static volume_t volumes[KPART_MAX_VOLUMES];
static uint8_t volume_count,boot_volume,scan_truncated;
static uint8_t scan_device,boot_device,boot_slot;
static uint8_t sector_buffer[512];

static uint32_t be32(const uint8_t *p)
{return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];}
static int id_is(const uint8_t *entry,char a,char b,char c)
{return entry[1]==(uint8_t)a&&entry[2]==(uint8_t)b&&entry[3]==(uint8_t)c;}
static int volume_id(const uint8_t *entry)
{return id_is(entry,'G','E','M')||id_is(entry,'B','G','M')||id_is(entry,'F','3','2');}
static int add_raw(const char *id,uint32_t start,uint32_t size,uint8_t root_slot)
{
    if(!size||size-1u>0xffffffffUL-start)return 0;
    if(volume_count>=KPART_MAX_VOLUMES){scan_truncated=1;return 1;}
    volumes[volume_count].id[0]=id[0];volumes[volume_count].id[1]=id[1];
    volumes[volume_count].id[2]=id[2];volumes[volume_count].id[3]='\0';
    volumes[volume_count].start=start;volumes[volume_count].size=size;
    volumes[volume_count].accessible=1;volumes[volume_count].device=scan_device;
    if(scan_device==boot_device&&root_slot!=0xffu&&root_slot==boot_slot)boot_volume=volume_count;
    ++volume_count;return 1;
}
static int add_volume(const uint8_t *entry,uint32_t base,uint8_t root_slot)
{
    uint32_t relative=be32(entry+4),size=be32(entry+8);char id[3];
    if(!relative||!size||relative>0xffffffffUL-base)return 0;
    id[0]=(char)entry[1];id[1]=(char)entry[2];id[2]=(char)entry[3];
    return add_raw(id,base+relative,size,root_slot);
}

/* ---- tablica partycji MBR (pecet, pendrive'y, karty CF/SD), 29.12.2026 ----
   Czytana tylko wtedy, gdy na urzadzeniu nie ma partycji AHDI.  Typy:
   01 FAT12, 04/06/0E FAT16, 0B/0C FAT32, 05/0F/85 rozszerzona (lancuch EBR).
   Nosnik bez tablicy (BPB w sektorze 0, "superfloppy") tez jest woluminem. */
static uint32_t le32p(const uint8_t *p)
{return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);}
static const char *mbr_id(uint8_t type)
{
    if(type==0x0bu||type==0x0cu)return "F32";
    if(type==0x04u||type==0x06u||type==0x0eu)return "BGM";
    if(type==0x01u)return "GEM";
    return 0;
}
static int mbr_extended(uint8_t type){return type==0x05u||type==0x0fu||type==0x85u;}
static enum partition_state scan_ebr(uint32_t ext_base)
{
    uint32_t ebr=ext_base;uint8_t guard=0;
    while(ebr&&guard++<KPART_MAX_VOLUMES){
        const uint8_t *e0,*e1;const char *id;uint32_t rel,size;
        if(!kblock_read(ebr,1u,sector_buffer))return KPART_IO_FAILED;
        if(sector_buffer[510]!=0x55u||sector_buffer[511]!=0xaau)return KPART_READY;
        e0=sector_buffer+0x1be;e1=e0+16;
        id=mbr_id(e0[4]);rel=le32p(e0+8);size=le32p(e0+12);
        if(id&&rel&&!add_raw(id,ebr+rel,size,0xffu))return KPART_INVALID;
        if(!mbr_extended(e1[4]))break;
        rel=le32p(e1+8);if(!rel)break;
        ebr=ext_base+rel;
    }
    return KPART_READY;
}
static int looks_like_bpb(const uint8_t *b)
{
    uint32_t bps=(uint32_t)b[11]|((uint32_t)b[12]<<8);
    return (b[0]==0xebu||b[0]==0xe9u)&&(bps==512u||bps==1024u||bps==2048u||bps==4096u)&&
           b[13]&&!(b[13]&(b[13]-1u))&&b[16]>=1u&&b[16]<=2u;
}
static enum partition_state scan_mbr(const uint8_t *root)
{
    uint8_t i;enum partition_state st;uint32_t ext[4];uint8_t next=0;
    if(root[510]!=0x55u||root[511]!=0xaau)return KPART_READY;
    if(looks_like_bpb(root)){
        /* sektor 0 to sektor rozruchowy FAT: caly nosnik jest woluminem */
        uint32_t total=(uint32_t)root[19]|((uint32_t)root[20]<<8);
        if(!total)total=le32p(root+32);
        if(!add_raw(root[22]||root[23]?"BGM":"F32",0u,total,0xffu))return KPART_INVALID;
        return KPART_READY;
    }
    for(i=0;i<4u;++i){const uint8_t *e=root+446u+(uint32_t)i*16u;const char *id=mbr_id(e[4]);
        uint32_t rel=le32p(e+8),size=le32p(e+12);
        if(e[0]!=0x00u&&e[0]!=0x80u)return KPART_READY;   /* to nie jest tablica MBR */
        if(id&&rel){if(!add_raw(id,rel,size,0xffu))return KPART_INVALID;}
        else if(mbr_extended(e[4])&&rel)ext[next++]=rel;
    }
    for(i=0;i<next;++i){st=scan_ebr(ext[i]);if(st!=KPART_READY)return st;}
    return KPART_READY;
}

static enum partition_state scan_xgm(uint32_t chain_base)
{
    uint32_t descriptor=chain_base,visited[KPART_MAX_VOLUMES];uint8_t visits=0;
    if(!chain_base)return KPART_INVALID;
    while(descriptor){const uint8_t *logical,*link;uint32_t next,relative;uint8_t i;
        if(visits>=KPART_MAX_VOLUMES){scan_truncated=1;return KPART_READY;}
        for(i=0;i<visits;++i)if(visited[i]==descriptor)return KPART_INVALID;
        visited[visits++]=descriptor;
        if(!kblock_read(descriptor,1u,sector_buffer))return KPART_IO_FAILED;
        logical=sector_buffer+AHDI_TABLE_OFFSET;link=logical+AHDI_ENTRY_SIZE;
        if((logical[0]&1u)&&volume_id(logical)&&!add_volume(logical,descriptor,0xffu))return KPART_INVALID;
        if(!(link[0]&1u)||!id_is(link,'X','G','M'))break;
        relative=be32(link+4);if(!relative||relative>0xffffffffUL-chain_base)return KPART_INVALID;
        next=chain_base+relative;descriptor=next;
    }
    return KPART_READY;
}

static enum partition_state scan_roots(void)
{
    uint8_t root[512],slot,before=volume_count;enum partition_state state;
    if(!kblock_read(0,1u,root))return KPART_IO_FAILED;
    for(slot=0;slot<4u;++slot){const uint8_t *entry=root+AHDI_TABLE_OFFSET+(uint16_t)slot*AHDI_ENTRY_SIZE;
        if(!(entry[0]&1u))continue;
        if(id_is(entry,'X','G','M')){state=scan_xgm(be32(entry+4));if(state!=KPART_READY)return state;}
        else if(volume_id(entry)&&!add_volume(entry,0,slot))return KPART_INVALID;
    }
    if(volume_count==before&&scan_device!=BLOCK_FLOPPY_ID)return scan_mbr(root);
    return KPART_READY;
}

enum partition_state kpart_scan(uint8_t boot_dev,uint8_t boot_root,uint8_t acsi_devices,uint8_t ide_units)
{
    uint8_t dev;enum partition_state state;
    volume_count=0;boot_volume=0xffu;scan_truncated=0;
    boot_device=boot_dev;boot_slot=boot_root;
    if(boot_root>=4u)return KPART_INVALID;
    if(boot_dev==BLOCK_FLOPPY_ID){
        /* One device only, the current floppy: keep the previous behaviour. */
        scan_device=BLOCK_FLOPPY_ID;
        state=scan_roots();
        if(state!=KPART_READY)return state;
    }else{
        for(dev=0u;dev<8u;++dev){
            if(!(acsi_devices&(uint8_t)(1u<<dev)))continue;
            if(!kblock_select(dev))continue;
            scan_device=dev;
            state=scan_roots();
            if(state!=KPART_READY)return state;
        }
        for(dev=0u;dev<2u;++dev){
            if(!(ide_units&(uint8_t)(1u<<dev)))continue;
            if(!kblock_select((uint8_t)BLOCK_IDE_ID(dev)))continue;
            scan_device=(uint8_t)BLOCK_IDE_ID(dev);
            state=scan_roots();
            if(state!=KPART_READY)return state;
        }
    }
    if(boot_volume>=volume_count||!volumes[boot_volume].accessible)return KPART_INVALID;
    return KPART_READY;
}

int kpart_add_device(uint8_t device)
{
    uint8_t i,j,first=volume_count,old=kblock_device();int added=0;enum partition_state st;
    for(i=0;i<volume_count;++i)if(volumes[i].device==device)volumes[i].accessible=0;
    if(!kblock_select(device)){(void)kblock_select(old);return -1;}
    scan_device=device;
    st=scan_roots();
    /* the same volume again (unplugged and plugged back): reuse its letter */
    for(i=first;i<volume_count;){
        for(j=0;j<first;++j)if(volumes[j].device==device&&!volumes[j].accessible&&
            volumes[j].start==volumes[i].start&&volumes[j].size==volumes[i].size)break;
        if(j<first){uint8_t k;volumes[j].accessible=1;++added;
            for(k=i;k+1u<volume_count;++k)volumes[k]=volumes[k+1u];
            --volume_count;}
        else{++added;++i;}
    }
    /* a new layout on the device (DISKS.APP): its old letters first, in order,
       so D: stays D: after repartitioning instead of drifting to the end */
    for(i=first;i<volume_count;){
        for(j=0;j<first;++j)if(volumes[j].device==device&&!volumes[j].accessible)break;
        if(j<first){uint8_t k;volumes[j]=volumes[i];volumes[j].accessible=1;
            for(k=i;k+1u<volume_count;++k)volumes[k]=volumes[k+1u];
            --volume_count;}
        else ++i;
    }
    (void)kblock_select(old);
    return st==KPART_IO_FAILED?-1:added;
}
void kpart_remove_device(uint8_t device)
{uint8_t i;for(i=0;i<volume_count;++i)if(volumes[i].device==device)volumes[i].accessible=0;}

uint8_t kpart_count(void){return volume_count;}
int kpart_truncated(void){return scan_truncated;}
const char *kpart_id(uint8_t index){return index<volume_count?volumes[index].id:"???";}
uint32_t kpart_size(uint8_t index){return index<volume_count?volumes[index].size:0;}
uint32_t kpart_start(uint8_t index){return index<volume_count?volumes[index].start:0;}
uint8_t kpart_device(uint8_t index){return index<volume_count?volumes[index].device:BLOCK_FLOPPY_ID;}
int kpart_accessible(uint8_t index){return index<volume_count&&volumes[index].accessible;}
int kpart_is_boot(uint8_t index){return index<volume_count&&index==boot_volume;}
uint32_t kpart_boot_start(void){return volumes[boot_volume].start;}
const char *kpart_boot_id(void){return volumes[boot_volume].id;}
uint8_t kpart_boot_device(void){return volumes[boot_volume].device;}
