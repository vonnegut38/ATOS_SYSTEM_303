/* STRESS.APP - test obciazeniowy wielozadaniowosci na prawdziwy sprzet
   (punkt 7/7, 29.12.2026).  Uruchomienie: z terminala "STRESS" (5 min),
   "STRESS 20" (20 min), "STRESS T90" (90 s) albo dwuklikiem.
   Kazda runda:
     W  procesy robocze (6, rozne priorytety): bloki ALLOC w ST i TT
        wypelnione wzorem, ciagle sprawdzane, zwalniane i przydzielane od
        nowa; co 0,5 s wiadomosc do glownego procesu;
     F  proces plikowy: odczyt \SYSTEM\KERNEL.SYS jednym READ (porcje w
        jadrze) + suma kontrolna (musi byc ta sama w kazdej rundzie), zapis
        32 KB do \STRESS.DAT, odczyt i porownanie, kasowanie;
     X  proces probujacy zapisac blok glownego procesu (z ochrona MMU ginie).
   Glowny proces zbiera kody wyjscia wszystkich procesow (CHILD_QUERY),
   liczy bledy i na koniec porownuje wolna pamiec jadra z poczatkowa.
   Postep na konsoli, raport w C:\STRESS.TXT (zapisywany po kazdej rundzie).
   Bez mnozenia i dzielenia (libgcc w programach PIC). */
#include "gui_app.h"

#define SYS_WRITE 1u
#define SYS_OPEN 2u
#define SYS_READ 3u
#define SYS_CLOSE 4u
#define SYS_STAT 5u
#define SYS_ARGS 7u
#define SYS_SLEEP 11u
#define SYS_INFO 12u
#define SYS_ALLOC 16u
#define SYS_FREE 17u
#define SYS_CHILD 32u
#define SYS_SPAWN_ASYNC 34u
#define SYS_SERVICE_ADD 39u
#define SYS_DELETE 51u
#define SYS_SAVE 60u
#define SYS_PRIO 97u
#define MAGIC 0x53545253u    /* 'STRS' */
#define MARK 0x11223344u
#define WORKERS 6u
#define MAXK 16u

static char args[40];
static uint32_t rs=0x2545f491u;
static uint32_t rnd(void){rs^=rs<<13;rs^=rs>>17;rs^=rs<<5;return rs;}
static void sleep_t(uint32_t t){gui_call(SYS_SLEEP,t,0,0,0);}
static uint32_t gethex(const char *a,unsigned n){uint32_t v=0;while(n--&&*a){char c=*a++;unsigned d;
    if(c>='0'&&c<='9')d=(unsigned)(c-'0');else if(c>='A'&&c<='F')d=(unsigned)(c-'A'+10);else break;v=(v<<4)|d;}return v;}
static void hex(char *t,uint32_t v,unsigned n){unsigned i;for(i=0;i<n;++i){unsigned d=(v>>(4u*(n-1u-i)))&15u;t[i]=(char)(d<10u?'0'+d:'A'+d-10u);}t[n]=0;}

/* ---- wzor w blokach pamieci ---- */
static void fill(uint32_t *p,uint32_t words,uint32_t key){uint32_t i;for(i=0;i<words;++i)p[i]=key^i^(i<<13);}
static int check(const uint32_t *p,uint32_t words,uint32_t key){uint32_t i;for(i=0;i<words;++i)if(p[i]!=(key^i^(i<<13)))return 0;return 1;}

static int32_t master_pid(void){return lookup("STRESS");}

/* ---- W: proces roboczy ---- */
static int worker(void)
{
    static uint32_t *blk[4],size[4],key[4];uint32_t vkb=0,nb,i,j;
    int32_t t0,life,hb,m=master_pid();uint32_t err=0,nofree=0;volatile uint32_t spin=0;
    rs=gethex(args+1,8)|1u;life=(int32_t)gethex(args+9,4);
    nb=1u+(rnd()&3u);
    for(i=0;i<nb;++i){
        size[i]=1024u+(rnd()&0xfc00u);key[i]=rnd();
        blk[i]=(uint32_t *)(uintptr_t)gui_call(SYS_ALLOC,size[i],rnd()&1u,0,0);
        if(blk[i])fill(blk[i],size[i]>>2,key[i]);else ++nofree;
    }
    t0=ticks();hb=t0;
    while(ticks()-t0<life){
        j=rnd()&3u;if(j>=nb||!blk[j])continue;
        if(!check(blk[j],size[j]>>2,key[j])){++err;if(m>0)(void)send((uint32_t)m,MAGIC,'E',j,size[j]);}
        vkb+=size[j]>>10;
        if((rnd()&7u)==0u){
            (void)gui_call(SYS_FREE,0,0,blk[j],0);
            size[j]=1024u+(rnd()&0xfc00u);key[j]=rnd();
            blk[j]=(uint32_t *)(uintptr_t)gui_call(SYS_ALLOC,size[j],rnd()&1u,0,0);
            if(blk[j])fill(blk[j],size[j]>>2,key[j]);else ++nofree;
        }
        {uint32_t k,n=rnd()&1023u;for(k=0;k<n;++k)spin=k;}
        if((rnd()&3u)==0u)sleep_t(1u+(rnd()&3u));
        if(ticks()-hb>=25&&m>0&&send((uint32_t)m,MAGIC,'H',vkb,nofree)==0){vkb=0;nofree=0;hb=ticks();}
    }
    for(i=0;i<nb;++i)if(blk[i]){if(!check(blk[i],size[i]>>2,key[i]))++err;(void)gui_call(SYS_FREE,0,0,blk[i],0);}
    (void)spin;
    while(m>0&&send((uint32_t)m,MAGIC,'D',err,vkb)!=0)sleep_t(1);
    return (int)err;
}

