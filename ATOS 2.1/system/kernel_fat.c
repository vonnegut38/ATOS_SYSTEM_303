#include "kernel_fat.h"
#include "kernel_hostfs.h"   /* drive Z: (host folder) */
#include "kernel_block.h"
#include "kernel_memory.h"
#include "kernel_sessions.h"   /* SESSION_COUNT for the per-console mounts */

static uint8_t sector_buffer[512];
static uint8_t fat_cache[512];
static uint32_t fat_cache_lba=0xffffffffUL,fat_cache_gen;
/* chain_seen to bitmapa lancucha FAT uzywana tylko przez CPU (bez DMA i
   przerwan), wiec trzymamy ja w TT RAM - w ST zostaje tylko io_data,
   ktora uczestniczy w przesylach sektorow. */
#define CHAIN_SEEN_BYTES 8192u
static uint8_t *chain_seen;      /* alokowane w kfat_mount (prefer TT) */
/* Per-console mount state (v10: independent mounts per session).  Every FAT
   access works on the active context; kfat_select_session() switches it and
   follows the context's block transport, so two consoles can sit on different
   volumes.  The macro aliases keep the rest of the file unchanged. */
typedef struct {
    char id[4];
    uint16_t sector_size;
    uint32_t volume_start,fat_start,root_start,data_start,cluster_count;
    uint16_t root_sectors,cluster_sectors;
    enum fat_health health;
    uint32_t fat_sectors;
    uint8_t fat_copies,fat_bits,device,pad;
    uint32_t root_cluster,alloc_hint,fsinfo_lba,fs_free;   /* FAT32 (29.12.2026) */
    uint8_t fsinfo_stale;
} fat_mount_t;
static fat_mount_t fat_mounts[SESSION_COUNT];
static fat_mount_t *fat=&fat_mounts[0];
#define partition_id            (fat->id)
#define logical_sector_size     (fat->sector_size)
#define volume_start            (fat->volume_start)
#define fat_start               (fat->fat_start)
#define root_start              (fat->root_start)
#define data_start              (fat->data_start)
#define cluster_count           (fat->cluster_count)
#define root_physical_sectors   (fat->root_sectors)
#define cluster_physical_sectors (fat->cluster_sectors)
#define volume_health           (fat->health)
#define fat_sectors             (fat->fat_sectors)
#define fat_copies              (fat->fat_copies)
#define fat_bits                (fat->fat_bits)
static int write_failed;
/* long file names (VFAT), see the block before kfat_volume_repair() */
#define LFN_MAX 255u
static int path_component_long(const char **path,char name[11],char raw[LFN_MAX+1u]);
static enum fat_file_state component_short(uint32_t dir,int kind,const char *raw,char name[11]);

static uint16_t le16(const uint8_t *p)
{return (uint16_t)p[0]|((uint16_t)p[1]<<8);}
static void put16(uint8_t *p,uint16_t v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
static void put32(uint8_t *p,uint32_t v){put16(p,(uint16_t)v);put16(p+2,(uint16_t)(v>>16));}
static uint32_t le32(const uint8_t *p)
{return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);}
static int power_of_two(uint32_t value)
{return value&&!(value&(uint32_t)(value-1u));}
/* FAT12 marks end-of-chain at 0xFF8, FAT16 at 0xFFF8; reserved/bad similarly. */
static int fat_is_eoc(uint32_t v){return v>=(fat_bits==12u?0x0ff8u:fat_bits==16u?0xfff8u:0x0ffffff8u);}
static int fat_is_bad(uint32_t v){return v==(fat_bits==12u?0x0ff7u:fat_bits==16u?0xfff7u:0x0ffffff7u);}
static uint32_t fat_eoc(void){return fat_bits==32u?0x0fffffffu:0xffffu;}
/* FAT32 trzyma starsze 16 bitow numeru klastra w bajtach 20-21 wpisu. */
static uint32_t ent_cluster(const uint8_t *e){return (uint32_t)le16(e+26)|(fat_bits==32u?(uint32_t)le16(e+20)<<16:0u);}
static void set_ent_cluster(uint8_t *e,uint32_t c){put16(e+26,(uint16_t)c);put16(e+20,fat_bits==32u?(uint16_t)(c>>16):0u);}
/* bity czystosci w FAT[1] */
#define FAT_CLEAN_BIT (fat_bits==32u?0x08000000u:0x8000u)
#define FAT_NOERR_BIT (fat_bits==32u?0x04000000u:0x4000u)
static enum fat_file_state find_in_directory(uint32_t directory,const char name[11],
                                              uint32_t *cluster,uint32_t *size,uint8_t *attributes);

const char *kfat_partition_id(void){return partition_id;}
uint16_t kfat_sector_size(void){return logical_sector_size;}
enum fat_health kfat_health(void){return volume_health;}
/* Switch the active mount context to a console's own volume.  Also follows the
   transport, but only when the device actually changes (kblock_select clears
   the sector cache, so a no-op call would thrash it).  Returns whether that
   console currently has a USABLE volume: a failed transport switch leaves the
   block layer not-ready, so the context must not be reported as mounted - the
   caller would otherwise read the failure as "file not found". */
int kfat_select_session(unsigned session)
{
    if(session>=SESSION_COUNT)session=0;
    if(fat!=&fat_mounts[session])fat=&fat_mounts[session];
    if(!fat->sector_size)return 0;
    /* Follow the session's transport.  A select is attempted when the device
       differs OR the block layer is not ready - the failed select above leaves
       block_device pointing at the unreachable device, so comparing devices
       alone would report a dead transport as usable.  A no-op call (same
       device, ready) is still avoided: kblock_select clears the sector cache. */
    if(fat->device!=kblock_device()||!kblock_is_ready())
        if(!kblock_select(fat->device))return 0;
    return 1;
}

static int same_name(const uint8_t *entry,const char name[11])
{uint8_t i;for(i=0;i<11u;++i)if(entry[i]!=(uint8_t)name[i])return 0;return 1;}

static uint8_t fat_straddle[512];
static int read_fat_entry(uint32_t cluster,uint32_t *next)
{
    ++kfat_counts[0];
    if(fat_bits==12u){
        /* FAT12 packs 1.5 bytes per entry; an entry may straddle a sector. */
        uint32_t offset=(uint32_t)cluster+(cluster>>1);
        uint32_t off=(uint32_t)(offset&511u),v;uint8_t hi;
        if(!kblock_read(fat_start+(offset>>9),1u,sector_buffer))return 0;
        if(off==511u){if(!kblock_read(fat_start+(offset>>9)+1u,1u,fat_straddle))return 0;hi=fat_straddle[0];}
        else hi=sector_buffer[off+1u];
        v=(uint32_t)((uint32_t)sector_buffer[off]|((uint32_t)hi<<8));
        *next=(cluster&1u)?(uint32_t)(v>>4):(uint32_t)(v&0x0fffu);
        return 1;
    }
    {uint32_t offset=(uint32_t)cluster*(fat_bits==32u?4u:2u),lba=fat_start+offset/512u;
     /* One FAT sector of our own: walking a chain reads the same sector for
        256 clusters in a row, and copying it out of the block cache every
        time was most of the boot (TOSDISK.IMG extents: ~11 s emulated). */
     if(lba!=fat_cache_lba||kblock_generation()!=fat_cache_gen){
         if(!kblock_read(lba,1u,fat_cache)){fat_cache_lba=0xffffffffUL;return 0;}
         fat_cache_lba=lba;fat_cache_gen=kblock_generation();
     }
     if(fat_bits==32u)*next=le32(fat_cache+(offset&511u))&0x0fffffffu;
     else *next=le16(fat_cache+(uint32_t)(offset&511u));
     return 1;}
}

int kfat_tos_bpb(uint16_t words[9])
{
    uint32_t scale,v[9];unsigned i;
    if(!words||!logical_sector_size||!fat_copies)return 0;
    scale=logical_sector_size/512u;
    if(!scale)return 0;
    v[0]=logical_sector_size;
    v[1]=cluster_physical_sectors/scale;
    v[2]=(uint32_t)cluster_physical_sectors*512u;
    v[3]=root_physical_sectors/scale;
    v[4]=fat_sectors/scale;
    v[5]=(fat_start-volume_start+fat_sectors*(fat_copies-1u))/scale;
    v[6]=(data_start-volume_start)/scale;
    v[7]=cluster_count;
    v[8]=(fat_bits==16u?1u:0u)|(fat_copies==1u?2u:0u);
    for(i=0;i<9u;i++)if(v[i]>65535u)return 0;
    for(i=0;i<9u;i++)words[i]=(uint16_t)v[i];
    return 1;
}
int kfat_free_clusters(uint32_t *count)
{
    uint32_t c,n=0;uint32_t entry;
    if(!count||!logical_sector_size)return 0;
    if(fat_bits==32u){
        /* FSInfo, jesli wiarygodne; pelny przeglad tylko dla malych woluminow */
        if(!fat->fsinfo_stale&&fat->fs_free<=cluster_count){*count=fat->fs_free;return 1;}
        if(cluster_count>262144u)return 0;
    }
    for(c=2u;c<cluster_count+2u;c++){
        if(!read_fat_entry(c,&entry))return 0;
        if(!entry)++n;
    }
    *count=n;return 1;
}

/* Volume size for SMBD.SYS (FileFsSizeInformation): clusters, free clusters,
   bytes per cluster.  Free count unknown (large FAT32 without FSInfo): half. */
int kfat_space(uint32_t *total,uint32_t *free_count,uint32_t *cluster_bytes)
{
    if(!logical_sector_size||!total||!free_count||!cluster_bytes)return 0;
    *total=cluster_count;*cluster_bytes=(uint32_t)cluster_physical_sectors*512u;
    if(!kfat_free_clusters(free_count))*free_count=cluster_count/2u;
    return 1;
}

static enum fat_file_state scan_directory_sector(uint32_t lba,const char name[11],
                                                  uint8_t want_directory,uint32_t *cluster,uint32_t *size)
{
    uint8_t i;if(!kblock_read(lba,1u,sector_buffer))return FAT_FILE_IO_FAILED;
    for(i=0;i<16u;++i){const uint8_t *e=sector_buffer+(uint32_t)i*32u;
        if(e[0]==0)return FAT_FILE_NOT_FOUND;
        if(e[0]==0xe5u||(e[11]&0x0fu)==0x0fu||(e[11]&0x08u))continue;
        if(((e[11]&0x10u)!=0)!=want_directory)continue;
        if(same_name(e,name)){if(cluster)*cluster=ent_cluster(e);if(size)*size=le32(e+28);return FAT_FILE_FOUND;}
    }
    return FAT_FILE_CORRUPT; /* Sector valid, requested entry not in this sector. */
}

static enum fat_file_state locate_system_file(const char name[11],uint32_t *file_cluster,uint32_t *size)
{
    static const char system_name[11]={'S','Y','S','T','E','M',' ',' ',' ',' ',' '};
    uint32_t i;uint32_t directory=0,cluster,next,slow,fast;enum fat_file_state state;
    if(!logical_sector_size||!name||!size)return FAT_FILE_CORRUPT;
    if(fat_bits==32u){uint32_t sz;uint8_t at;
        state=find_in_directory(0,system_name,&directory,&sz,&at);
        if(state!=FAT_FILE_FOUND)return state;
        if(!(at&0x10u))return FAT_FILE_NOT_FOUND;}
    else for(i=0;i<root_physical_sectors;++i){state=scan_directory_sector(root_start+i,system_name,1,&directory,0);if(state==FAT_FILE_FOUND)break;if(state==FAT_FILE_IO_FAILED||state==FAT_FILE_NOT_FOUND)return state;}
    if(!directory)return FAT_FILE_NOT_FOUND;
    cluster=slow=fast=directory;
    for(i=0;i<256u;++i){uint32_t s;
        if(cluster<2u||(uint32_t)cluster>cluster_count+1u)return FAT_FILE_CORRUPT;
        for(s=0;s<cluster_physical_sectors;++s){uint32_t lba=data_start+(uint32_t)(cluster-2u)*cluster_physical_sectors+s;uint32_t found=0;state=scan_directory_sector(lba,name,0,&found,size);if(state==FAT_FILE_FOUND){if(file_cluster)*file_cluster=found;return state;}if(state==FAT_FILE_IO_FAILED||state==FAT_FILE_NOT_FOUND)return state;}
        if(!read_fat_entry(cluster,&next))return FAT_FILE_IO_FAILED;
        if(fat_is_eoc(next))return FAT_FILE_NOT_FOUND;
        if(next<2u||fat_is_bad(next))return FAT_FILE_CORRUPT;
        cluster=next;
        if(!fat_is_eoc(slow)&&!read_fat_entry(slow,&slow))return FAT_FILE_IO_FAILED;
        if(!fat_is_eoc(fast)&&!read_fat_entry(fast,&fast))return FAT_FILE_IO_FAILED;
        if(!fat_is_eoc(fast)&&!read_fat_entry(fast,&fast))return FAT_FILE_IO_FAILED;
        if(!fat_is_eoc(slow)&&!fat_is_eoc(fast)&&slow==fast)return FAT_FILE_CORRUPT;
    }
    return FAT_FILE_CORRUPT;
}

enum fat_file_state kfat_find_system_file(const char name[11],uint32_t *size)
{return locate_system_file(name,0,size);}

static void copy_bytes(uint8_t *destination,const uint8_t *source,uint32_t count)
{
    /* longs for the aligned middle when both share the alignment */
    if((((uintptr_t)destination^(uintptr_t)source)&3u)==0u){
        while(count&&((uintptr_t)destination&3u)){*destination++=*source++;--count;}
        while(count>=16u){uint32_t *d=(uint32_t *)(void *)destination;const uint32_t *q=(const uint32_t *)(const void *)source;
            d[0]=q[0];d[1]=q[1];d[2]=q[2];d[3]=q[3];destination+=16;source+=16;count-=16u;}
        while(count>=4u){*(uint32_t *)(void *)destination=*(const uint32_t *)(const void *)source;destination+=4;source+=4;count-=4u;}
    }
    while(count--)*destination++=*source++;
}

