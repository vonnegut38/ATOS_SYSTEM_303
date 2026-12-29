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

/* Tryb IO (punkt 3): proces G liczy najdluzsza przerwe, w ktorej nie dostal
   procesora (hires, 12288/s), a rodzic czyta jednym READ 1 MB pliku.  Wynik
   C:\\IO.TXT: "READ <bajty> TIME <hires> GAPMAX <hires>". */
#define IO_BYTES (1024u*1024u)
static int gap_child(void)
{
    uint32_t last,now,max=0;int32_t t0,parent;volatile uint32_t spin;unsigned k;
    parent=lookup("PRIOTEST");
    t0=ticks();last=hires();
    while(ticks()-t0<300){
        for(k=0;k<50u;++k)spin=k;
        now=hires();if(now-last>max)max=now-last;last=now;
    }
    (void)spin;
    if(parent>0)(void)send((uint32_t)parent,MAGIC,'G',max,0);
    return 0;
}
/* Tryb MMU (punkt 1): rodzic ma blok ALLOC ze znacznikiem 11223344.  Kopia
   "X<adres>" probuje tam zapisac DEADBEEF, kopia "R<adres>" go odczytac; obie
   odsylaja wiadomosc, jesli przezyja.  Z ochrona MMU obie gina (-258), a
   znacznik zostaje.  Wynik C:\MMU.TXT: "MARK <hex> WRITE <OK|KILLED>
   READ <hex|KILLED>". */
static void puthex(uint32_t v){char t[9];unsigned i;for(i=0;i<8u;++i){unsigned d=(v>>(28u-4u*i))&15u;t[i]=(char)(d<10u?'0'+d:'A'+d-10u);}t[8]=0;put(t);}
static uint32_t gethex(const char *a){uint32_t v=0;while(*a){char c=*a++;unsigned d;
    if(c>='0'&&c<='9')d=(unsigned)(c-'0');else if(c>='A'&&c<='F')d=(unsigned)(c-'A'+10);else break;v=(v<<4)|d;}return v;}
static int mmu_child(char kind,const char *a)
{
    volatile uint32_t *p=(volatile uint32_t *)(uintptr_t)gethex(a);uint32_t v;int32_t parent=lookup("PRIOTEST");
    if(kind=='X'){*p=0xdeadbeefu;v=1u;}else v=*p;
    if(parent>0)(void)send((uint32_t)parent,MAGIC,(uint32_t)kind,v,0);
    return 0;
}
static int mmu_test(void)
{
    volatile uint32_t *buf;unsigned k,i;uint32_t got[2]={0,0},seen[2]={0,0};gui_message_t m;
    static const char kinds[2]={'X','R'};
    if(gui_call(SYS_SERVICE_ADD,0,0,(void *)"PRIOTEST",0)<0){put("NO SERVICE");goto save;}
    buf=(volatile uint32_t *)(uintptr_t)gui_call(16,4096u,1,0,0);
    if(!buf){put("NO BUF");goto save;}
    buf[0]=0x11223344u;
    for(k=0;k<2u;++k){
        zero(&job,sizeof job);
        copytext(job.path,"\\SYSTEM\\APP\\PRIOTEST.APP",sizeof job.path);
        job.args[0]=kinds[k];
        {uint32_t v=(uint32_t)(uintptr_t)buf;for(i=0;i<8u;++i){unsigned d=(v>>(28u-4u*i))&15u;job.args[1u+i]=(char)(d<10u?'0'+d:'A'+d-10u);}job.args[9]=0;}
        (void)gui_call(SYS_SPAWN_ASYNC,0,0,&job,0);
        for(i=0;i<100u;++i){
            if(receive(&m,0)==0){if(m.v[0]==MAGIC&&m.v[1]==(uint32_t)kinds[k]){seen[k]=1u;got[k]=m.v[2];break;}}
            else gui_call(11,2,0,0,0);
        }
    }
    put("MARK ");puthex(buf[0]);
    put(" WRITE ");put(seen[0]?"OK":"KILLED");
    put(" READ ");if(seen[1])puthex(got[1]);else put("KILLED");
save:
    put("\r\n");
    (void)gui_call(SYS_SAVE,outlen,0,(void *)"\\MMU.TXT",out);
    return 0;
}
static int io_test(int base)
{
    uint8_t *buf;int32_t fd,r;uint32_t t0,t1,gap=0;gui_message_t m;
    if(gui_call(SYS_SERVICE_ADD,0,0,(void *)"PRIOTEST",0)<0){put("NO SERVICE");goto save;}
    zero(&job,sizeof job);
    copytext(job.path,"\\SYSTEM\\APP\\PRIOTEST.APP",sizeof job.path);
    job.args[0]='G';
    (void)gui_call(SYS_SPAWN_ASYNC,0,0,&job,0);
    gui_call(11,50,0,0,0);                                /* 1 s: G sie rozpedza */
    buf=(uint8_t *)(uintptr_t)gui_call(16,IO_BYTES,1,0,0);  /* ALLOC, TT */
    fd=gui_call(2,0,0,(void *)"\\SYSTEM\\TOSDISK.IMG",0);
    if(!buf||fd<0){put("NO BUF/FILE");goto save;}
    t0=hires();r=gui_call(3,(uint32_t)fd,IO_BYTES,buf,0);t1=hires();
    (void)gui_call(4,(uint32_t)fd,0,0,0);
    while(receive(&m,1)==0){if(m.v[0]==MAGIC&&m.v[1]=='G'){gap=m.v[2];break;}}
    put("READ ");putnum((uint32_t)r);put(" TIME ");putnum(t1-t0);put(" GAPMAX ");putnum(gap);
save:
    put("\r\n");
    (void)gui_call(SYS_SAVE,outlen,0,(void *)(base?"\\IOB.TXT":"\\IO.TXT"),out);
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
    if(args[0]=='G')return gap_child();
    if(args[0]=='I'&&args[1]=='O')return io_test(args[2]=='B');
    if(args[0]=='M'&&args[1]=='M'&&args[2]=='U')return mmu_test();
    if((args[0]=='X'||args[0]=='R')&&args[1])return mmu_child(args[0],args+1);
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