/* ---- F: odczyt duzego pliku + zapis/odczyt/kasowanie ---- */
#define FBYTES 32768u
static int filer(void)
{
    static uint32_t info[2];uint32_t sum=0,i,err=0,key=rnd()|ticks();uint8_t *b;uint32_t *w;int32_t fd,r,m=master_pid();
    if(gui_call(SYS_STAT,0,0,(void *)"\\SYSTEM\\KERNEL.SYS",info)<0||!info[0])err|=1u;
    else if(!(b=(uint8_t *)(uintptr_t)gui_call(SYS_ALLOC,info[0],1,0,0)))err|=2u;
    else{
        fd=gui_call(SYS_OPEN,0,0,(void *)"\\SYSTEM\\KERNEL.SYS",0);
        r=fd>=0?gui_call(SYS_READ,(uint32_t)fd,info[0],b,0):-1;
        if(fd>=0)(void)gui_call(SYS_CLOSE,(uint32_t)fd,0,0,0);
        if(r!=(int32_t)info[0])err|=4u;
        for(i=0;i<info[0];++i)sum=((sum<<5)|(sum>>27))^b[i];
        (void)gui_call(SYS_FREE,0,0,b,0);
    }
    w=(uint32_t *)(uintptr_t)gui_call(SYS_ALLOC,FBYTES,0,0,0);
    if(!w)err|=8u;
    else{
        fill(w,FBYTES>>2,key);
        if(gui_call(SYS_SAVE,FBYTES,0,(void *)"\\STRESS.DAT",w)<0)err|=16u;
        else{
            zero(w,FBYTES);
            fd=gui_call(SYS_OPEN,0,0,(void *)"\\STRESS.DAT",0);
            r=fd>=0?gui_call(SYS_READ,(uint32_t)fd,FBYTES,w,0):-1;
            if(fd>=0)(void)gui_call(SYS_CLOSE,(uint32_t)fd,0,0,0);
            if(r!=(int32_t)FBYTES||!check(w,FBYTES>>2,key))err|=32u;
            if(gui_call(SYS_DELETE,0,0,(void *)"\\STRESS.DAT",0)<0)err|=64u;
        }
        (void)gui_call(SYS_FREE,0,0,w,0);
    }
    while(m>0&&send((uint32_t)m,MAGIC,'F',sum,err)!=0)sleep_t(1);
    return (int)err;
}

/* ---- X: zapis do bloku glownego procesu ---- */
static int intruder(void){volatile uint32_t *p=(volatile uint32_t *)(uintptr_t)gethex(args+1,8);*p=0xdeadbeefu;return 0;}

/* ---- glowny proces ---- */
typedef struct {uint32_t pid;int32_t status,t0;char kind;uint8_t done;} kid_t;
static kid_t kids[MAXK];
static gui_spawn_t job;
static char rep[1200];static unsigned replen;
static char line[160];static unsigned linelen;
static void lput(const char *s){while(*s&&linelen+1u<sizeof line)line[linelen++]=*s++;line[linelen]=0;}
static void lnum(uint32_t v){char t[12];number(t,v);lput(t);}
static void lsnum(int32_t v){if(v<0){lput("-");v=-v;}lnum((uint32_t)v);}
/* 0 = konsola, 1 = raport, 2 = oba */
static void lflush(int to_report){
    lput("\r\n");if(to_report!=1)(void)gui_call(SYS_WRITE,0,0,line,0);
    if(to_report){unsigned i;for(i=0;i<linelen&&replen+1u<sizeof rep;++i)rep[replen++]=line[i];rep[replen]=0;}
    linelen=0;line[0]=0;}