enum fat_file_state kfat_load_system_file(const char name[11],void *destination,
                                          uint32_t capacity,uint32_t *size)
{
    uint32_t cluster,next,s;uint32_t file_size,remaining,needed,index;uint8_t *out=(uint8_t *)destination;
    enum fat_file_state state=locate_system_file(name,&cluster,&file_size);
    if(state!=FAT_FILE_FOUND)return state;
    if(!destination||!file_size||capacity<file_size)return FAT_FILE_CORRUPT;
    needed=(file_size+(uint32_t)cluster_physical_sectors*512u-1u)/((uint32_t)cluster_physical_sectors*512u);
    if(!needed||needed>cluster_count)return FAT_FILE_CORRUPT;
    remaining=file_size;
    for(index=0;index<needed;++index){
        if(cluster<2u||(uint32_t)cluster>cluster_count+1u)return FAT_FILE_CORRUPT;
        for(s=0;s<cluster_physical_sectors&&remaining;++s){uint32_t amount;
            uint32_t lba=data_start+(uint32_t)(cluster-2u)*cluster_physical_sectors+s;
            if(!kblock_read(lba,1u,sector_buffer))return FAT_FILE_IO_FAILED;
            amount=remaining<512u?(uint32_t)remaining:512u;copy_bytes(out,sector_buffer,amount);out+=amount;remaining-=amount;
        }
        if(!read_fat_entry(cluster,&next))return FAT_FILE_IO_FAILED;
        if(index+1u<needed){if(next<2u||fat_is_eoc(next)||fat_is_bad(next))return FAT_FILE_CORRUPT;cluster=next;}
        else if(!fat_is_eoc(next))return FAT_FILE_CORRUPT;
    }
    if(remaining)return FAT_FILE_CORRUPT;
    *size=file_size;
    return FAT_FILE_FOUND;
}

/* ---- driver directory (\SYSTEM\DRV) ----------------------------------------
   Graphics drivers live in their own directory, so adding a chip is a new file
   plus one manifest entry and never touches the rest of the tree.  The normal
   module loader reads \SYSTEM flat, so this pair walks one level deeper. */
static enum fat_file_state locate_in_directory(uint32_t directory,const char name[11],
                                               uint32_t *file_cluster,uint32_t *size)
{
    uint32_t cluster=directory,next,s,slow,fast;uint32_t i;
    if(directory<2u)return FAT_FILE_NOT_FOUND;
    slow=fast=cluster;
    for(i=0;i<256u;++i){
        if(cluster<2u||(uint32_t)cluster>cluster_count+1u)return FAT_FILE_CORRUPT;
        for(s=0;s<cluster_physical_sectors;++s){
            uint32_t lba=data_start+(uint32_t)(cluster-2u)*cluster_physical_sectors+s;
            uint32_t found=0;enum fat_file_state state=scan_directory_sector(lba,name,0,&found,size);
            if(state==FAT_FILE_FOUND){if(file_cluster)*file_cluster=found;return state;}
            if(state==FAT_FILE_IO_FAILED)return state;
        }
        if(!read_fat_entry(cluster,&next))return FAT_FILE_IO_FAILED;
        if(fat_is_eoc(next))return FAT_FILE_NOT_FOUND;
        if(next<2u||fat_is_bad(next))return FAT_FILE_CORRUPT;
        cluster=next;
        if(!fat_is_eoc(slow)&&!read_fat_entry(slow,&slow))return FAT_FILE_IO_FAILED;
        if(!fat_is_eoc(fast)&&!read_fat_entry(fast,&fast))return FAT_FILE_IO_FAILED;
        if(!fat_is_eoc(fast)&&!read_fat_entry(fast,&fast))return FAT_FILE_IO_FAILED;
        if(!fat_is_eoc(slow)&&!fat_is_eoc(fast)&&slow==fast)return FAT_FILE_CORRUPT;
    }
    return FAT_FILE_CORRUPT;
}
/* Cluster of a directory \SYSTEM\<dir>, or 0 when it does not exist. */
static uint32_t system_subdirectory(const char dir[11])
{
    static const char system_name[11]={'S','Y','S','T','E','M',' ',' ',' ',' ',' '};
    uint32_t directory=0,cluster,next,s,slow,fast;uint32_t i;
    if(!logical_sector_size)return 0;
    if(fat_bits==32u){uint32_t sz;uint8_t at;
        if(find_in_directory(0,system_name,&directory,&sz,&at)!=FAT_FILE_FOUND||!(at&0x10u))return 0;}
    else for(i=0;i<root_physical_sectors;++i){
        enum fat_file_state st=scan_directory_sector(root_start+i,system_name,1,&directory,0);
        if(st==FAT_FILE_FOUND)break;
        if(st==FAT_FILE_IO_FAILED||st==FAT_FILE_NOT_FOUND)return 0;
    }
    if(!directory)return 0;
    cluster=slow=fast=directory;
    for(i=0;i<256u;++i){
        if(cluster<2u||(uint32_t)cluster>cluster_count+1u)return 0;
        for(s=0;s<cluster_physical_sectors;++s){
            uint32_t lba=data_start+(uint32_t)(cluster-2u)*cluster_physical_sectors+s;
            uint32_t found=0;enum fat_file_state st=scan_directory_sector(lba,dir,1,&found,0);
            if(st==FAT_FILE_FOUND)return found;
            if(st==FAT_FILE_IO_FAILED)return 0;
        }
        if(!read_fat_entry(cluster,&next))return 0;
        if(fat_is_eoc(next))break;
        if(next<2u||fat_is_bad(next))return 0;
        cluster=next;
        if(!fat_is_eoc(slow)&&!read_fat_entry(slow,&slow))return 0;
        if(!fat_is_eoc(fast)&&!read_fat_entry(fast,&fast))return 0;
        if(!fat_is_eoc(fast)&&!read_fat_entry(fast,&fast))return 0;
        if(!fat_is_eoc(slow)&&!fat_is_eoc(fast)&&slow==fast)return 0;
    }
    return 0;
}
static uint32_t driver_directory(void)
{
    static const char drv_name[11]={'D','R','V',' ',' ',' ',' ',' ',' ',' ',' '};
    return system_subdirectory(drv_name);
}
enum fat_file_state kfat_find_driver_file(const char name[11],uint32_t *size)
{
    uint32_t dir=driver_directory();
    if(!dir)return FAT_FILE_NOT_FOUND;
    return locate_in_directory(dir,name,0,size);
}
enum fat_file_state kfat_load_driver_file(const char name[11],void *destination,
                                          uint32_t capacity,uint32_t *size)
{
    uint32_t cluster,next,s;uint32_t file_size,remaining,needed,index;uint8_t *out=(uint8_t *)destination;
    uint32_t dir=driver_directory();
    enum fat_file_state state;
    if(!dir)return FAT_FILE_NOT_FOUND;
    state=locate_in_directory(dir,name,&cluster,&file_size);
    if(state!=FAT_FILE_FOUND)return state;
    if(!destination||!file_size||capacity<file_size)return FAT_FILE_CORRUPT;
    needed=(file_size+(uint32_t)cluster_physical_sectors*512u-1u)/((uint32_t)cluster_physical_sectors*512u);
    if(!needed||needed>cluster_count)return FAT_FILE_CORRUPT;
    remaining=file_size;
    for(index=0;index<needed;++index){
        if(cluster<2u||(uint32_t)cluster>cluster_count+1u)return FAT_FILE_CORRUPT;
        for(s=0;s<cluster_physical_sectors&&remaining;++s){uint32_t amount;
            uint32_t lba=data_start+(uint32_t)(cluster-2u)*cluster_physical_sectors+s;
            if(!kblock_read(lba,1u,sector_buffer))return FAT_FILE_IO_FAILED;
            amount=remaining<512u?(uint32_t)remaining:512u;copy_bytes(out,sector_buffer,amount);out+=amount;remaining-=amount;
        }
        if(!read_fat_entry(cluster,&next))return FAT_FILE_IO_FAILED;
        if(index+1u<needed){if(next<2u||fat_is_eoc(next)||fat_is_bad(next))return FAT_FILE_CORRUPT;cluster=next;}
        else if(!fat_is_eoc(next))return FAT_FILE_CORRUPT;
    }
    if(remaining)return FAT_FILE_CORRUPT;
    *size=file_size;
    return FAT_FILE_FOUND;
}

static int path_component(const char **path,char name[11])
{
    uint8_t base=0,ext=0,i;const char *p=*path;int in_ext=0;
    while(*p=='\\'||*p=='/')++p;
    if(!*p){*path=p;return 0;}
    for(i=0;i<11u;++i)name[i]=' ';
    while(*p&&*p!='\\'&&*p!='/'){
        char c=*p++;if(c>='a'&&c<='z')c=(char)(c-'a'+'A');
        if(c=='.'){if(in_ext)return -1;in_ext=1;continue;}
        if(c<=' '||c=='*'||c=='?'||c==':'||c=='"'||c=='<'||c=='>'||c=='|')return -1;
        if(!in_ext){if(base>=8u)return -1;name[base++]=c;}
        else {if(ext>=3u)return -1;name[8u+ext++]=c;}
    }
    if(!base)return -1;
    while(*p=='\\'||*p=='/')++p;
    *path=p;
    return 1;
}

static int scan_any_sector(uint32_t lba,const char name[11],uint32_t *cluster,
                           uint32_t *size,uint8_t *attributes)
{
    uint8_t i;if(!kblock_read(lba,1u,sector_buffer))return -1;
    for(i=0;i<16u;++i){const uint8_t *e=sector_buffer+(uint32_t)i*32u;
        if(e[0]==0)return 0;
        if(e[0]==0xe5u||(e[11]&0x0fu)==0x0fu||(e[11]&0x08u))continue;
        if(same_name(e,name)){*cluster=ent_cluster(e);*size=le32(e+28);*attributes=e[11];return 1;}
    }
    return 2;
}

static enum fat_file_state find_in_directory(uint32_t directory,const char name[11],
                                              uint32_t *cluster,uint32_t *size,uint8_t *attributes)
{
    uint32_t i;uint32_t current=directory,next,s;int result;
    if(!directory&&fat_bits==32u)current=directory=fat->root_cluster;
    if(!directory){for(i=0;i<root_physical_sectors;++i){result=scan_any_sector(root_start+i,name,cluster,size,attributes);if(result<0)return FAT_FILE_IO_FAILED;if(result==0)return FAT_FILE_NOT_FOUND;if(result==1)return FAT_FILE_FOUND;}return FAT_FILE_NOT_FOUND;}
    for(i=0;i<256u;++i){if(current<2u||(uint32_t)current>cluster_count+1u)return FAT_FILE_CORRUPT;
        for(s=0;s<cluster_physical_sectors;++s){result=scan_any_sector(data_start+(uint32_t)(current-2u)*cluster_physical_sectors+s,name,cluster,size,attributes);if(result<0)return FAT_FILE_IO_FAILED;if(result==0)return FAT_FILE_NOT_FOUND;if(result==1)return FAT_FILE_FOUND;}
        if(!read_fat_entry(current,&next))return FAT_FILE_IO_FAILED;
        if(fat_is_eoc(next))return FAT_FILE_NOT_FOUND;
        if(next<2u||fat_is_bad(next))return FAT_FILE_CORRUPT;
        current=next;
    }
    return FAT_FILE_CORRUPT;
}

static char rp_raw[LFN_MAX+1u],mp_raw[LFN_MAX+1u];
static enum fat_file_state resolve_path(const char *path,uint32_t *cluster,
                                        uint32_t *size,uint8_t *attributes)
{
    char name[11];uint32_t directory=0,found=0;uint32_t found_size=0;uint8_t attr=0,depth=0;int part;
    enum fat_file_state state;if(!logical_sector_size||!path)return FAT_FILE_CORRUPT;
    /* Accept an optional drive prefix ("C:\...") and resolve it on the mounted
       volume: the FAT layer owns one volume and callers must be able to name it
       the TOS way without the kernel depending on the physical device. */
    if(((path[0]>='A'&&path[0]<='Z')||(path[0]>='a'&&path[0]<='z'))&&path[1]==':')path+=2;
    while((part=path_component_long(&path,name,rp_raw))>0){if(++depth>16u)return FAT_FILE_CORRUPT;
        state=component_short(directory,part,rp_raw,name);if(state!=FAT_FILE_FOUND)return state;
        state=find_in_directory(directory,name,&found,&found_size,&attr);if(state!=FAT_FILE_FOUND)return state;
        if(*path){if(!(attr&0x10u))return FAT_FILE_NOT_FOUND;directory=found;}
    }
    if(part<0)return FAT_FILE_CORRUPT;
    if(!depth){*cluster=0;*size=0;*attributes=0x10u;return FAT_FILE_FOUND;}
    *cluster=found;*size=found_size;*attributes=attr;return FAT_FILE_FOUND;
}

enum fat_file_state kfat_stat_path(const char *path,uint32_t *size,uint8_t *attributes)
{
    if(khost_is(path))return khost_stat(path,size,attributes);
    uint32_t cluster;if(!size||!attributes)return FAT_FILE_CORRUPT;return resolve_path(path,&cluster,size,attributes);}

static enum fat_file_state load_cluster_file(uint32_t cluster,uint32_t file_size,
                                              void *destination,uint32_t capacity,uint32_t *size)
{
    uint32_t next,s;uint32_t remaining,needed,index;uint8_t *out=(uint8_t *)destination;
    if(!size||capacity<file_size||(!destination&&file_size))return FAT_FILE_CORRUPT;
    if(!file_size){*size=0;return FAT_FILE_FOUND;}
    needed=(file_size+(uint32_t)cluster_physical_sectors*512u-1u)/((uint32_t)cluster_physical_sectors*512u);
    if(!needed||needed>cluster_count)return FAT_FILE_CORRUPT;
    remaining=file_size;
    for(index=0;index<needed;++index){if(cluster<2u||(uint32_t)cluster>cluster_count+1u)return FAT_FILE_CORRUPT;
        for(s=0;s<cluster_physical_sectors&&remaining;){uint32_t amount;uint32_t lba=data_start+(uint32_t)(cluster-2u)*cluster_physical_sectors+s;
            /* whole sectors: up to 8 in one transfer, straight to the caller */
            uint32_t run=(uint32_t)(cluster_physical_sectors-s);
            if(run>8u)run=8u;
            if((uint32_t)run*512u>remaining)run=(uint32_t)(remaining/512u);
            if(run){
                if(!kblock_read(lba,run,out))return FAT_FILE_IO_FAILED;
                out+=(uint32_t)run*512u;remaining-=(uint32_t)run*512u;s=(uint32_t)(s+run);continue;
            }
            if(!kblock_read(lba,1u,sector_buffer))return FAT_FILE_IO_FAILED;
            amount=remaining<512u?(uint32_t)remaining:512u;
            copy_bytes(out,sector_buffer,amount);out+=amount;remaining-=amount;++s;}
        if(!read_fat_entry(cluster,&next))return FAT_FILE_IO_FAILED;
        if(index+1u<needed){if(next<2u||fat_is_eoc(next)||fat_is_bad(next))return FAT_FILE_CORRUPT;cluster=next;}else if(!fat_is_eoc(next))return FAT_FILE_CORRUPT;
    }
    if(remaining)return FAT_FILE_CORRUPT;
    *size=file_size;
    return FAT_FILE_FOUND;
}

