/* PRIOTEST - test priorytetow planisty (ABI 1.6, ATOS_CALL_PRIORITY).
   Bez argumentu: rejestruje usluge PRIOTEST, uruchamia trzy kopie siebie
   (H, N, L), nadaje im priorytety HIGH / NORMAL / LOW i czeka na wyniki.
   Kopia z argumentem liczy w petli przez 5 s (250 taktow) i odsyla licznik.
   Wynik: C:\PRIOTEST.TXT, np. "HIGH 812345 NORMAL 401234 LOW 51234".
   Argument MANY (test tablic jadra, 29.12.2026): uruchamia kopie "S" (spia
   8 s), az jadro odmowi lub bedzie ich 24, rejestruje uslugi T00, T01...
   az do odmowy i wysyla do siebie wiadomosci az skrzynka bedzie pelna.
   Wynik: C:\SLOTS.TXT, np. "PROCS 28 SERVICES 12 MAILBOX 16". */
#include "gui_app.h"

#define SYS_ARGS 7u
#define SYS_SPAWN_ASYNC 34u
#define SYS_SERVICE_ADD 39u
#define SYS_SAVE 60u
#define SYS_PRIO 97u
#define MAGIC 0x5052494fu   /* 'PRIO' */
#define RUN_TICKS 250

static gui_spawn_t job;
static char out[96];
static unsigned outlen;

static void put(const char *s){while(*s&&outlen+1u<sizeof out)out[outlen++]=*s++;out[outlen]=0;}
static void putnum(uint32_t v){char t[12];number(t,v);put(t);}

static char g_args[16];
static int many(unsigned cap,char only)
{
    unsigned spawned=0,svc=0,mail=0,i;char name[4];gui_message_t m;
    for(i=0;i<cap;++i){   /* 24: zostaja 2 miejsca, np. na Task Managera */
        zero(&job,sizeof job);
        copytext(job.path,"\\SYSTEM\\APP\\PRIOTEST.APP",sizeof job.path);
        job.args[0]='S';
        if(gui_call(SYS_SPAWN_ASYNC,0,0,&job,0)<0||!job.pid)break;
        ++spawned;
    }
    for(i=0;only!='P'&&only!='M'&&i<40u;++i){
        {unsigned t=0,u=i;while(u>=10u){u-=10u;++t;}   /* bez dzielenia (libgcc) */
         name[0]='T';name[1]=(char)('0'+t);name[2]=(char)('0'+u);name[3]=0;}
        if(gui_call(SYS_SERVICE_ADD,0,0,name,0)<0)break;
        ++svc;
    }
    for(i=0;only!='P'&&only!='S'&&i<40u;++i){if(send((uint32_t)gui_call(18,0,0,0,0),MAGIC,i,0,0))break;++mail;}
    while(receive(&m,0)==0){}
    put("PROCS ");putnum(spawned);put(" SERVICES ");putnum(svc);put(" MAILBOX ");putnum(mail);put(" ARGS ");put(g_args);put("\r\n");
    (void)gui_call(SYS_SAVE,outlen,0,(void *)"\\SLOTS.TXT",out);
    return 0;
}

static int child(char tag)
{
    volatile uint32_t spin;uint32_t count=0;int32_t t0,parent;unsigned k;
    parent=lookup("PRIOTEST");
    t0=ticks();
    for(;;){
        for(k=0;k<200u;++k)spin=k;
        ++count;
        if(ticks()-t0>=RUN_TICKS)break;
    }
    (void)spin;
    if(parent>0)(void)send((uint32_t)parent,MAGIC,(uint32_t)tag,count,0);
    return 0;
}

int app_main(void)
{
    char args[16];int32_t pid[3];unsigned i,got=0;uint32_t res[3]={0,0,0};
    static const char tag[3]={'H','N','L'};
    static const uint32_t level[3]={2u,1u,0u};
    gui_message_t m;
    zero(args,sizeof args);
    (void)gui_call(SYS_ARGS,sizeof args,0,args,0);
    copytext(g_args,args,sizeof g_args);
    if(args[0]=='S'){int32_t t0=ticks();while(ticks()-t0<400)gui_call(11,25,0,0,0);return 0;}
    if(args[0]=='M'&&args[1]=='A')return many(args[4]>='1'&&args[4]<='9'?(unsigned)(args[4]-'0'):24u,args[4]?args[5]:0);
    if(args[0]=='H'||args[0]=='N'||args[0]=='L')return child(args[0]);
    if(gui_call(SYS_SERVICE_ADD,0,0,(void *)"PRIOTEST",0)<0){put("NO SERVICE");goto save;}
    for(i=0;i<3u;++i){
        zero(&job,sizeof job);
        copytext(job.path,"\\SYSTEM\\APP\\PRIOTEST.APP",sizeof job.path);
        job.args[0]=tag[i];
        pid[i]=gui_call(SYS_SPAWN_ASYNC,0,0,&job,0);
        if(pid[i]>=0&&job.pid)pid[i]=(int32_t)job.pid;
        if(pid[i]>0)(void)gui_call(SYS_PRIO,(uint32_t)pid[i],level[i],0,0);
    }
    while(got<3u){
        if(receive(&m,1))break;
        if(m.v[0]!=MAGIC)continue;
        for(i=0;i<3u;++i)if(m.v[1]==(uint32_t)tag[i]){res[i]=m.v[2];++got;}
    }
    put("HIGH ");putnum(res[0]);put(" NORMAL ");putnum(res[1]);put(" LOW ");putnum(res[2]);
    put(" SPAWN ");for(i=0;i<3u;++i){putnum(pid[i]>0?(uint32_t)pid[i]:0u);put(" ");}
save:
    put("\r\n");
    (void)gui_call(SYS_SAVE,outlen,0,(void *)"\\PRIOTEST.TXT",out);
    return 0;
}
