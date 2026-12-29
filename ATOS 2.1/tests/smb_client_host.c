#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <time.h>
#include "../system/smb_module.c"
static void *lowmem(size_t n){void*p=mmap(0,n,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_32BIT,-1,0);return p==MAP_FAILED?0:p;}
static uint32_t h_ticks(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (uint32_t)(t.tv_sec*50+t.tv_nsec/20000000);}
static kernel_timer_service_t tsvc;
static int fds[8]; static int st[8];
static void n_poll(void){usleep(200);}
static int n_open(uint32_t ip,uint16_t port){int i;for(i=1;i<8;i++)if(!fds[i])break;int f=socket(AF_INET,SOCK_STREAM,0);struct sockaddr_in a={0};a.sin_family=AF_INET;a.sin_port=htons(port);a.sin_addr.s_addr=htonl(ip==0x0a000202u?0x7f000001u:ip);
 if(connect(f,(void*)&a,sizeof a)){close(f);return -1;} fcntl(f,F_SETFL,O_NONBLOCK);fds[i]=f;st[i]=KNET_TCP_OPEN;return i;}
static int n_state(int h){return st[h];}
static int32_t n_send(int h,const void*d,uint32_t n){if(n>3000)n=3000;ssize_t r=send(fds[h],d,n,0);if(r<0)return errno==EAGAIN?0:-1;return r;}
static int32_t n_recv(int h,void*d,uint32_t c){if(c>1460)c=1460;ssize_t r=recv(fds[h],d,c,0);if(r<0)return errno==EAGAIN?0:-1;if(r==0){st[h]=KNET_TCP_PEER_CLOSED;return -1;}return r;}
static void n_close(int h){close(fds[h]);fds[h]=0;st[h]=0;}
static int n_dns(const char*s,uint32_t*ip){struct in_addr a;if(inet_aton(s,&a)){*ip=ntohl(a.s_addr);return 1;}return -1;}
static kernel_net_service_t nsvc;
static const void *found;
static const void *fs(uint32_t id,uint16_t v){(void)v;if(id==KERNEL_SERVICE_TIMER)return &tsvc;if(id==KERNEL_SERVICE_NET)return &nsvc;return 0;}
static int rs(uint32_t id,uint16_t v,const void*s){(void)id;(void)v;found=s;return 1;}
static void *al(uint32_t n,uint32_t a,uint16_t o,uint16_t t,int z){(void)a;(void)o;(void)t;(void)z;return lowmem(n);}
static char cfg[512];
static int sfs(const char n[11],uint32_t*s){(void)n;*s=strlen(cfg);return 1;}
static int lsf(const char n[11],void*d,uint32_t c,uint32_t*s){(void)n;(void)c;memcpy(d,cfg,strlen(cfg));*s=strlen(cfg);return 1;}
static knetfs_req_t *q; static uint8_t *buf;
static int32_t op(int o,const char*p,const char*p2,uint32_t a1,uint32_t a2){memset(q,0,sizeof*q);q->op=o;strcpy(q->path,p);if(p2)strcpy(q->path2,p2);q->a1=a1;q->a2=a2;q->buf=(uint32_t)(uintptr_t)buf;q->cap=200000;
 int32_t r=((kernel_netfs_service_t*)found)->call(q);printf("op %d %-24s -> %d out0=%u out1=%u status=%08x\n",o,p,r,q->out0,q->out1,last_status);return r;}
int main(int argc,char**argv){
 kernel_module_api_t api;memset(&api,0,sizeof api);api.magic=KERNEL_MODULE_API_MAGIC;api.alloc=al;api.find_service=fs;api.register_service=rs;api.system_file_size=sfs;api.load_system_file=lsf;
 tsvc.magic=KERNEL_TIMER_MAGIC;tsvc.ticks=h_ticks;tsvc.frequency_hz=50;
 nsvc.magic=KERNEL_NET_MAGIC;nsvc.poll=n_poll;nsvc.tcp_open=n_open;nsvc.tcp_state=n_state;nsvc.tcp_send=n_send;nsvc.tcp_recv=n_recv;nsvc.tcp_close=n_close;nsvc.dns_lookup=n_dns;
 snprintf(cfg,sizeof cfg,"SERVER=10.0.2.2\r\nPORT=%s\r\nSHARE=ATARI\r\nUSER=atari\r\nPASSWORD=%s\r\n",argv[1],argv[2]);
 if(!smb_module_main(&api)){puts("init failed");return 1;}
 q=lowmem(4096);buf=lowmem(300000);
 for(int i=0;i<3000;i++)buf[i]=(uint8_t)(i*7+3);
 op(4,"\\ATOSTEST.TXT",0,0,3000);
 op(1,"\\ATOSTEST.TXT",0,0,0);
 memset(buf,0,3000);int r=op(3,"\\ATOSTEST.TXT",0,0,3000);int ok=r==3000;for(int i=0;i<3000;i++)if(buf[i]!=(uint8_t)(i*7+3))ok=0;printf("readback %d\n",ok);
 r=op(2,"\\",0,0,32);for(int i=0;i<r;i++){uint8_t*e=buf+i*32;printf("  %-12s attr %02x size %u dt %08x\n",e,e[13],e[16]<<24|e[17]<<16|e[18]<<8|e[19],e[20]<<24|e[21]<<16|e[22]<<8|e[23]);}
 r=op(3,"\\BIG.BIN",0,0,100000);ok=r==100000;for(int i=0;i<100000;i++)if(buf[i]!=(uint8_t)(i*13+(i>>9)))ok=0;printf("big %d\n",ok);
 r=op(3,"\\LONGFI~1.TXT",0,0,100);printf("long read %d: %.20s\n",r,buf);
 memcpy(buf,"ABCDEFGHIJ",10);op(5,"\\ATOSTEST.TXT",0,100,10);
 op(6,"\\NEWDIR",0,0,0);op(6,"\\NEWDIR",0,0,0);
 op(8,"\\ATOSTEST.TXT","\\NEWDIR\\MOVED.TXT",0,0);
 op(1,"\\ATOSTEST.TXT",0,0,0);
 op(9,"\\NEWDIR\\GONE.TXT",0,0,0);op(7,"\\NEWDIR\\GONE.TXT",0,0,0);
 op(7,"\\NEWDIR",0,0,0);
 op(7,"\\EMPTY",0,0,0);
 op(1,"\\NOPE\\X.TXT",0,0,0);
 printf("stats req %u err %u conn %u\n",stats[0],stats[1],stats[2]); return 0;}