enum fat_file_state kfat_load_path(const char *path,void *destination,uint32_t capacity,uint32_t *size)
{
    if(khost_is(path))return khost_load(path,destination,capacity,size);
    uint32_t cluster;uint32_t file_size;uint8_t attr;enum fat_file_state state=resolve_path(path,&cluster,&file_size,&attr);if(state!=FAT_FILE_FOUND)return state;if(attr&0x10u)return FAT_FILE_CORRUPT;return load_cluster_file(cluster,file_size,destination,capacity,size);}

/* Diagnostics: [0]=FAT entries read, [1]=reads served from the cursor,
   [2]=chain steps walked, [3]=peak entries in one call. */
uint32_t kfat_counts[4];

/* Resolve once and remember where the data is, so a continuation read neither
   searches the directory nor walks the chain from the first cluster.  `filled`
   says whether the cached start cluster/size may be trusted for this path. */
struct fat_cursor_state {uint32_t cluster,start;uint32_t offset;uint32_t size;uint8_t valid;};

static enum fat_file_state read_at_cursor(const char *path,uint32_t offset,
                                          void *destination,uint32_t capacity,
                                          uint32_t *size,fat_cursor_t *cursor)
{
    uint32_t cluster=0,next,sector;
    uint32_t file_size=0,cluster_bytes,within,remaining,requested,walked=0;
    uint8_t attr=0,*out=(uint8_t *)destination;enum fat_file_state state;
    int used_cache=0;
    uint32_t entries_at_entry=kfat_counts[0];

    if(cursor&&cursor->valid&&offset>=cursor->offset&&cursor->offset<=cursor->size){
        /* Continuation inside a file we have already located. */
        cluster=cursor->cluster;file_size=cursor->size;used_cache=1;
    }else{
        state=resolve_path(path,&cluster,&file_size,&attr);
        if(state!=FAT_FILE_FOUND)return state;
        if(!size||(attr&0x10u)||offset>file_size)return FAT_FILE_CORRUPT;
        if(cursor){cursor->start_cluster=cluster;cursor->size=file_size;}
    }
    if(offset>file_size)return FAT_FILE_CORRUPT;
    requested=file_size-offset;
    if(requested>capacity)requested=capacity;
    if(!requested){*size=0;return FAT_FILE_FOUND;}
    if(!destination)return FAT_FILE_CORRUPT;
    cluster_bytes=(uint32_t)cluster_physical_sectors*512u;
    if(!cluster_bytes)return FAT_FILE_CORRUPT;

    /* How far into the chain must we step?  From the cursor position when we
       have one, from the file start otherwise. */
    {uint32_t from=used_cache?cursor->offset:0u;
     uint32_t skip_clusters=(offset/cluster_bytes)-(from/cluster_bytes);
     within=offset%cluster_bytes;
     while(skip_clusters--){
         if(cluster<2u||(uint32_t)cluster>cluster_count+1u)return FAT_FILE_CORRUPT;
         if(!read_fat_entry(cluster,&next))return FAT_FILE_IO_FAILED;
         ++kfat_counts[2];
         if(++walked>cluster_count)return FAT_FILE_CORRUPT;
         if(next<2u||fat_is_eoc(next)||fat_is_bad(next))return FAT_FILE_CORRUPT;
         cluster=next;
     }
    }
    if(used_cache)++kfat_counts[1];
    remaining=requested;
    while(remaining){uint32_t start=(uint32_t)(within&511u),amount;
        if(cluster<2u||(uint32_t)cluster>cluster_count+1u)return FAT_FILE_CORRUPT;
        sector=(uint32_t)(within/512u);
        if(sector>=cluster_physical_sectors)return FAT_FILE_CORRUPT;
        if(!kblock_read(data_start+(uint32_t)(cluster-2u)*cluster_physical_sectors+sector,
                        1u,sector_buffer))return FAT_FILE_IO_FAILED;
        amount=(uint32_t)(512u-start);
        if((uint32_t)amount>remaining)amount=(uint32_t)remaining;
        copy_bytes(out,sector_buffer+start,amount);
        out+=amount;remaining-=amount;within+=(uint32_t)amount;
        if(remaining&&within==cluster_bytes){
            if(!read_fat_entry(cluster,&next))return FAT_FILE_IO_FAILED;
            ++kfat_counts[2];
            if(next<2u||fat_is_eoc(next)||fat_is_bad(next))return FAT_FILE_CORRUPT;
            cluster=next;within=0;
            if(++walked>cluster_count)return FAT_FILE_CORRUPT;
        }
    }
    /* Remember where the NEXT byte lives, so the caller's next chunk continues
       here instead of walking the chain again.  cursor->cluster must be the
       cluster that CONTAINS cursor->offset: if the read ended exactly on a
       cluster boundary the next byte is in the following cluster, and stopping
       short of that step made the next call read the wrong cluster's data. */
    if(cursor){
        if(remaining==0&&within==cluster_bytes&&(offset+requested)<file_size){
            /* Only when the file actually continues: at end of file the next FAT
               entry is the end-of-chain marker, and following it reported the
               LAST chunk of every file as corrupt. */
            uint32_t follow;
            ++kfat_counts[2];
            if(!read_fat_entry(cluster,&follow))return FAT_FILE_IO_FAILED;
            if(follow<2u||fat_is_eoc(follow)||fat_is_bad(follow))return FAT_FILE_CORRUPT;
            cluster=follow;
        }
        cursor->offset=offset+requested;
        cursor->cluster=cluster;
        cursor->valid=1;
    }
    {uint32_t used=kfat_counts[0]-entries_at_entry;
     if(used>kfat_counts[3])kfat_counts[3]=used;}
    *size=requested;
    return FAT_FILE_FOUND;
}

enum fat_file_state kfat_read_cursor(const char *path,uint32_t offset,
                                     void *destination,uint32_t capacity,
                                     uint32_t *size,fat_cursor_t *cursor)
{
    if(khost_is(path))return khost_read(path,offset,destination,capacity,size);
    return read_at_cursor(path,offset,destination,capacity,size,cursor);}

enum fat_file_state kfat_read_path_at(const char *path,uint32_t offset,
                                      void *destination,uint32_t capacity,uint32_t *size)
{
    if(khost_is(path))return khost_read(path,offset,destination,capacity,size);
    /* No cursor: behaves exactly as before, and shares the implementation with
       the cursor path so the two cannot drift apart. */
    return read_at_cursor(path,offset,destination,capacity,size,0);
}

static void display_name(const uint8_t *entry,char name[13])
{uint8_t i,n=0;for(i=0;i<8u&&entry[i]!=' ';++i)name[n++]=(char)entry[i];if(entry[8]!=' '){name[n++]='.';for(i=8;i<11u&&entry[i]!=' ';++i)name[n++]=(char)entry[i];}name[n]='\0';}

static int list_sector(uint32_t lba,kfat_list_callback_t callback,void *context)
{uint8_t i;if(!kblock_read(lba,1u,sector_buffer))return -1;for(i=0;i<16u;++i){const uint8_t *e=sector_buffer+(uint32_t)i*32u;char name[13];if(e[0]==0)return 0;if(e[0]==0xe5u||(e[11]&0x0fu)==0x0fu||(e[11]&0x08u)||e[0]=='.')continue;display_name(e,name);if(!callback(name,le32(e+28),e[11],((uint32_t)le16(e+24)<<16)|le16(e+22),context))return 0;}return 1;}

enum fat_file_state kfat_list_path(const char *path,kfat_list_callback_t callback,void *context)
{
    if(khost_is(path))return khost_list(path,callback,context);
    uint32_t directory,next,s;uint32_t size,i;uint8_t attr;int result;enum fat_file_state state;
    if(!callback)return FAT_FILE_CORRUPT;
    state=resolve_path(path,&directory,&size,&attr);
    if(state!=FAT_FILE_FOUND)return state;
    if(!(attr&0x10u))return FAT_FILE_CORRUPT;
    if(!directory&&fat_bits==32u)directory=fat->root_cluster;
    if(!directory){for(i=0;i<root_physical_sectors;++i){result=list_sector(root_start+i,callback,context);if(result<0)return FAT_FILE_IO_FAILED;if(!result)return FAT_FILE_FOUND;}return FAT_FILE_FOUND;}
    for(i=0;i<256u;++i){if(directory<2u||(uint32_t)directory>cluster_count+1u)return FAT_FILE_CORRUPT;for(s=0;s<cluster_physical_sectors;++s){result=list_sector(data_start+(uint32_t)(directory-2u)*cluster_physical_sectors+s,callback,context);if(result<0)return FAT_FILE_IO_FAILED;if(!result)return FAT_FILE_FOUND;}if(!read_fat_entry(directory,&next))return FAT_FILE_IO_FAILED;if(fat_is_eoc(next))return FAT_FILE_FOUND;if(next<2u||fat_is_bad(next))return FAT_FILE_CORRUPT;directory=next;}
    return FAT_FILE_CORRUPT;
}

enum fat_state kfat_mount(uint32_t start,const char id[4])
{
    uint32_t total,data_sectors,clusters,root_sectors;
    uint32_t bytes_per_sector,reserved,root_entries,sectors_per_fat,root_cluster32=0,fsinfo32=0;int is32;
    uint8_t sectors_per_cluster,fats;
    partition_id[0]=partition_id[1]=partition_id[2]='?';partition_id[3]='\0';
    logical_sector_size=0;
    volume_health=FAT_HEALTH_UNKNOWN;
    if(start>0xf0000000UL||!id)return FAT_PARTITION_INVALID;   /* 0 = floppy albo nosnik bez tablicy */
    partition_id[0]=id[0];partition_id[1]=id[1];partition_id[2]=id[2];
    if(!kblock_read(start,1u,sector_buffer))return FAT_IO_FAILED;

    bytes_per_sector=le16(sector_buffer+11);sectors_per_cluster=sector_buffer[13];
    reserved=le16(sector_buffer+14);fats=sector_buffer[16];
    root_entries=le16(sector_buffer+17);sectors_per_fat=le16(sector_buffer+22);
    total=le16(sector_buffer+19);if(!total)total=le32(sector_buffer+32);
    /* FAT32: 16-bitowe pole FAT = 0, katalog glowny to lancuch klastrow */
    is32=sectors_per_fat==0u&&root_entries==0u;
    if(is32){sectors_per_fat=le32(sector_buffer+36);root_cluster32=le32(sector_buffer+44);
        fsinfo32=le16(sector_buffer+48);}
    if(bytes_per_sector<512u||bytes_per_sector>8192u||!power_of_two(bytes_per_sector)||
       !power_of_two(sectors_per_cluster)||!reserved||!fats||fats>2u||
       (!is32&&!root_entries)||!sectors_per_fat||!total)return FAT_BPB_INVALID;
    root_sectors=((uint32_t)root_entries*32u+bytes_per_sector-1u)/bytes_per_sector;
    if(total<reserved+(uint32_t)fats*sectors_per_fat+root_sectors)return FAT_BPB_INVALID;
    data_sectors=total-reserved-(uint32_t)fats*sectors_per_fat-root_sectors;
    clusters=data_sectors/sectors_per_cluster;
    if(clusters<2u||(!is32&&clusters>=65525u))return FAT_UNSUPPORTED;   /* low count: boot floppy */
    if(is32&&(root_cluster32<2u||root_cluster32>=clusters+2u))return FAT_BPB_INVALID;
    logical_sector_size=bytes_per_sector;volume_start=start;
    fat_start=volume_start+(uint32_t)reserved*(bytes_per_sector/512u);
    root_start=fat_start+(uint32_t)fats*sectors_per_fat*(bytes_per_sector/512u);
    root_physical_sectors=(uint32_t)(root_sectors*(bytes_per_sector/512u));
    data_start=root_start+root_physical_sectors;
    cluster_physical_sectors=(uint32_t)((uint32_t)sectors_per_cluster*(bytes_per_sector/512u));
    cluster_count=clusters;fat_sectors=(uint32_t)sectors_per_fat*(bytes_per_sector/512u);fat_copies=fats;write_failed=0;
    fat_bits=(uint8_t)(is32?32u:clusters<4085u?12u:16u);   /* Microsoft rule: < 4085 clusters = FAT12 */
    if((uint32_t)clusters+2u>(fat_bits==12u?(fat_sectors*1024u)/3u:fat_bits==16u?fat_sectors*256u:fat_sectors*128u)){logical_sector_size=0;return FAT_BPB_INVALID;}
    fat->root_cluster=is32?root_cluster32:0u;fat->alloc_hint=0u;fat->fsinfo_lba=0u;
    fat->fs_free=0xffffffffu;fat->fsinfo_stale=0u;
    if(is32&&fsinfo32&&fsinfo32<reserved){
        uint32_t lba=volume_start+(uint32_t)fsinfo32*(bytes_per_sector/512u);
        if(kblock_read(lba,1u,sector_buffer)&&le32(sector_buffer)==0x41615252u&&
           le32(sector_buffer+484)==0x61417272u){
            fat->fsinfo_lba=lba;fat->fs_free=le32(sector_buffer+488);
            {uint32_t h=le32(sector_buffer+492);if(h>=2u&&h<clusters+2u)fat->alloc_hint=h;}}
    }
    if(!kblock_read(fat_start,1u,sector_buffer)){logical_sector_size=0;return FAT_IO_FAILED;}
    {uint32_t flags=fat_bits==32u?le32(sector_buffer+4):le16(sector_buffer+2);
     if(!(flags&FAT_NOERR_BIT))volume_health=FAT_HEALTH_HARD_ERROR;else if(!(flags&FAT_CLEAN_BIT))volume_health=FAT_HEALTH_DIRTY;else volume_health=FAT_HEALTH_CLEAN;}
    fat->device=kblock_device();   /* remember the transport for this console */
    /* chain_seen jest potrzebna w sciezkach zapisu (check_chain) CZESTO PRZED
       pierwszym tx_write, wiec nie wolno czekac z alokacja do transakcji.
       Bufor jest tylko roboczy (CPU, bez DMA i przerwan) - idzie do TT. */
    if(!chain_seen){chain_seen=kmem_alloc(CHAIN_SEEN_BYTES,16u,KMEM_OWNER_KERNEL,KMEM_READ|KMEM_WRITE,1);
        if(!chain_seen){logical_sector_size=0;return -FAT_WRITE_LIMIT;}}
    return FAT_MOUNTED;
}

