#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../include/diskcore.h"
static FILE *f;
static int io(void *c,uint32_t lba,uint32_t n,void *b,int w){(void)c;
 if(fseek(f,(long)lba*512L,SEEK_SET))return 0;
 if(w)return fwrite(b,512,n,f)==n; else {size_t r=fread(b,512,n,f);if(r<n)memset((char*)b+r*512,0,(n-r)*512);return 1;}}
int main(int argc,char**argv){
 dc_table_t t; uint32_t ds=atoi(argv[3]); int i;
 f=fopen(argv[1],"r+b"); if(!f)return 2;
 memset(&t,0,sizeof t);
 if(!strcmp(argv[2],"ahdi")){t.scheme=DC_AHDI;
  t.p[0].used=1;t.p[0].start=1;t.p[0].size=dc_max_new(&t,ds); t.count=1;
  t.p[1].used=1;t.p[1].start=dc_next_start(&t);t.p[1].size=dc_max_new(&t,ds);t.count=2;
 }else{t.scheme=DC_MBR;t.p[0].used=1;t.p[0].type=0x0c;t.p[0].start=dc_next_start(&t);t.p[0].size=dc_max_new(&t,ds);t.count=1;}
 if(!dc_write_table(io,0,&t,ds))return 3;
 for(i=0;i<4;i++)if(t.p[i].used){int r=dc_format(io,0,t.p[i].start,t.p[i].size,t.scheme==DC_MBR,t.scheme==DC_AHDI,i?"DATA":"Atos",0x12345678u+i,0);
   printf("fmt %d start %u size %u rc %d\n",i,t.p[i].start,t.p[i].size,r);}
 memset(&t,0,sizeof t); dc_read_table(io,0,&t);
 printf("scheme %d count %d hd %u\n",t.scheme,t.count,t.disk_sectors);
 for(i=0;i<4;i++)if(t.p[i].used)printf(" p%d %s %u %u %s '%s'\n",i,t.p[i].id,t.p[i].start,t.p[i].size,dc_fs_name(t.p[i].fs),t.p[i].label);
 fclose(f);return 0;}