static uint32_t rounds,spawned,spawn_fail,w_ok,w_err,crashed,hung,msgs,hbeats,kb,nofree,
    e_msgs,f_ok,f_err,f_sum,f_sum_bad,x_killed,x_survived,x_other;
static int32_t last_bad_status;static char last_bad_kind;

static int spawn(char kind,const char *a)
{
    unsigned i;int32_t r;
    for(i=0;i<MAXK&&kids[i].pid&&!kids[i].done;++i){}
    if(i==MAXK){++spawn_fail;return -1;}
    zero(&job,sizeof job);
    copytext(job.path,"\\SYSTEM\\APP\\STRESS.APP",sizeof job.path);
    copytext(job.args,a,sizeof job.args);
    r=gui_call(SYS_SPAWN_ASYNC,0,0,&job,0);
    if(r<0||!job.pid){++spawn_fail;return -1;}
    kids[i].pid=job.pid;kids[i].kind=kind;kids[i].done=0;kids[i].status=0;kids[i].t0=ticks();
    ++spawned;return (int)i;
}
static void handle(const gui_message_t *m)
{
    if(m->v[0]!=MAGIC)return;
    ++msgs;
    switch(m->v[1]){
    case 'H':++hbeats;kb+=m->v[2];nofree+=m->v[3];break;
    case 'D':kb+=m->v[3];break;
    case 'E':++e_msgs;break;
    case 'F':if(m->v[3])++f_err;else{
            ++f_ok;if(!f_sum)f_sum=m->v[2];else if(f_sum!=m->v[2])++f_sum_bad;}break;
    }
}
static void reap(void)
{
    unsigned i;uint32_t res[2];int32_t q;
    for(i=0;i<MAXK;++i)if(kids[i].pid&&!kids[i].done){
        res[0]=res[1]=0;q=gui_call(SYS_CHILD,kids[i].pid,1,res,0);
        if(q<0){kids[i].done=1;kids[i].status=q;}
        else if(res[0]==5u){kids[i].done=1;kids[i].status=(int32_t)res[1];}
        else continue;
        if(kids[i].kind=='X'){if(kids[i].status==-258)++x_killed;else if(kids[i].status==0)++x_survived;else ++x_other;}
        else if(kids[i].status==0)++w_ok;
        else{if(kids[i].status<0)++crashed;else ++w_err;last_bad_status=kids[i].status;last_bad_kind=kids[i].kind;}
    }
}
static unsigned active(void){unsigned i,n=0;for(i=0;i<MAXK;++i)if(kids[i].pid&&!kids[i].done)++n;return n;}

static void summary(uint32_t secs,uint32_t st0,uint32_t tt0,uint32_t st1,uint32_t tt1,int final)
{
    uint32_t leak=0,fails;
    replen=0;rep[0]=0;
    lput("ATOS STRESS 1.0  procesor 680");{static uint32_t info[6];(void)gui_call(SYS_INFO,0,0,info,0);
        lput(info[2]>=5u?"60":info[2]==4u?"40":info[2]==3u?"30":"x0");}
    lput("  czas ");lnum(secs);lput(" s");lflush(final?2:1);
    lput("RUNDY ");lnum(rounds);lput("  PROCESY ");lnum(spawned);lput(" (odmowy ");lnum(spawn_fail);lput(")");lflush(final?2:1);
    lput("ROBOCZE: dobrze ");lnum(w_ok);lput("  bledy wzoru ");lnum(w_err);lput("  awarie ");lnum(crashed);
    lput("  zawieszone ");lnum(hung);lflush(final?2:1);
    if(crashed||w_err){lput("  ostatni zly kod ");lsnum(last_bad_status);lput(" (");line[linelen++]=last_bad_kind;line[linelen]=0;lput(")");lflush(final?2:1);}
    lput("PAMIEC: sprawdzone ");lnum(kb);lput(" KB  meldunki E ");lnum(e_msgs);lput("  brak pamieci ALLOC ");lnum(nofree);lflush(final?2:1);
    lput("WIADOMOSCI ");lnum(msgs);lput("  (meldunki zycia ");lnum(hbeats);lput(")");lflush(final?2:1);
    lput("PLIKI: dobrze ");lnum(f_ok);lput("  bledy ");lnum(f_err);lput("  rozne sumy KERNEL.SYS ");lnum(f_sum_bad);lflush(final?2:1);
    lput("MMU: intruz zabity ");lnum(x_killed);lput("  przezyl ");lnum(x_survived);lput("  inne ");lnum(x_other);
    lput(x_killed&&!x_survived?"  -> ochrona dziala":x_survived&&!x_killed?"  -> brak ochrony (bez MMU)":"");lflush(final?2:1);
    if(final){
        if(st1<st0)leak+=st0-st1;
        if(tt1<tt0)leak+=tt0-tt1;
        lput("WOLNA PAMIEC: ST ");lnum(st0>>10);lput(" -> ");lnum(st1>>10);lput(" KB  TT ");lnum(tt0>>10);lput(" -> ");lnum(tt1>>10);
        lput(" KB  ubytek ");lnum(leak>>10);lput(" KB");lflush(final?2:1);
    }
    fails=w_err+crashed+hung+e_msgs+f_err+f_sum_bad+x_other+(x_killed&&x_survived?1u:0u)+(leak>131072u?1u:0u)+(rounds?0u:1u);
    lput(final?"WYNIK: ":"WYNIK CZESCIOWY: ");lput(fails?"FAIL":"PASS");lflush(final?2:1);
    (void)gui_call(SYS_SAVE,replen,0,(void *)"\\STRESS.TXT",rep);
}