/* Bounded metadata undo journal. Data is written only to newly allocated
 * clusters, and the directory entry is published last. This is not an
 * on-disk crash journal: interrupted writes leave the FAT dirty. */
#define TX_SECTORS 128u
#define COPY_LIMIT (1024u*1024u)
static struct {uint32_t lba;uint8_t old[512];} *undo; /* 66 KB, only for writes */
static unsigned undo_count;
static uint8_t io_data[512];
static int valid_cluster(uint32_t c){return c>=2u&&c<cluster_count+2u;}
static int tx_write(uint32_t lba,const uint8_t *data)
{
    unsigned i;
    if(!undo){undo=kmem_alloc(TX_SECTORS*(uint32_t)sizeof(*undo),16u,KMEM_OWNER_KERNEL,KMEM_READ|KMEM_WRITE,0);if(!undo)return -FAT_WRITE_LIMIT;}
    if(!chain_seen){chain_seen=kmem_alloc(CHAIN_SEEN_BYTES,16u,KMEM_OWNER_KERNEL,KMEM_READ|KMEM_WRITE,1);
        if(!chain_seen)return -FAT_WRITE_LIMIT;}   /* 1 = najpierw TT (siatka) */
    for(i=0;i<undo_count;i++)if(undo[i].lba==lba)break;
    if(i==undo_count){if(i==TX_SECTORS)return -FAT_WRITE_LIMIT;
        if(!kblock_read(lba,1,undo[i].old))return -FAT_WRITE_IO;
        undo[i].lba=lba;undo_count++;}
    return kblock_write(lba,1,data)?0:-FAT_WRITE_IO;
}
static int set_fat(uint32_t c,uint32_t value)
{
    unsigned f;int r;uint32_t lba;
    fat_cache_lba=0xffffffffUL;
    for(f=0;f<fat_copies;f++){
        if(fat_bits==32u){uint8_t *q;
            lba=fat_start+f*fat_sectors+c/128u;
            if(!kblock_read(lba,1,sector_buffer))return -FAT_WRITE_IO;
            q=sector_buffer+(c%128u)*4u;put32(q,(le32(q)&0xf0000000u)|(value&0x0fffffffu));
        }else{
            lba=fat_start+f*fat_sectors+c/256u;
            if(!kblock_read(lba,1,sector_buffer))return -FAT_WRITE_IO;
            put16(sector_buffer+(c%256u)*2u,(uint16_t)value);
        }
        r=tx_write(lba,sector_buffer);if(r)return r;}
    return 0;
}
static int rollback(int error)
{
    while(undo_count){--undo_count;if(!kblock_write(undo[undo_count].lba,1,undo[undo_count].old))write_failed=1;}
    if(write_failed){volume_health=FAT_HEALTH_HARD_ERROR;return -FAT_WRITE_IO;}
    return error;
}
static int tx_begin(void)
{
    uint32_t flags;int r;
    if(!logical_sector_size||write_failed||volume_health!=FAT_HEALTH_CLEAN||fat_bits==12u)return -FAT_WRITE_READ_ONLY;
    undo_count=0;
    if(fat_bits==32u&&!fat->fsinfo_stale&&fat->fsinfo_lba){
        /* licznik wolnych klastrow w FSInfo przestaje byc prawdziwy: 0xFFFFFFFF = nieznany */
        if(kblock_read(fat->fsinfo_lba,1u,sector_buffer)&&le32(sector_buffer)==0x41615252u){
            put32(sector_buffer+488,0xffffffffu);(void)kblock_write(fat->fsinfo_lba,1u,sector_buffer);}
        fat->fsinfo_stale=1u;}
    if(!read_fat_entry(1,&flags))return -FAT_WRITE_IO;
    r=set_fat(1,flags&~FAT_CLEAN_BIT);return r?rollback(r):0;
}
static int tx_commit(void)
{
    uint32_t flags;int r;if(!read_fat_entry(1,&flags))return rollback(-FAT_WRITE_IO);
    r=set_fat(1,flags|FAT_CLEAN_BIT);if(r)return rollback(r);undo_count=0;return 0;
}

/* ---- Long file names (VFAT), 30.12.2026 ------------------------------------
   A long name lives in extra 32-byte entries (attribute 0x0F) right before the
   8.3 entry: sequence numbers N|0x40 ... 1, 13 UTF-16 characters each, and the
   checksum of the 8.3 name.  Windows, Linux and macOS write them; TOS and old
   ATOS programs keep seeing the 8.3 alias.
   - Paths may name a file by its long name or its alias (any component).
   - kfat_list_path_long() reports both names.
   - Creating, renaming and moving under a long name writes the long entries
     and an alias NAME~N.EXT; deleting and moving clear them, in the same
     transaction as the 8.3 entry.
   Characters: ASCII 1:1, the Latin letters of the Atari character set
   (0x80-0xA5) both ways, Polish letters to their base letter (read only),
   anything else '_'. */
#define LFN_SLOTS 20u
static const uint16_t atari_ucs[38]={
    0x00C7,0x00FC,0x00E9,0x00E2,0x00E4,0x00E0,0x00E5,0x00E7,0x00EA,0x00EB,0x00E8,0x00EF,0x00EE,0x00EC,0x00C4,0x00C5,
    0x00C9,0x00E6,0x00C6,0x00F4,0x00F6,0x00F2,0x00FB,0x00F9,0x00FF,0x00D6,0x00DC,0x00A2,0x00A3,0x00A5,0x00DF,0x0192,
    0x00E1,0x00ED,0x00F3,0x00FA,0x00F1,0x00D1};
static const uint16_t pl_ucs[18]={0x0105,0x0104,0x0107,0x0106,0x0119,0x0118,0x0142,0x0141,0x0144,0x0143,
                                  0x00D3,0x015B,0x015A,0x017A,0x0179,0x017C,0x017B,0};
static const char pl_base[18]="aAcCeElLnNOsSzZzZ";
static char ucs_atari(uint16_t u)
{
    unsigned i;
    if(u>=0x20u&&u<0x7fu)return (char)u;
    for(i=0;i<38u;i++)if(atari_ucs[i]==u)return (char)(0x80u+i);
    for(i=0;i<17u;i++)if(pl_ucs[i]==u)return pl_base[i];
    return '_';
}
static uint16_t atari_ucs_of(char c)
{
    uint8_t b=(uint8_t)c;
    if(b<0x80u)return b;
    if(b<0x80u+38u)return atari_ucs[b-0x80u];
    return '_';
}
static char fold(char c){return (c>='a'&&c<='z')?(char)(c-32):c;}
static uint8_t lfn_checksum(const uint8_t *name)
{uint8_t s=0;unsigned i;for(i=0;i<11u;i++)s=(uint8_t)(((s&1u)<<7)+(s>>1)+name[i]);return s;}
static int long_equal(const char *a,const char *b)
{while(*a&&*b){if(fold(*a)!=fold(*b))return 0;++a;++b;}return !*a&&!*b;}

/* accumulator of the long entries before an 8.3 entry */
typedef struct {
    char name[LFN_MAX+1u];
    uint8_t sum,next,valid,count;
    uint32_t lba[LFN_SLOTS];uint16_t off[LFN_SLOTS];
} lfn_acc_t;
static void lfn_reset(lfn_acc_t *a){a->valid=0;a->count=0;a->next=0;a->name[0]=0;}
/* feed one entry; returns 1 when e is an 8.3 entry that has a valid long name */
static int lfn_feed(lfn_acc_t *a,uint32_t lba,unsigned off,const uint8_t *e)
{
    static const uint8_t pos[13]={1,3,5,7,9,14,16,18,20,22,24,28,30};
    unsigned seq,k,base;
    if(e[0]==0xe5u){lfn_reset(a);return 0;}
    if(e[11]==0x0fu){
        seq=e[0]&0x1fu;
        if(e[0]&0x40u){lfn_reset(a);if(!seq||seq>LFN_SLOTS)return 0;a->valid=1;a->sum=e[13];a->next=(uint8_t)seq;
            for(k=0;k<=LFN_MAX;k++)a->name[k]=0;}
        if(!a->valid||seq!=a->next||e[13]!=a->sum||a->count>=LFN_SLOTS){lfn_reset(a);return 0;}
        base=(seq-1u)*13u;
        for(k=0;k<13u;k++){uint16_t u=(uint16_t)(e[pos[k]]|e[pos[k]+1u]<<8);
            if(u==0u||u==0xffffu)break;
            if(base+k<LFN_MAX)a->name[base+k]=ucs_atari(u);}
        a->lba[a->count]=lba;a->off[a->count]=(uint16_t)off;a->count++;
        a->next=(uint8_t)(seq-1u);
        return 0;
    }
    k=a->valid&&a->next==0u&&a->count&&lfn_checksum(e)==a->sum&&!(e[11]&0x08u);
    if(!k)a->count=0;
    a->valid=0;
    return (int)k;
}
/* walk every entry of a directory (0 = root); fn returns 0 to stop.
   Returns -1 I/O, 0 stopped, 1 end of directory. */
typedef int (*dir_visit_t)(uint32_t lba,unsigned off,const uint8_t *e,void *ctx);
static int dir_walk(uint32_t dir,dir_visit_t fn,void *ctx)
{
    uint32_t c=dir,base,n,s,next,walked=0;unsigned j;
    if(!dir&&fat_bits==32u)dir=c=fat->root_cluster;
    for(;;){
        if(dir){if(!valid_cluster(c)||++walked>cluster_count)return -1;
            base=data_start+(uint32_t)(c-2u)*cluster_physical_sectors;n=cluster_physical_sectors;}
        else{base=root_start;n=root_physical_sectors;}
        for(s=0;s<n;s++){
            if(!kblock_read(base+s,1,sector_buffer))return -1;
            for(j=0;j<512u;j+=32u){const uint8_t *e=sector_buffer+j;
                if(!e[0])return 1;
                if(!fn(base+s,j,e,ctx))return 0;}
        }
        if(!dir)return 1;
        if(!read_fat_entry(c,&next))return -1;
        if(fat_is_eoc(next))return 1;
        if(next<2u||fat_is_bad(next))return -1;
        c=next;
    }
}
/* long name search: by long name, or (want83) by the 8.3 name */
typedef struct {
    lfn_acc_t acc;
    const char *want;const char *want83;
    char found83[11];uint8_t found;
    uint32_t slot_lba[LFN_SLOTS];uint16_t slot_off[LFN_SLOTS];uint8_t slots;
} lfn_find_t;
static lfn_find_t lfn_f;
static int find_visit(uint32_t lba,unsigned off,const uint8_t *e,void *ctx)
{
    lfn_find_t *f=(lfn_find_t *)ctx;int has=lfn_feed(&f->acc,lba,off,e);unsigned i;
    if(e[0]==0xe5u||e[11]==0x0fu||(e[11]&0x08u))return 1;
    if(f->want&&!has){char dn[13];display_name(e,dn);if(long_equal(dn,f->want))has=2;}
    if((f->want&&has&&(has==2||long_equal(f->acc.name,f->want)))||(f->want83&&same_name(e,f->want83))){
        for(i=0;i<11u;i++)f->found83[i]=(char)e[i];
        f->found=1;f->slots=has==1?f->acc.count:0u;
        for(i=0;i<f->slots;i++){f->slot_lba[i]=f->acc.lba[i];f->slot_off[i]=f->acc.off[i];}
        return 0;
    }
    return 1;
}
/* 1 found (short name in name11), 0 not found, -1 I/O */
static int find_long(uint32_t dir,const char *raw,char name11[11])
{
    unsigned i;int r;
    lfn_reset(&lfn_f.acc);lfn_f.want=raw;lfn_f.want83=0;lfn_f.found=0;
    r=dir_walk(dir,find_visit,&lfn_f);
    if(r<0)return -1;
    if(!lfn_f.found)return 0;
    for(i=0;i<11u;i++)name11[i]=lfn_f.found83[i];
    return 1;
}
/* positions of the long entries that belong to an 8.3 entry */
static int find_slots(uint32_t dir,const char name11[11])
{
    int r;
    lfn_reset(&lfn_f.acc);lfn_f.want=0;lfn_f.want83=name11;lfn_f.found=0;lfn_f.slots=0;
    r=dir_walk(dir,find_visit,&lfn_f);
    return r<0?-1:(int)lfn_f.slots;
}

/* Next path component.  Returns 1 = a valid 8.3 name (name filled, upper
   case), 2 = a long name (raw only), 0 = end, -1 = invalid.  raw gets the
   component as written (<= 255). */
static int path_component_long(const char **path,char name[11],char raw[LFN_MAX+1u])
{
    const char *p=*path,*q;unsigned n=0;
    while(*p=='\\'||*p=='/')++p;
    if(!*p){*path=p;return 0;}
    for(q=p;*q&&*q!='\\'&&*q!='/';q++){
        char c=*q;
        if((uint8_t)c<' '||c=='*'||c=='?'||c==':'||c=='"'||c=='<'||c=='>'||c=='|')return -1;
        if(n>=LFN_MAX)return -1;
        raw[n++]=c;}
    raw[n]=0;
    while(n&&(raw[n-1u]==' '||raw[n-1u]=='.')){if(n==1u&&raw[0]=='.')break;raw[--n]=0;}   /* Windows drops them */
    if(!n)return -1;
    *path=q;while(**path=='\\'||**path=='/')++*path;
    {   const char *t=raw;
        if(path_component(&t,name)==1&&!*t)return 1;   /* the same text is a valid 8.3 name */
    }
    return 2;
}
/* Resolve one component in a directory to its 8.3 name. */
static enum fat_file_state component_short(uint32_t dir,int kind,const char *raw,char name[11])
{
    int r;
    if(kind==1)return FAT_FILE_FOUND;
    r=find_long(dir,raw,name);
    if(r<0)return FAT_FILE_IO_FAILED;
    return r?FAT_FILE_FOUND:FAT_FILE_NOT_FOUND;
}

