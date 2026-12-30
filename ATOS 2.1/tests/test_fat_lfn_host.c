/* Host harness for long file names in kernel_fat.c (tests/test_fat_lfn.py).
 *   test_fat_lfn_host <image>    (FAT16/FAT32 without a partition table)
 * Runs the ATOS-side operations, prints listings, writes the image back. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "kernel_fat.h"
#include "kernel_memory.h"
void *kmem_alloc(uint32_t n,uint32_t a,uint16_t o,uint16_t f,int tt){(void)a;(void)o;(void)f;(void)tt;return calloc(1,n);}
int kmem_free(void *p,uint16_t o){(void)o;free(p);return 1;}
static uint8_t dev;uint8_t kblock_device(void){return dev;}
int kblock_is_ready(void){return 1;}
int kblock_select(uint8_t d){dev=d;return 1;}
uint32_t kblock_generation(void){static uint32_t g;return ++g;}
static uint8_t *disk;static long sectors;
int kblock_read(uint32_t l,uint16_t n,void *p){if((long)(l+n)>sectors)return 0;memcpy(p,disk+(size_t)l*512,(size_t)n*512);return 1;}
int kblock_write(uint32_t l,uint16_t n,const void *p){if((long)(l+n)>sectors)return 0;memcpy(disk+(size_t)l*512,p,(size_t)n*512);return 1;}
static int fails;
#define CHECK(c,msg) do{ if(c) printf("OK   %s\n",msg); else { printf("FAIL %s\n",msg); fails++; } }while(0)
static int lcb(const char *s,const char *l,uint32_t size,uint32_t a,uint32_t dt,void *ctx)
{(void)dt;(void)ctx;printf("  %-12s | %s | %u%s\n",s,l,size,(a&16)?" <DIR>":"");return 1;}
static int rd(const char *path,char *buf,uint32_t cap,uint32_t *got)
{return kfat_load_path(path,buf,cap,got)==FAT_FILE_FOUND;}
int main(int argc,char **argv)
{
    FILE *f;uint32_t size,got;uint8_t attr;static char buf[200000];char name[64];int i,r;
    if(argc<2)return 2;
    f=fopen(argv[1],"rb");fseek(f,0,SEEK_END);sectors=ftell(f)/512;fseek(f,0,SEEK_SET);
    disk=malloc((size_t)sectors*512);if(fread(disk,512,(size_t)sectors,f)!=(size_t)sectors)return 3;fclose(f);
    if(kfat_mount(0,"BGM")!=FAT_MOUNTED){puts("mount failed");return 4;}
    puts("== root before");kfat_list_path_long("C:\\",lcb,0);
    CHECK(kfat_stat_path("C:\\Long Document Name.txt",&size,&attr)==FAT_FILE_FOUND&&size==1300,"stat by long name");
    CHECK(kfat_stat_path("C:\\long document NAME.TXT",&size,&attr)==FAT_FILE_FOUND,"long name, other case");
    CHECK(rd("C:\\LONGDOC.TXT",buf,sizeof buf,&got)&&got==1300&&!memcmp(buf,"from windows ",13),"read by alias");
    CHECK(rd("C:\\My Folder\\Inner File.dat",buf,sizeof buf,&got)&&got==5120&&(uint8_t)buf[300]==44,"read nested long path");
    CHECK(rd("C:\\caf\x82 menu.txt",buf,sizeof buf,&got)&&got==6,"accented name (Atari 0x82 = e acute)");
    /* create */
    r=kfat_save_path("C:\\Atari long name test.txt","written by ATOS",15);CHECK(r==0,"save new long name");
    r=kfat_mkdir_path("C:\\New Long Directory");CHECK(r==0,"mkdir long name");
    memset(buf,0x5a,100000);
    r=kfat_save_path("C:\\New Long Directory\\Second file with name.bin",buf,100000);CHECK(r==0,"save 100000 B in long dir");
    r=kfat_save_path("C:\\ReadMe.Txt","mixed",5);CHECK(r==0,"save mixed case 8.3");
    r=kfat_save_path("C:\\lower.txt","lower",5);CHECK(r==0,"save lower case 8.3");
    r=kfat_create_path("C:\\Atari long name test.txt");CHECK(r==-FAT_WRITE_EXISTS,"create existing long name refused");
    r=kfat_save_path("C:\\Atari long name test.txt","replaced by ATOS",16);CHECK(r==0,"replace existing long name");
    CHECK(rd("C:\\atari LONG name test.TXT",buf,sizeof buf,&got)&&got==16&&!memcmp(buf,"replaced by ATOS",16),"read back replaced");
    for(i=1;i<=12;i++){sprintf(name,"C:\\Very long name number %d.txt",i);if((r=kfat_save_path(name,name,(uint32_t)strlen(name)))){printf("FAIL alias %d rc %d\n",i,r);fails++;}}
    sprintf(name,"C:\\Very long name number 12.txt");CHECK(rd(name,buf,sizeof buf,&got)&&got==strlen(name),"12 aliases of one prefix");
    /* rename / move */
    r=kfat_move_path("C:\\Atari long name test.txt","C:\\New Long Directory\\Renamed long file.txt");CHECK(r==0,"move + rename long");
    CHECK(kfat_stat_path("C:\\Atari long name test.txt",&size,&attr)==FAT_FILE_NOT_FOUND,"old long name gone");
    r=kfat_move_path("C:\\SHORT.TXT","C:\\Now a long name.txt");CHECK(r==0,"rename 8.3 -> long");
    r=kfat_move_path("C:\\Very long name number 3.txt","C:\\NUMBER3.TXT");CHECK(r==0,"rename long -> 8.3");
    /* delete */
    r=kfat_delete_path("C:\\Long Document Name.txt");CHECK(r==0,"delete long name (from Windows)");
    r=kfat_delete_path("C:\\Very long name number 7.txt");CHECK(r==0,"delete long name (ours)");
    r=kfat_delete_path("C:\\My Folder\\Inner File.dat");CHECK(r==0,"delete nested");
    r=kfat_delete_path("C:\\My Folder");CHECK(r==0,"delete long dir");
    r=kfat_save_path("C:\\Bad*Name.txt","x",1);CHECK(r<0,"invalid char refused");
    puts("== root after");kfat_list_path_long("C:\\",lcb,0);
    puts("== dir after");kfat_list_path_long("C:\\New Long Directory",lcb,0);
    f=fopen(argv[1],"wb");fwrite(disk,512,(size_t)sectors,f);fclose(f);
    printf("%s\n",fails?"FAIL":"PASS");
    return fails?1:0;
}