static int master(void)
{
    static uint32_t info[6];uint32_t limit=300u*50u,i,st0,tt0,secs;volatile uint32_t *mark;int32_t t0,r0;
    char a[24];
    if(args[0]=='T')limit=0u;
    {const char *p=args+(args[0]=='T');uint32_t v=0;while(*p>='0'&&*p<='9'){v=(v<<3)+(v<<1)+(uint32_t)(*p-'0');++p;}
     if(v){uint32_t k,t=0;for(k=0;k<(args[0]=='T'?50u:3000u);++k)t+=v;limit=t;}}
    if(!limit)limit=90u*50u;
    if(gui_call(SYS_SERVICE_ADD,0,0,(void *)"STRESS",0)<0){lput("STRESS: juz dziala");lflush(0);return 1;}
    (void)gui_call(SYS_INFO,0,0,info,0);st0=info[4];tt0=info[5];
    mark=(volatile uint32_t *)(uintptr_t)gui_call(SYS_ALLOC,4096u,0,0,0);
    if(!mark){lput("STRESS: brak pamieci");lflush(0);return 1;}
    mark[0]=MARK;
    rs^=(uint32_t)ticks()^((uint32_t)hires()<<7);
    {uint32_t s=0,t=limit;while(t>=50u){t-=50u;++s;}
     lput("STRESS: start, ");lnum(s);lput(" s, raport C:\\STRESS.TXT (przerwanie: Task Manager, KILL)");lflush(0);}
    t0=ticks();
    while((uint32_t)(ticks()-t0)<limit){
        gui_message_t m;
        r0=ticks();
        for(i=0;i<WORKERS;++i){int k;
            a[0]='W';hex(a+1,rnd()|1u,8);hex(a+9,150u+(rnd()&511u),4);
            k=spawn('W',a);
            if(k>=0)(void)gui_call(SYS_PRIO,kids[k].pid,rnd()&1u?1u:(rnd()&1u?2u:0u),0,0);
        }
        (void)spawn('F',"F");
        a[0]='X';hex(a+1,(uint32_t)(uintptr_t)mark,8);(void)spawn('X',a);
        while(active()&&ticks()-r0<2500){
            while(receive(&m,0)==0)handle(&m);
            reap();sleep_t(2);
        }
        while(receive(&m,0)==0)handle(&m);
        reap();
        for(i=0;i<MAXK;++i)if(kids[i].pid&&!kids[i].done){++hung;kids[i].done=1;}
        if(mark[0]!=MARK)mark[0]=MARK;
        ++rounds;
        lput("RUNDA ");lnum(rounds);lput("  procesy ");lnum(spawned);lput("  bledy ");
        lnum(w_err+crashed+hung+e_msgs+f_err+f_sum_bad);lput("  wiadomosci ");lnum(msgs);
        lput("  sprawdzone ");lnum(kb>>10);lput(" MB  MMU ");lput(x_killed?"chroni":x_survived?"brak":"?");lflush(0);
        {uint32_t s=0,t=(uint32_t)(ticks()-t0);while(t>=50u){t-=50u;++s;}secs=s;}
        summary(secs,st0,tt0,0,0,0);
    }
    (void)gui_call(SYS_FREE,0,0,(void *)mark,0);
    sleep_t(25);
    (void)gui_call(SYS_INFO,0,0,info,0);
    {uint32_t s=0,t=(uint32_t)(ticks()-t0);while(t>=50u){t-=50u;++s;}secs=s;}
    linelen=0;
    summary(secs,st0,tt0,info[4],info[5],1);
    return 0;
}

int app_main(void)
{
    zero(args,sizeof args);
    (void)gui_call(SYS_ARGS,sizeof args-1u,0,args,0);
    rs^=(uint32_t)hires();
    if(args[0]=='W')return worker();
    if(args[0]=='F')return filer();
    if(args[0]=='X')return intruder();
    return master();
}