/* pending long name for the next publish (set by mutation_parent) */
static char lfn_raw[LFN_MAX+1u];
static char lfn_alias[11];
static uint32_t lfn_parent;
static uint8_t lfn_pending,lfn_case,lfn_need;
static uint32_t lfn_slot_lba[LFN_SLOTS];static uint16_t lfn_slot_off[LFN_SLOTS];
static unsigned lfn_slot_n;

/* 8.3 alias for a long name: BASIS~N.EXT, unique in dir */
static int make_alias(uint32_t dir,const char *raw,char out[11])
{
    char basis[8],ext[3];unsigned nb=0,ne=0,i,k,num;const char *dot=0,*p;
    uint32_t c,sz;uint8_t at;enum fat_file_state st;
    for(p=raw;*p;p++)if(*p=='.')dot=p;
    if(dot==raw)dot=0;                                /* ".profile": no extension */
    for(p=raw;*p&&p!=dot;p++){
        char ch=fold(*p);
        if(ch==' '||ch=='.')continue;
        if((uint8_t)ch>=0x80u||ch=='+'||ch==','||ch==';'||ch=='='||ch=='['||ch==']')ch='_';
        if(nb<8u)basis[nb++]=ch;
    }
    if(dot)for(p=dot+1;*p&&ne<3u;p++){
        char ch=fold(*p);
        if(ch==' '||ch=='.')continue;
        if((uint8_t)ch>=0x80u||ch=='+'||ch==','||ch==';'||ch=='='||ch=='['||ch==']')ch='_';
        ext[ne++]=ch;
    }
    if(!nb)basis[nb++]='_';
    for(num=1;num<1000u;num++){
        char digits[4];unsigned nd=0,keep;unsigned v=num;
        while(v){digits[nd++]=(char)('0'+v%10u);v/=10u;}
        keep=nb;if(keep>7u-nd)keep=7u-nd;
        for(i=0;i<11u;i++)out[i]=' ';
        for(i=0;i<keep;i++)out[i]=basis[i];
        out[keep]='~';for(k=0;k<nd;k++)out[keep+1u+k]=digits[nd-1u-k];
        for(i=0;i<ne;i++)out[8u+i]=ext[i];
        st=find_in_directory(dir,out,&c,&sz,&at);
        if(st==FAT_FILE_NOT_FOUND)return 0;
        if(st!=FAT_FILE_FOUND)return -FAT_WRITE_IO;
    }
    return -FAT_WRITE_LIMIT;
}
/* run of 'count' free entries; the last one is the 8.3 slot */
static int entry_run(uint32_t dir,unsigned count,uint32_t *lba,uint32_t *off)
{
    uint32_t walked=0,base,c=dir,s,n,next;unsigned j,run=0;int ended=0;
    uint32_t rl[LFN_SLOTS+1u];uint16_t ro[LFN_SLOTS+1u];
    if(count>LFN_SLOTS+1u)return -FAT_WRITE_INVALID;
    if(!dir&&fat_bits==32u)dir=c=fat->root_cluster;
    for(;;){
        if(dir){if(!valid_cluster(c)||++walked>cluster_count)return -FAT_WRITE_INVALID;
            base=data_start+(uint32_t)(c-2u)*cluster_physical_sectors;n=cluster_physical_sectors;}
        else{base=root_start;n=root_physical_sectors;}
        for(s=0;s<n;s++){
            if(!kblock_read(base+s,1,sector_buffer))return -FAT_WRITE_IO;
            for(j=0;j<512u;j+=32u){const uint8_t *e=sector_buffer+j;
                if(!e[0])ended=1;
                if(ended||e[0]==0xe5u){
                    rl[run]=base+s;ro[run]=(uint16_t)j;
                    if(++run==count){
                        for(j=0;j+1u<count;j++){lfn_slot_lba[j]=rl[j];lfn_slot_off[j]=ro[j];}
                        lfn_slot_n=count-1u;*lba=rl[count-1u];*off=ro[count-1u];return 0;}
                }else run=0;
            }
        }
        if(!dir)break;
        if(!read_fat_entry(c,&next))return -FAT_WRITE_IO;
        if(fat_is_eoc(next))break;
        c=next;
    }
    return -FAT_WRITE_FULL;
}
/* write the pending long entries (inside a transaction) for 8.3 name */
static int lfn_write(const char name[11])
{
    static const uint8_t pos[13]={1,3,5,7,9,14,16,18,20,22,24,28,30};
    unsigned n=lfn_slot_n,i,k,len=0;uint8_t sum=lfn_checksum((const uint8_t *)name);int r;
    while(lfn_raw[len])len++;
    for(i=0;i<n;i++){
        unsigned seq=n-i;uint8_t *e;
        if(!kblock_read(lfn_slot_lba[i],1,sector_buffer))return -FAT_WRITE_IO;
        e=sector_buffer+lfn_slot_off[i];
        for(k=0;k<32u;k++)e[k]=0;
        e[0]=(uint8_t)(seq|(i==0u?0x40u:0u));e[11]=0x0f;e[13]=sum;
        for(k=0;k<13u;k++){unsigned at=(seq-1u)*13u+k;uint16_t u;
            if(at<len)u=atari_ucs_of(lfn_raw[at]);else if(at==len)u=0;else u=0xffffu;
            e[pos[k]]=(uint8_t)u;e[pos[k]+1u]=(uint8_t)(u>>8);}
        r=tx_write(lfn_slot_lba[i],sector_buffer);if(r)return r;
    }
    return 0;
}
/* clear the long entries of an 8.3 entry (inside a transaction) */
static int lfn_clear(uint32_t dir,const char name[11])
{
    int n=find_slots(dir,name),i,r;
    uint32_t l[LFN_SLOTS];uint16_t o[LFN_SLOTS];
    if(n<0)return -FAT_WRITE_IO;
    for(i=0;i<n;i++){l[i]=lfn_f.slot_lba[i];o[i]=lfn_f.slot_off[i];}
    for(i=0;i<n;i++){
        if(!kblock_read(l[i],1,sector_buffer))return -FAT_WRITE_IO;
        sector_buffer[o[i]]=0xe5;r=tx_write(l[i],sector_buffer);if(r)return r;}
    return 0;
}

/* Directory listing with long names: callback(short, long, size, attr, dt). */
typedef struct {kfat_list_long_callback_t cb;void *ctx;lfn_acc_t acc;int stop;} list_long_t;
static list_long_t list_l;
static int list_visit(uint32_t lba,unsigned off,const uint8_t *e,void *ctx)
{
    static char ln[LFN_MAX+1u];
    list_long_t *L=(list_long_t *)ctx;int has=lfn_feed(&L->acc,lba,off,e);char sn[13];unsigned i,k;
    if(e[0]==0xe5u||e[11]==0x0fu||(e[11]&0x08u)||e[0]=='.')return 1;
    display_name(e,sn);
    if(has){for(i=0;L->acc.name[i]&&i<LFN_MAX;i++)ln[i]=L->acc.name[i];
        ln[i]=0;}
    else{   /* Windows NT case bits: base / extension in lower case */
        for(i=0;sn[i];i++)ln[i]=sn[i];
        ln[i]=0;
        for(i=0,k=0;ln[i];i++){if(ln[i]=='.'){k=1;continue;}
            if(((!k&&(e[12]&0x08u))||(k&&(e[12]&0x10u)))&&ln[i]>='A'&&ln[i]<='Z')ln[i]=(char)(ln[i]+32);}
    }
    if(!L->cb(sn,ln,le32(e+28),e[11],((uint32_t)le16(e+24)<<16)|le16(e+22),L->ctx)){L->stop=1;return 0;}
    return 1;
}

/* Last component of a path to be created/changed: an existing long name maps
   to its 8.3 entry; a new long (or mixed-case) name gets an alias and is
   published with its long entries. */
static int mutation_last(uint32_t dir,int kind,char name[11])
{
    unsigned i,len=0,dot=0,k;int r,lower=0,upper=0,elower=0,eupper=0;
    lfn_pending=0;lfn_case=0;
    while(mp_raw[len])len++;
    if(kind==1){
        for(i=0;i<len;i++){char ch=mp_raw[i];
            if(ch=='.'){dot=1;continue;}
            if(ch>='a'&&ch<='z'){if(dot)elower=1;else lower=1;}
            else if(ch>='A'&&ch<='Z'){if(dot)eupper=1;else upper=1;}}
        if(!((lower&&upper)||(elower&&eupper))){lfn_case=(uint8_t)((lower?0x08u:0u)|(elower?0x10u:0u));return 0;}
        /* mixed case: keep it in a long name (alias = the 8.3 itself if free) */
    }
    r=find_long(dir,mp_raw,name);
    if(r<0)return -FAT_WRITE_IO;
    if(r>0)return 0;                                   /* existing file under this name */
    if(kind==1){uint32_t f,sz;uint8_t at;enum fat_file_state st=find_in_directory(dir,name,&f,&sz,&at);
        if(st==FAT_FILE_FOUND)return 0;                /* same 8.3 file, other case */
        if(st!=FAT_FILE_NOT_FOUND)return -FAT_WRITE_IO;}
    else{r=make_alias(dir,mp_raw,name);if(r)return r;}
    for(k=0;k<11u;k++)lfn_alias[k]=name[k];
    for(k=0;k<=len;k++)lfn_raw[k]=mp_raw[k];
    lfn_parent=dir;lfn_need=(uint8_t)((len+12u)/13u);lfn_pending=1;
    return 0;
}
static kfat_list_long_callback_t host_long_cb;static void *host_long_ctx;
static int host_long_adapt(const char *n,uint32_t sz,uint32_t at,uint32_t dt,void *ctx)
{(void)ctx;return host_long_cb(n,n,sz,at,dt,host_long_ctx);}
enum fat_file_state kfat_list_path_long(const char *path,kfat_list_long_callback_t callback,void *context)
{
    uint32_t directory,size;uint8_t attr;int r;enum fat_file_state state;
    if(!callback)return FAT_FILE_CORRUPT;
    (void)host_long_adapt;
    if(khost_is(path)){host_long_cb=callback;host_long_ctx=context;return khost_list(path,host_long_adapt,0);}
    state=resolve_path(path,&directory,&size,&attr);
    if(state!=FAT_FILE_FOUND)return state;
    if(!(attr&0x10u))return FAT_FILE_CORRUPT;
    lfn_reset(&list_l.acc);list_l.cb=callback;list_l.ctx=context;list_l.stop=0;
    r=dir_walk(directory,list_visit,&list_l);
    if(r<0)return FAT_FILE_IO_FAILED;
    return FAT_FILE_FOUND;
}

/* Naprawa znacznika czystosci woluminu - TYLKO na wyraźne zadanie uzytkownika.
   Minimalna i ostrozna: (1) obie kopie FAT musza byc bajt w bajt identyczne,
   (2) FAT[0] musi miec sensowny znacznik nosnika, (3) dopiero wtedy ustawiamy
   w FAT[1] bity "clean" (15) i "no error" (14) we wszystkich kopiach.
   To NIE jest fsck: identyczne kopie FAT nie dowodza spojnosci lancuchow po
   przerwanym zapisie, dlatego nie robimy tego automatycznie przy starcie.
   Zwraca 0 przy powodzeniu albo ujemny kod FAT_WRITE_*. */
int kfat_volume_repair(void)
{
    uint32_t media;uint32_t i;unsigned k,f;
    if(!logical_sector_size)return -FAT_WRITE_READ_ONLY;
    if(write_failed)return -FAT_WRITE_IO;
    if(fat_bits==12u)return -FAT_WRITE_READ_ONLY;
    if(fat_copies>1u){
        for(i=0;i<fat_sectors;i++){
            if(!kblock_read(fat_start+i,1u,sector_buffer))return -FAT_WRITE_IO;
            if(!kblock_read(fat_start+fat_sectors+i,1u,io_data))return -FAT_WRITE_IO;
            for(k=0;k<512u;k++)if(sector_buffer[k]!=io_data[k])return -FAT_WRITE_EXISTS;
        }
    }
    if(!kblock_read(fat_start,1u,sector_buffer))return -FAT_WRITE_IO;
    media=fat_bits==32u?le32(sector_buffer)&0x0fffff00u:le16(sector_buffer);
    if(fat_bits==32u?media!=0x0fffff00u:((media&0xff00u)!=0xff00u&&media!=0xfff8u))return -FAT_WRITE_INVALID;
    for(f=0;f<fat_copies;f++){
        uint32_t lba=fat_start+f*fat_sectors;      /* FAT[1] = pierwszy sektor kazdej kopii */
        if(!kblock_read(lba,1u,sector_buffer))return -FAT_WRITE_IO;
        if(fat_bits==32u)put32(sector_buffer+4,le32(sector_buffer+4)|0x08000000u|0x04000000u);
        else put16(sector_buffer+2,(uint16_t)(le16(sector_buffer+2)|0x8000u|0x4000u));
        if(!kblock_write(lba,1u,sector_buffer)){write_failed=1;volume_health=FAT_HEALTH_HARD_ERROR;return -FAT_WRITE_IO;}
    }
    volume_health=FAT_HEALTH_CLEAN;
    return 0;
}

/* ---- kfat_check: boot-time disk check (tools/fat_fsck.py in C) ---------- */
static uint8_t *ck_map;           /* 1 bit per cluster: referenced */
static uint8_t ck_buf[512];
#define CK_STACK 256u
static uint32_t ck_stack[CK_STACK];
static int ck_test_set(uint32_t c)
{
    uint8_t m=(uint8_t)(1u<<(c&7u));
    if(ck_map[c>>3]&m)return 0;
    ck_map[c>>3]|=m;return 1;
}
/* Write one FAT entry in every copy, without a transaction (the check runs
   before the volume is marked clean). */
static int ck_set_fat(uint32_t c,uint32_t value)
{
    unsigned f;uint32_t lba;
    for(f=0;f<fat_copies;f++){lba=fat_start+f*fat_sectors+c/256u;
        if(!kblock_read(lba,1,io_data))return 0;
        put16(io_data+(c%256u)*2u,value);
        if(!kblock_write(lba,1,io_data)){write_failed=1;return 0;}}
    fat_cache_lba=0xffffffffUL;
    return 1;
}
/* Follow a chain, mark its clusters.  Returns the cluster count, or -1 on an
   I/O error.  A chain that runs into a free/invalid/bad cluster is cut at its
   last good cluster when fixing. */
static int32_t ck_chain(uint32_t first,int fix,kfat_check_t *r)
{
    uint32_t c=first,next;int32_t n=0;
    if(!valid_cluster(c)){++r->bad;return 0;}
    for(;;){
        if(!ck_test_set(c)){++r->crossed;return n;}
        ++n;++r->used;
        if((uint32_t)n>cluster_count){++r->bad;return n;}
        if(!read_fat_entry(c,&next))return -1;
        if(fat_is_eoc(next))return n;
        if(!valid_cluster(next)||fat_is_bad(next)){
            ++r->bad;
            if(fix&&ck_set_fat(c,0xffffu))++r->cut;
            return n;
        }
        {uint32_t probe;if(!read_fat_entry(next,&probe))return -1;
         if(probe==0u){++r->bad;if(fix&&ck_set_fat(c,0xffffu))++r->cut;return n;}}
        c=next;
    }
}
/* One directory sector: account for its entries, push subdirectories. */
static int ck_dir_sector(uint32_t lba,unsigned *sp,int fix,kfat_check_t *r,int *end)
{
    unsigned k;uint32_t cbytes=(uint32_t)cluster_physical_sectors*512u;
    if(!kblock_read(lba,1u,ck_buf))return 0;
    for(k=0;k<512u;k+=32u){
        const uint8_t *e=ck_buf+k;uint8_t attr=e[11];uint32_t start;uint32_t size;int32_t n;
        if(e[0]==0u){*end=1;return 1;}
        if(e[0]==0xe5u||attr==0x0fu||(attr&0x08u)||e[0]=='.')continue;
        start=ent_cluster(e);size=le32(e+28);
        if(attr&0x10u){
            ++r->dirs;
            if(start<2u)continue;
            if(ck_map[start>>3]&(1u<<(start&7u))){++r->crossed;continue;}
            n=ck_chain(start,fix,r);if(n<0)return 0;
            if(*sp<CK_STACK)ck_stack[(*sp)++]=start;else r->complete=0;
        }else{
            ++r->files;
            if(start<2u){if(size)++r->size_mismatch;continue;}
            n=ck_chain(start,fix,r);if(n<0)return 0;
            if((uint32_t)n!=(size+cbytes-1u)/cbytes)++r->size_mismatch;
        }
    }
    return 1;
}
void (*kfat_check_progress)(unsigned percent,unsigned phase);
static unsigned ck_last_pct=0xffffu,ck_last_phase;
static uint32_t ck_alloc;            /* allocated clusters (FAT copy 0) */
static const kfat_check_t *ck_r;static int ck_fix;
uint32_t kfat_check_fixed;           /* repairs written so far (boot screen) */
/* Weights: FAT copies 0-15 %, the tree 15-85 % (clusters walked out of the
   allocated ones), lost clusters 85-99 %, marking clean 100 %. */
static void ck_progress(unsigned phase,uint32_t done,uint32_t total)
{
    static const uint8_t lo[5]={0,0,15,85,99},span[5]={0,15,70,14,1};
    unsigned pct;
    if(!kfat_check_progress)return;
    kfat_check_fixed=(ck_fix&&ck_r)?ck_r->freed+ck_r->cut+ck_r->fat_copy_fixed:0u;
    if(total==0u)total=1u;
    if(done>total)done=total;
    pct=lo[phase]+(unsigned)((uint32_t)span[phase]*done/total);   /* done <= 65538 */
    if(pct>100u)pct=100u;
    {static uint32_t last_fixed;
     if(pct==ck_last_pct&&phase==ck_last_phase&&kfat_check_fixed==last_fixed)return;
     last_fixed=kfat_check_fixed;}
    ck_last_pct=pct;ck_last_phase=phase;
    kfat_check_progress(pct,phase);
}
int kfat_check(int fix,kfat_check_t *r)
{
    uint32_t i,bytes;unsigned sp=0;int end=0;uint32_t c,v;
    ck_last_pct=0xffffu;ck_last_phase=0u;ck_alloc=0u;ck_r=r;ck_fix=fix;kfat_check_fixed=0u;
    if(!r)return -FAT_WRITE_INVALID;
    {uint8_t *p=(uint8_t *)r;for(i=0;i<sizeof *r;++i)p[i]=0;}
    if(!logical_sector_size||fat_bits!=16u)return -FAT_WRITE_READ_ONLY;
    bytes=(cluster_count+2u+7u)/8u;
    ck_map=(uint8_t *)kmem_alloc(bytes,16u,KMEM_OWNER_KERNEL,KMEM_READ|KMEM_WRITE,1);
    if(!ck_map)return -FAT_WRITE_LIMIT;
    for(i=0;i<bytes;++i)ck_map[i]=0;
    ck_map[0]|=3u;                                     /* clusters 0, 1 */
    r->complete=1;
    /* 1. FAT copies: copy 0 is written first by every change.  Copy 0 is
       read in full anyway, so it also gives the allocated cluster count the
       progress of step 2 is measured against. */
    ck_progress(1u,0u,1u);
    for(i=0;i<fat_sectors;i++){
        unsigned k;
        if(!kblock_read(fat_start+i,1u,ck_buf))goto io;
        for(k=0;k<512u;k+=2u){
            uint32_t cl=i*256u+k/2u;uint32_t e=le16(ck_buf+k);
            if(cl>=2u&&cl<cluster_count+2u&&e!=0u&&e<0xfff0u)++ck_alloc;
            else if(cl>=2u&&cl<cluster_count+2u&&e>=0xfff8u)++ck_alloc;
        }
        if(fat_copies>1u){
            if(!kblock_read(fat_start+fat_sectors+i,1u,io_data))goto io;
            for(k=0;k<512u;k++)if(ck_buf[k]!=io_data[k])break;
            if(k<512u){++r->fat_copy_fixed;
                if(fix&&!kblock_write(fat_start+fat_sectors+i,1u,ck_buf)){write_failed=1;goto io;}}
        }
        ck_progress(1u,i+1u,fat_sectors);
    }
    fat_cache_lba=0xffffffffUL;
    ck_progress(2u,0u,1u);
    /* 2. the tree: root directory, then a stack of subdirectories */
    for(i=0;i<root_physical_sectors&&!end;i++)
        if(!ck_dir_sector(root_start+i,&sp,fix,r,&end))goto io;
    ck_progress(2u,r->used,ck_alloc);
    while(sp){
        uint32_t dir=ck_stack[--sp];uint32_t guard=0;
        c=dir;
        for(;;){
            unsigned s;end=0;
            for(s=0;s<cluster_physical_sectors&&!end;++s)
                if(!ck_dir_sector(data_start+(uint32_t)(c-2u)*cluster_physical_sectors+s,&sp,fix,r,&end))goto io;
            if(end||!read_fat_entry(c,&v)||fat_is_eoc(v)||!valid_cluster(v)||++guard>cluster_count)break;
            c=v;
        }
        ck_progress(2u,r->used,ck_alloc);
    }
    ck_progress(3u,0u,1u);
    /* 3. lost clusters: allocated in the FAT, reachable from nowhere */
    for(c=2u;(uint32_t)c<cluster_count+2u;++c){
        if(!(c&255u))ck_progress(3u,c,cluster_count+2u);
        if(ck_map[c>>3]&(1u<<(c&7u)))continue;
        if(!read_fat_entry(c,&v))goto io;
        if(v==0u||fat_is_bad(v))continue;
        ++r->lost;
        if(fix&&r->complete&&!r->crossed){if(!ck_set_fat(c,0u))goto io;++r->freed;}
        if(c==0xffffu)break;
    }
    ck_progress(4u,1u,1u);
    kmem_free(ck_map,KMEM_OWNER_KERNEL);ck_map=0;
    if(fix&&r->complete&&!r->crossed&&volume_health!=FAT_HEALTH_CLEAN){
        if(kfat_volume_repair()==0)r->clean_after=1;
    }else if(volume_health==FAT_HEALTH_CLEAN)r->clean_after=1;
    return 0;
io: if(ck_map){kmem_free(ck_map,KMEM_OWNER_KERNEL);ck_map=0;}
    return -FAT_WRITE_IO;
}

static int mutation_last(uint32_t dir,int kind,char name[11]);
static int mutation_parent(const char *path,uint32_t *parent,char name[11])
{
    uint32_t c=0;uint32_t size;uint8_t attr,depth=0;int part;enum fat_file_state r;
    if(!path||!logical_sector_size)return -FAT_WRITE_INVALID;
    if(((path[0]>='A'&&path[0]<='Z')||(path[0]>='a'&&path[0]<='z'))&&path[1]==':')path+=2;
    while((part=path_component_long(&path,name,mp_raw))>0){if(++depth>16)return -FAT_WRITE_INVALID;
        if(!*path){*parent=c;return mutation_last(c,part,name);}
        r=component_short(c,part,mp_raw,name);
        if(r==FAT_FILE_IO_FAILED)return -FAT_WRITE_IO;
        if(r!=FAT_FILE_FOUND)return -FAT_WRITE_INVALID;
        r=find_in_directory(c,name,&c,&size,&attr);
        if(r!=FAT_FILE_FOUND||!(attr&16)||!valid_cluster(c))return -FAT_WRITE_INVALID;
        if(attr&1)return -FAT_WRITE_READ_ONLY;
    }
    return -FAT_WRITE_INVALID;
}
/* Locate existing name or first free entry; a full directory grows by one
   cluster (entry_slot() below). */
static int entry_slot_once(uint32_t dir,const char name[11],int existing,uint32_t *lba,uint32_t *off)
{
    uint32_t walked=0,base,free_lba=0;uint32_t c=dir,s,n,next,free_off=0;unsigned j;int ended=0;
    if(existing!=1&&lfn_pending&&dir==lfn_parent&&same_name((const uint8_t *)lfn_alias,name)){
        /* new long name: its entries and the alias need a run of free slots */
        uint32_t f;uint32_t sz;uint8_t at;enum fat_file_state st=find_in_directory(dir,name,&f,&sz,&at);
        if(st==FAT_FILE_FOUND)return existing==0?-FAT_WRITE_EXISTS:-FAT_WRITE_INVALID;
        if(st!=FAT_FILE_NOT_FOUND)return -FAT_WRITE_IO;
        return entry_run(dir,(unsigned)lfn_need+1u,lba,off);
    }
    if(!dir&&fat_bits==32u)dir=c=fat->root_cluster;
    do{
        if(dir){if(!valid_cluster(c)||++walked>cluster_count)return -FAT_WRITE_INVALID;base=data_start+(uint32_t)(c-2)*cluster_physical_sectors;n=cluster_physical_sectors;}
        else{base=root_start;n=root_physical_sectors;}
        for(s=0;s<n;s++){
            if(!kblock_read(base+s,1,sector_buffer))return -FAT_WRITE_IO;
            for(j=0;j<512;j+=32){uint8_t *e=sector_buffer+j;
                if(!e[0])ended=1;
                if(ended||e[0]==0xe5){if(!free_lba){free_lba=base+s;free_off=j;}if(ended)goto scanned;continue;}
                if((e[11]&15)==15)continue;
                if(same_name(e,name)){
                    /* existing=0 create only (error if present), 1 find only,
                       2 create-or-overwrite: reuse this very slot. */
                    if(existing==0)return -FAT_WRITE_EXISTS;
                    *lba=base+s;*off=j;return 0;
                }
            }
        }
        if(!dir)break;
        if(!read_fat_entry(c,&next))return -FAT_WRITE_IO;
        if(fat_is_eoc(next))break;
        c=next;
    }while(1);
scanned:
    if(existing==1)return -FAT_WRITE_INVALID;
    if(!free_lba)return -FAT_WRITE_FULL;
    *lba=free_lba;*off=free_off;return 0;
}
static int alloc_cluster(uint32_t *result,uint32_t *cursor);
/* A full directory (any but the fixed FAT12/16 root) gets one more, zeroed
   cluster at the end of its chain - in its own small transaction: an empty
   cluster in a directory is harmless if the following write fails. */
static int extend_dir(uint32_t dir)
{
    uint32_t c,next,nc,cursor=2,s,walked=0;unsigned i;int r;
    if(!dir&&fat_bits==32u)dir=fat->root_cluster;
    if(!dir)return -FAT_WRITE_FULL;
    c=dir;
    for(;;){if(!valid_cluster(c)||++walked>cluster_count)return -FAT_WRITE_INVALID;
        if(!read_fat_entry(c,&next))return -FAT_WRITE_IO;
        if(fat_is_eoc(next))break;
        c=next;}
    r=tx_begin();if(r)return r;
    r=alloc_cluster(&nc,&cursor);if(r)goto fail;
    for(i=0;i<512u;i++)io_data[i]=0;
    for(s=0;s<cluster_physical_sectors;s++)
        if(!kblock_write(data_start+(uint32_t)(nc-2u)*cluster_physical_sectors+s,1,io_data)){r=-FAT_WRITE_IO;goto fail;}
    r=set_fat(c,nc);if(r)goto fail;
    return tx_commit();
fail:return rollback(r);
}
static int entry_slot(uint32_t dir,const char name[11],int existing,uint32_t *lba,uint32_t *off)
{
    int r=entry_slot_once(dir,name,existing,lba,off),k;
    for(k=0;r==-FAT_WRITE_FULL&&k<2;k++){
        if(extend_dir(dir))return -FAT_WRITE_FULL;
        r=entry_slot_once(dir,name,existing,lba,off);
    }
    return r;
}
static int alloc_cluster(uint32_t *result,uint32_t *cursor)
{
    /* Szukanie od podpowiedzi (ostatnio przydzielony + 1) z zawinieciem:
       na FAT32 z milionem klastrow przeglad od 2 przy kazdym zapisie trwalby
       minuty. */
    uint32_t c,n,v,end=cluster_count+2u;int r;
    c=*cursor;if(c<2u||c>=end)c=2u;
    if(c==2u&&fat->alloc_hint>2u&&fat->alloc_hint<end)c=fat->alloc_hint;
    for(n=0;n<cluster_count;n++,c++){
        if(c>=end)c=2u;
        if(!read_fat_entry(c,&v))return -FAT_WRITE_IO;
        if(!v){r=set_fat(c,fat_eoc());if(r)return r;*result=c;*cursor=c+1u;fat->alloc_hint=c+1u;return 0;}}
    return -FAT_WRITE_FULL;
}
static int check_chain(uint32_t c,uint32_t expected,int exact)
{
    uint32_t count=0;uint32_t next;unsigned i;
    if(!chain_seen)return -FAT_WRITE_IO;   /* brak alokacji = brak zapisu */
    for(i=0;i<CHAIN_SEEN_BYTES;i++)chain_seen[i]=0;
    if(!c)return expected?-FAT_WRITE_INVALID:0;
    for(;;){if(!valid_cluster(c))return -FAT_WRITE_INVALID;
        /* mapa obejmuje 65536 klastrow; dalej petle wykrywa licznik */
        if(c<CHAIN_SEEN_BYTES*8u){if(chain_seen[c>>3]&(1u<<(c&7)))return -FAT_WRITE_INVALID;
            chain_seen[c>>3]|=1u<<(c&7);}
        if(++count>cluster_count)return -FAT_WRITE_INVALID;
        if(!read_fat_entry(c,&next))return -FAT_WRITE_IO;
        if(fat_is_eoc(next))break;
        c=next;
    }
    return exact&&count!=expected?-FAT_WRITE_INVALID:0;
}
static int publish_entry(uint32_t lba,uint32_t off,const char name[11],uint32_t c,uint32_t size,int dir)
{
    unsigned i;uint8_t *e;uint8_t nt=lfn_case;
    if(lfn_pending&&same_name((const uint8_t *)lfn_alias,name)){int r=lfn_write(name);if(r)return r;lfn_pending=0;nt=0;}
    lfn_case=0;
    if(!kblock_read(lba,1,sector_buffer))return -FAT_WRITE_IO;
    e=sector_buffer+off;for(i=0;i<32;i++)e[i]=0;for(i=0;i<11;i++)e[i]=name[i];
    e[11]=dir?16:32;e[12]=nt;set_ent_cluster(e,c);put32(e+28,size);put16(e+24,33); /* 1980-01-01 until RTC API exists */
    return tx_write(lba,sector_buffer);
}
int kfat_copy_path(const char *source,const char *target)
{
    if(khost_is(source)||khost_is(target))return khost_copy(source,target);
    uint32_t src,parent,off,c=0,first=0,previous=0,cursor=2,s,next;
    uint32_t size,lba,remaining,bytes;uint8_t attr;char name[11];int r;
    if(resolve_path(source,&src,&size,&attr)!=FAT_FILE_FOUND||(attr&16))return -FAT_WRITE_INVALID;
    if(size>COPY_LIMIT)return -FAT_WRITE_LIMIT;
    bytes=(uint32_t)cluster_physical_sectors*512u;
    r=check_chain(src,(size+bytes-1)/bytes,1);if(r)return r;
    r=mutation_parent(target,&parent,name);if(r)return r;
    /* Create only: an existing target reports -FAT_WRITE_EXISTS, matching the
       header contract and the Commander's CMD_ERR_EXISTS path. */
    r=entry_slot(parent,name,0,&lba,&off);if(r)return r;
    r=tx_begin();if(r)return r;remaining=size;
    while(remaining){r=alloc_cluster(&c,&cursor);if(r)goto fail;
        if(previous){r=set_fat(previous,c);if(r)goto fail;}else first=c;
        for(s=0;s<cluster_physical_sectors;s++){
            uint32_t amount=remaining<512?remaining:512;unsigned i;
            if(amount&&!kblock_read(data_start+(uint32_t)(src-2)*cluster_physical_sectors+s,1,io_data)){r=-FAT_WRITE_IO;goto fail;}
            for(i=amount;i<512;i++)io_data[i]=0;
            if(!kblock_write(data_start+(uint32_t)(c-2)*cluster_physical_sectors+s,1,io_data)){r=-FAT_WRITE_IO;goto fail;}
            remaining-=amount;
        }
        previous=c;if(remaining){if(!read_fat_entry(src,&next)){r=-FAT_WRITE_IO;goto fail;}src=next;}
    }
    r=publish_entry(lba,off,name,first,size,0);if(r)goto fail;return tx_commit();
fail:return rollback(r);
}
/* The previous in-place replace (old chain freed first, its clusters reused).
   Kept only for a disk too full to hold the old and the new copy at once. */
static int kfat_save_inplace(const char *path,const void *source,uint32_t size)
{
    char name[11];uint32_t lba;uint32_t parent,off,c=0,first=0,previous=0,cursor=2,s,old=0,next;uint32_t remaining;const uint8_t *in=(const uint8_t *)source;uint8_t attr;int r;
    if(!source&&size)return -FAT_WRITE_INVALID;
    r=mutation_parent(path,&parent,name);if(r)return r;
    r=entry_slot(parent,name,1,&lba,&off);
    if(r==0){
        if(!kblock_read(lba,1,sector_buffer))return -FAT_WRITE_IO;
        old=ent_cluster(sector_buffer+off);attr=sector_buffer[off+11];
        if(attr&(1|4|8))return -FAT_WRITE_READ_ONLY;
        if(attr&16)return -FAT_WRITE_READ_ONLY;
        r=check_chain(old,0,0);if(r)return r;
    }else if(r==-FAT_WRITE_INVALID){
        r=entry_slot(parent,name,0,&lba,&off);if(r)return r;
    }else return r;
    r=tx_begin();if(r)return r;
    while(old){if(!read_fat_entry(old,&next)){r=-FAT_WRITE_IO;goto fail;}r=set_fat(old,0);if(r)goto fail;if(fat_is_eoc(next))break;old=next;}
    remaining=size;
    while(remaining){
        r=alloc_cluster(&c,&cursor);if(r)goto fail;
        if(previous){r=set_fat(previous,c);if(r)goto fail;}else first=c;
        /* Whole sectors straight from the caller's buffer, up to 8 per
           transfer; only the last partial sector goes through io_data.  The
           byte loop with a compare per byte made writing a 1.5 MB file
           (UNPACK.APP) take tens of seconds. */
        for(s=0;s<cluster_physical_sectors;){
            uint32_t lba_s=data_start+(uint32_t)(c-2u)*cluster_physical_sectors+s;
            unsigned k=(unsigned)(cluster_physical_sectors-s);
            if(k>8u)k=8u;
            if(remaining>=(uint32_t)k*512u){
                if(!kblock_write(lba_s,(uint32_t)k,in)){r=-FAT_WRITE_IO;goto fail;}
                in+=(uint32_t)k*512u;remaining-=(uint32_t)k*512u;s=(uint32_t)(s+k);
            }else{
                uint32_t amount=remaining<512u?remaining:512u;unsigned i;
                copy_bytes(io_data,in,(uint32_t)amount);
                for(i=amount;i<512u;i++)io_data[i]=0;
                if(!kblock_write(lba_s,1,io_data)){r=-FAT_WRITE_IO;goto fail;}
                in+=amount;remaining-=amount;++s;
            }
        }
        previous=c;
    }
    r=publish_entry(lba,off,name,first,size,0);if(r)goto fail;return tx_commit();
fail:return rollback(r);
}
int kfat_save_path(const char *path,const void *source,uint32_t size)
{
    if(khost_is(path))return khost_save(path,source,size);
    char name[11];uint32_t lba;uint32_t parent,off,c=0,first=0,previous=0,cursor=2,s,old=0,next;uint32_t remaining;const uint8_t *in=(const uint8_t *)source;uint8_t attr;int r,had_old=0;
    if(!source&&size)return -FAT_WRITE_INVALID;
    r=mutation_parent(path,&parent,name);if(r)return r;
    r=entry_slot(parent,name,1,&lba,&off);
    if(r==0){
        if(!kblock_read(lba,1,sector_buffer))return -FAT_WRITE_IO;
        old=ent_cluster(sector_buffer+off);attr=sector_buffer[off+11];
        if(attr&(1|4|8))return -FAT_WRITE_READ_ONLY;
        if(attr&16)return -FAT_WRITE_READ_ONLY;
        r=check_chain(old,0,0);if(r)return r;
        had_old=old!=0;
    }else if(r==-FAT_WRITE_INVALID){
        r=entry_slot(parent,name,0,&lba,&off);if(r)return r;
    }else return r;
    /* Crash-safe replace ("write a new copy, then switch"): the new data goes
       ONLY to clusters that are free now - the old chain stays allocated, so
       the allocator cannot hand its clusters back - and the directory entry
       is switched to the new chain in one sector write before the old chain
       is released.  A reset at any point leaves either the complete old file
       or the complete new one (at worst lost clusters and a dirty FAT flag).
       Freeing the old chain first, as before, let the new data overwrite the
       old file in place: a reset in the middle of a save destroyed both. */
    r=tx_begin();if(r)return r;
    remaining=size;
    while(remaining){
        r=alloc_cluster(&c,&cursor);if(r)goto fail;
        if(previous){r=set_fat(previous,c);if(r)goto fail;}else first=c;
        /* Whole sectors straight from the caller's buffer, up to 8 per
           transfer; only the last partial sector goes through io_data.  The
           byte loop with a compare per byte made writing a 1.5 MB file
           (UNPACK.APP) take tens of seconds. */
        for(s=0;s<cluster_physical_sectors;){
            uint32_t lba_s=data_start+(uint32_t)(c-2u)*cluster_physical_sectors+s;
            unsigned k=(unsigned)(cluster_physical_sectors-s);
            if(k>8u)k=8u;
            if(remaining>=(uint32_t)k*512u){
                if(!kblock_write(lba_s,(uint32_t)k,in)){r=-FAT_WRITE_IO;goto fail;}
                in+=(uint32_t)k*512u;remaining-=(uint32_t)k*512u;s=(uint32_t)(s+k);
            }else{
                uint32_t amount=remaining<512u?remaining:512u;unsigned i;
                copy_bytes(io_data,in,(uint32_t)amount);
                for(i=amount;i<512u;i++)io_data[i]=0;
                if(!kblock_write(lba_s,1,io_data)){r=-FAT_WRITE_IO;goto fail;}
                in+=amount;remaining-=amount;++s;
            }
        }
        previous=c;
    }
    r=publish_entry(lba,off,name,first,size,0);if(r)goto fail;
    while(old){if(!read_fat_entry(old,&next)){r=-FAT_WRITE_IO;goto fail;}r=set_fat(old,0);if(r)goto fail;if(fat_is_eoc(next))break;old=next;}
    return tx_commit();
fail:
    r=rollback(r);
    /* Too full for two copies at once: fall back to the in-place replace. */
    if(r==-FAT_WRITE_FULL&&had_old)r=kfat_save_inplace(path,source,size);
    return r;
}
enum fat_file_state kfat_write_path_at(const char *path,uint32_t offset,
                                       const void *source,uint32_t count,uint32_t *size)
{
    if(khost_is(path))return khost_write_at(path,offset,source,count,size);
    uint32_t cluster,next,sector;
    uint32_t file_size,cluster_bytes,skip,within,remaining,walked=0;
    uint8_t attr;const uint8_t *in=(const uint8_t *)source;
    enum fat_file_state state=resolve_path(path,&cluster,&file_size,&attr);
    if(state!=FAT_FILE_FOUND)return state;
    if(!size||!source||(attr&0x10u))return FAT_FILE_CORRUPT;
    if(offset>=file_size){*size=0;return FAT_FILE_FOUND;}
    if(count>file_size-offset)count=file_size-offset;
    *size=count;
    if(!count)return FAT_FILE_FOUND;
    cluster_bytes=(uint32_t)cluster_physical_sectors*512u;
    if(!cluster_bytes)return FAT_FILE_CORRUPT;
    skip=offset/cluster_bytes;within=offset%cluster_bytes;
    while(skip--){
        if(cluster<2u||(uint32_t)cluster>cluster_count+1u)return FAT_FILE_CORRUPT;
        if(!read_fat_entry(cluster,&next))return FAT_FILE_IO_FAILED;
        if(next<2u||fat_is_eoc(next)||fat_is_bad(next))return FAT_FILE_CORRUPT;
        cluster=next;
        if(++walked>cluster_count)return FAT_FILE_CORRUPT;
    }
    {int r=tx_begin();
     if(r)return FAT_FILE_IO_FAILED;
     remaining=count;
     while(remaining){
         uint32_t start=(uint32_t)(within&511u);uint32_t amount,i;
         if(cluster<2u||(uint32_t)cluster>cluster_count+1u){rollback(-FAT_WRITE_IO);return FAT_FILE_CORRUPT;}
         sector=(uint32_t)(within/512u);
         if(sector>=cluster_physical_sectors){rollback(-FAT_WRITE_IO);return FAT_FILE_CORRUPT;}
         if(!kblock_read(data_start+(uint32_t)(cluster-2u)*cluster_physical_sectors+sector,1u,sector_buffer)){
             rollback(-FAT_WRITE_IO);return FAT_FILE_IO_FAILED;}
         amount=512u-start;
         if(amount>remaining)amount=remaining;
         for(i=0;i<amount;i++)sector_buffer[start+i]=in[i];
         {int w=tx_write(data_start+(uint32_t)(cluster-2u)*cluster_physical_sectors+sector,sector_buffer);
          if(w){rollback(w);return FAT_FILE_IO_FAILED;}}
         in+=amount;remaining-=amount;within+=amount;
         if(within>=cluster_bytes){
             within=0;
             if(!read_fat_entry(cluster,&next)){rollback(-FAT_WRITE_IO);return FAT_FILE_IO_FAILED;}
             if(next<2u||fat_is_eoc(next)){rollback(-FAT_WRITE_IO);return FAT_FILE_CORRUPT;}
             cluster=next;
         }
     }
     if(tx_commit())return FAT_FILE_IO_FAILED;}
    return FAT_FILE_FOUND;
}
/* Physical layout of a file as runs of consecutive sectors: ext[i][0] = first
   LBA, ext[i][1] = sector count, in file order.  For a container file that is
   then read and written in place by sector (the TOS world's C: disk image), so
   every request does not resolve the path and walk the FAT chain again.  Only
   the data sectors are touched later: file size and chain never change. */
enum fat_file_state kfat_extents_path(const char *path,uint32_t (*ext)[2],uint32_t max,
                                      uint32_t *count,uint32_t *size)
{
    uint32_t cluster,next;uint32_t file_size,n=0,walked=0,need,have=0;uint8_t attr;
    if(khost_is(path))return FAT_FILE_NOT_FOUND;   /* Z: has no sectors */
    enum fat_file_state state=resolve_path(path,&cluster,&file_size,&attr);
    if(state!=FAT_FILE_FOUND)return state;
    if(!ext||!count||!max||(attr&0x10u)||!cluster_physical_sectors)return FAT_FILE_CORRUPT;
    need=(file_size+511u)/512u;
    while(have<need){
        uint32_t lba;
        if(cluster<2u||(uint32_t)cluster>cluster_count+1u)return FAT_FILE_CORRUPT;
        lba=data_start+(uint32_t)(cluster-2u)*cluster_physical_sectors;
        if(n&&ext[n-1][0]+ext[n-1][1]==lba)ext[n-1][1]+=cluster_physical_sectors;
        else{if(n>=max)return FAT_FILE_CORRUPT;ext[n][0]=lba;ext[n][1]=cluster_physical_sectors;++n;}
        have+=cluster_physical_sectors;
        if(have>=need)break;
        if(!read_fat_entry(cluster,&next))return FAT_FILE_IO_FAILED;
        if(next<2u||fat_is_eoc(next)||fat_is_bad(next))return FAT_FILE_CORRUPT;
        cluster=next;
        if(++walked>cluster_count)return FAT_FILE_CORRUPT;
    }
    *count=n;if(size)*size=file_size;
    return FAT_FILE_FOUND;
}
int kfat_create_path(const char *path)
{
    if(khost_is(path))return khost_create(path);
    char name[11];uint32_t parent,off;uint32_t lba;int r;
    r=mutation_parent(path,&parent,name);
    if(r)return r;
    r=entry_slot(parent,name,0,&lba,&off);
    if(r)return r;
    r=tx_begin();
    if(r)return r;
    r=publish_entry(lba,off,name,0,0,0);   /* empty file: no cluster, size 0 */
    if(r)goto fail;
    return tx_commit();
fail:return rollback(r);
}
int kfat_mkdir_path(const char *path)
{
    if(khost_is(path))return khost_mkdir(path);
    char name[11];uint32_t parent,off,c,cursor=2,s;uint32_t lba;unsigned i;int r;
    r=mutation_parent(path,&parent,name);if(r)return r;
    r=entry_slot(parent,name,0,&lba,&off);if(r)return r;
    r=tx_begin();if(r)return r;r=alloc_cluster(&c,&cursor);if(r)goto fail;
    for(s=0;s<cluster_physical_sectors;s++){
        for(i=0;i<512;i++)io_data[i]=0;
        if(!s){for(i=0;i<11;i++)io_data[i]=io_data[32+i]=' ';
            io_data[0]=io_data[32]=io_data[33]='.';io_data[11]=io_data[43]=16;
            set_ent_cluster(io_data,c);set_ent_cluster(io_data+32,parent);}
        if(!kblock_write(data_start+(uint32_t)(c-2)*cluster_physical_sectors+s,1,io_data)){r=-FAT_WRITE_IO;goto fail;}}
    r=publish_entry(lba,off,name,c,0,1);if(r)goto fail;return tx_commit();
fail:return rollback(r);
}
int kfat_delete_path(const char *path)
{
    if(khost_is(path))return khost_delete(path);
    char name[11];uint32_t parent,off,c,next,s,current;uint32_t lba;uint8_t attr;unsigned j;int r;
    r=mutation_parent(path,&parent,name);if(r)return r;
    r=entry_slot(parent,name,1,&lba,&off);if(r)return r;
    if(!kblock_read(lba,1,sector_buffer))return -FAT_WRITE_IO;
    attr=sector_buffer[off+11];c=ent_cluster(sector_buffer+off);
    if(attr&(1|4|8))return -FAT_WRITE_READ_ONLY;
    if((attr&16)&&!valid_cluster(c))return -FAT_WRITE_INVALID;
    r=check_chain(c,0,0);if(r)return r;
    if(attr&16){current=c;do{for(s=0;s<cluster_physical_sectors;s++){
        if(!kblock_read(data_start+(uint32_t)(current-2)*cluster_physical_sectors+s,1,sector_buffer))return -FAT_WRITE_IO;
        for(j=0;j<512;j+=32){if(!sector_buffer[j])goto empty;
            if(sector_buffer[j]!=0xe5&&sector_buffer[j]!='.')return -FAT_WRITE_NOT_EMPTY;}}
        if(!read_fat_entry(current,&next))return -FAT_WRITE_IO;
        current=next;
    }while(!fat_is_eoc(current));}
empty:
    r=tx_begin();if(r)return r;
    r=lfn_clear(parent,name);if(r)goto fail;
    if(!kblock_read(lba,1,sector_buffer)){r=-FAT_WRITE_IO;goto fail;}
    sector_buffer[off]=0xe5;r=tx_write(lba,sector_buffer);if(r)goto fail;
    while(c){if(!read_fat_entry(c,&next)){r=-FAT_WRITE_IO;goto fail;}r=set_fat(c,0);if(r)goto fail;if(fat_is_eoc(next))break;
        c=next;}
    return tx_commit();
fail:return rollback(r);
}

/* Return 1 for TRASH itself, 2 for its descendants, 0 for other paths. */
static int trash_scope(const char *path)
{char name[11];if(path_component(&path,name)!=1)return 0;
 return same_name((const uint8_t *)name,"TRASH      ")?(*path?2:1):0;}
int kfat_move_path(const char *source,const char *target)
{
    if(khost_is(source)||khost_is(target))return khost_move(source,target);
    char sn[11],tn[11];uint32_t sp,tp,so,to,c,up;uint32_t sl,tl,dl;uint8_t saved[32],attr;unsigned i,depth;int r;
    if(trash_scope(source)==1||trash_scope(target)==1)return -FAT_WRITE_READ_ONLY;
    r=mutation_parent(source,&sp,sn);if(r)return r;
    r=mutation_parent(target,&tp,tn);if(r)return r;
    r=entry_slot(sp,sn,1,&sl,&so);if(r)return r;
    if(!kblock_read(sl,1,sector_buffer))return -FAT_WRITE_IO;
    for(i=0;i<32;i++)saved[i]=sector_buffer[so+i];
    attr=saved[11];c=ent_cluster(saved);
    if(attr&(1|4|8))return -FAT_WRITE_READ_ONLY;
    if(attr&16){
        if(!valid_cluster(c))return -FAT_WRITE_INVALID;
        /* Follow destination ancestry before changing anything: no cycles. */
        up=tp;for(depth=0;up;depth++){
            if(depth>=16||!valid_cluster(up)||up==c)return -FAT_WRITE_INVALID;
            if(!kblock_read(data_start+(uint32_t)(up-2)*cluster_physical_sectors,1,sector_buffer))return -FAT_WRITE_IO;
            if(!same_name(sector_buffer,".          ")||!same_name(sector_buffer+32,"..         ")||
               !(sector_buffer[11]&16)||!(sector_buffer[43]&16)||ent_cluster(sector_buffer)!=up)return -FAT_WRITE_INVALID;
            up=ent_cluster(sector_buffer+32);
        }
        dl=data_start+(uint32_t)(c-2)*cluster_physical_sectors;
        if(!kblock_read(dl,1,sector_buffer))return -FAT_WRITE_IO;
        if(!same_name(sector_buffer,".          ")||!same_name(sector_buffer+32,"..         ")||
           !(sector_buffer[11]&16)||!(sector_buffer[43]&16)||ent_cluster(sector_buffer)!=c||ent_cluster(sector_buffer+32)!=sp)return -FAT_WRITE_INVALID;
    }else dl=0;
    r=entry_slot(tp,tn,0,&tl,&to);if(r)return r;
    r=tx_begin();if(r)return r;
    if(dl&&sp!=tp){if(!kblock_read(dl,1,sector_buffer)){r=-FAT_WRITE_IO;goto failed;}
        set_ent_cluster(sector_buffer+32,tp);r=tx_write(dl,sector_buffer);if(r)goto failed;}
    r=lfn_clear(sp,sn);if(r)goto failed;                 /* the source's long name goes */
    if(lfn_pending&&same_name((const uint8_t *)lfn_alias,tn)){r=lfn_write(tn);if(r)goto failed;lfn_pending=0;saved[12]=0;}
    else saved[12]=lfn_case;
    lfn_case=0;
    if(!kblock_read(tl,1,sector_buffer)){r=-FAT_WRITE_IO;goto failed;}
    for(i=0;i<32;i++)sector_buffer[to+i]=saved[i];
    for(i=0;i<11;i++)sector_buffer[to+i]=(uint8_t)tn[i];
    r=tx_write(tl,sector_buffer);if(r)goto failed;
    if(!kblock_read(sl,1,sector_buffer)){r=-FAT_WRITE_IO;goto failed;}
    sector_buffer[so]=0xe5;r=tx_write(sl,sector_buffer);if(r)goto failed;
    return tx_commit();
failed:return rollback(r);
}
int kfat_trash_path(const char *source)
{
    if(khost_is(source))return khost_trash(source);
    char name[11],display[13],bucket[17],target[32];
    uint32_t parent,c;uint32_t size,id;uint8_t attr;unsigned i,j;int r;enum fat_file_state state;
    for(i=0;i<16;i++)bucket[i]="\\TRASH\\T0000000"[i];
    if(trash_scope(source))return -FAT_WRITE_READ_ONLY;
    r=mutation_parent(source,&parent,name);if(r)return r;
    state=resolve_path(source,&c,&size,&attr);
    if(state!=FAT_FILE_FOUND)return state==FAT_FILE_IO_FAILED?-FAT_WRITE_IO:-FAT_WRITE_INVALID;
    if(attr&(1|4|8))return -FAT_WRITE_READ_ONLY;
    state=resolve_path("\\TRASH",&c,&size,&attr);
    if(state==FAT_FILE_NOT_FOUND){r=kfat_mkdir_path("\\TRASH");if(r)return r;}
    else if(state!=FAT_FILE_FOUND)return -FAT_WRITE_IO;
    else if(!(attr&16)||(attr&(1|4|8)))return -FAT_WRITE_READ_ONLY;
    for(id=1;id<65536u;id++){
        uint32_t value=id;for(i=0;i<7;i++){unsigned digit=value&15u;bucket[14-i]=(char)(digit<10?'0'+digit:'A'+digit-10);value>>=4;}
        state=resolve_path(bucket,&c,&size,&attr);
        if(state==FAT_FILE_NOT_FOUND)break;
        if(state!=FAT_FILE_FOUND)return -FAT_WRITE_IO;
    }
    if(id==65536u)return -FAT_WRITE_FULL;
    r=kfat_mkdir_path(bucket);if(r)return r;
    display_name((const uint8_t *)name,display);
    for(i=0;bucket[i];i++)target[i]=bucket[i];
    target[i++]='\\';
    for(j=0;display[j];j++)target[i++]=display[j];
    target[i]=0;
    r=kfat_move_path(source,target);
    /* On a move failure, leave the empty bucket visible. Do not hide a
       second I/O failure while trying to clean up after a failed operation. */
    return r;
}

/* Bounded traversal: preflight the entire subtree, then delete bottom-up.
 * No recursive C stack and no directory entry pointers survive another read. */
static struct {unsigned wanted,seen;char name[13];uint8_t attr;int found;} purge_pick;
static int pick_entry(const char *name,uint32_t size,uint32_t attr,uint32_t datetime,void *context)
{unsigned i;(void)size;(void)datetime;(void)context;if(purge_pick.seen++!=purge_pick.wanted)return 1;
 for(i=0;i<13;i++){purge_pick.name[i]=name[i];if(!name[i])break;}
 purge_pick.attr=(uint8_t)attr;purge_pick.found=1;return 0;}
static int purge_walk(const char *source,int erase)
{
    char path[64];unsigned offsets[17],indices[17],depth=0,n=0,total=0,j;uint32_t c;uint32_t size;uint8_t attr;int r;
    while(source[n]){if(n>=63)return -FAT_WRITE_LIMIT;path[n]=source[n];n++;}path[n]=0;
    if(resolve_path(path,&c,&size,&attr)!=FAT_FILE_FOUND)return -FAT_WRITE_INVALID;
    if(attr&(1|4|8))return -FAT_WRITE_READ_ONLY;
    if(!(attr&16))return erase?kfat_delete_path(path):check_chain(c,0,0);
    offsets[0]=n;indices[0]=0;
    for(;;){
        if(++total>4096u)return -FAT_WRITE_LIMIT;
        purge_pick.wanted=erase?0:indices[depth]++;purge_pick.seen=0;purge_pick.found=0;
        if(kfat_list_path(path,pick_entry,0)!=FAT_FILE_FOUND)return -FAT_WRITE_IO;
        if(!purge_pick.found){
            if(erase){r=kfat_delete_path(path);if(r)return r;}
            if(!depth)return 0;
            depth--;n=offsets[depth];path[n]=0;continue;
        }
        if(purge_pick.attr&(1|4|8))return -FAT_WRITE_READ_ONLY;
        n=offsets[depth];if(n+1>=63)return -FAT_WRITE_LIMIT;path[n++]='\\';
        for(j=0;purge_pick.name[j];j++){if(n>=63)return -FAT_WRITE_LIMIT;path[n++]=purge_pick.name[j];}path[n]=0;
        if(resolve_path(path,&c,&size,&attr)!=FAT_FILE_FOUND)return -FAT_WRITE_INVALID;
        r=check_chain(c,0,0);if(r)return r;
        if(attr&16){if(depth>=15)return -FAT_WRITE_LIMIT;depth++;offsets[depth]=n;indices[depth]=0;}
        else{if(erase){r=kfat_delete_path(path);if(r)return r;}n=offsets[depth];path[n]=0;}
    }
}
int kfat_purge_path(const char *source)
{
    if(khost_is(source))return khost_delete(source);
    int r;if(trash_scope(source)!=2)return -FAT_WRITE_READ_ONLY;
 r=purge_walk(source,0);return r?r:purge_walk(source,1);}