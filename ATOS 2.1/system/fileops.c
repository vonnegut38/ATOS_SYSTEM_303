/* FILEOPS.APP - the file operations of the desktop menu bar (MENU.CFG).
 *
 * DESKTOP.APP sits at the edge of its 32 KB PC-relative window, so the dialogs
 * of FILE / DESK live here and the desktop only starts this program:
 *
 *   ABOUT                 about box
 *   INFO <path>           show info: name, folder, size, date, attributes
 *   NEWDIR <folder>       new folder (asks for the name)
 *   RENAME <path>         rename (asks for the new name)
 *   COPY <path> / CUT <path>   remember the item (\SYSTEM\CLIP.TXT)
 *   PASTE <folder>        copy (or move, after CUT) the remembered item here
 *   DROPCOPY / DROPMOVE <folder>   drag & drop between file windows: copy or
 *                         move the items listed in \SYSTEM\DROP.LST here,
 *                         without a question and without touching the clipboard
 *   DELETE <path>         move to the trash, after a confirmation
 *   FORMAT <A|B>          format a floppy (ATOS_CALL_FLOPPY_FORMAT)
 *   TOSCFG <path>         switches of TOS.CFG in the program's folder
 *   MASK <folder>         file mask of the file window (\SYSTEM\FILEMASK.CFG)
 *   QUERY <folder>        (SEARCH) find files by name below a folder, open the hit
 *   INSTAPP <program>     a document type (extension) opens with this program
 *   PREFS                 desktop preferences (\SYSTEM\PREFS.CFG)
 *   CACHE                 68020/030 instruction cache on/off (ATOS_CALL_CACHE)
 *   EJECT                 the floppy may be swapped (drop the disk cache)
 * COPY, CUT and DELETE also take "@\SYSTEM\SELECT.LST": the items the
 * desktop marked with SELECT ALL / Shift+click, one path per line.
 *
 * After a change it asks the desktop (service SYSTEM.DESK, message 'FREF')
 * to re-read its file window.
 */
#include "app_abi.h"
#include "gui_app.h"

#define KKEY 0x4b4b4559u
#define KMOU 0x4b4d4f55u
#define WCLS 0x57434c53u
#define WMOV 0x574d4f56u
#define FREF 0x46524546u
#define WW 384u     /* WM: width a multiple of 16 */
#define WH 156u
#define LIST_MAX 40u
#define LINES 5u

typedef atos_app_dir_entry_t dent_t;

static int32_t gfx_pid;
static uint32_t my_pid;
static gui_draw_t *list;
static unsigned n,quit,dirty=1,prev_left;
static int wx=200,wy=150;
static gui_message_t pending[16];
static unsigned head,tail;

static char cmd[12],arg[64];
static char line[LINES][44];
static char title[24];
static char input[13];
static unsigned input_len,has_input;
static const char *b_ok,*b_cancel;        /* buttons; b_ok 0 = only CANCEL/CLOSE */
static void (*on_ok)(void);
static uint32_t t_start;                  /* keys in the first 0.4 s belong to the menu */

/* ---- small helpers --------------------------------------------------------- */
static unsigned slen(const char *s){unsigned k=0;while(s&&s[k])++k;return k;}
static void scat(char *d,const char *s,unsigned cap){unsigned k=slen(d);while(*s&&k+1u<cap)d[k++]=*s++;d[k]=0;}
static void sput(char *d,const char *a,const char *b,unsigned cap){d[0]=0;scat(d,a,cap);if(b)scat(d,b,cap);}
static void say(unsigned i,const char *a,const char *b){if(i<LINES)sput(line[i],a,b,sizeof line[i]);dirty=1;}
static void unum(char *s,uint32_t v){number(s,v);}
static void say_rc(unsigned i,const char *what,int32_t rc)
{
    char b[16],t[44];unsigned k=1;
    b[0]='-';unum(b+1,(uint32_t)-rc);(void)k;
    sput(t,what,b,sizeof t);say(i,t,0);
}
static const char *base_of(const char *p)
{const char *b=p;while(*p){if(*p=='\\'||*p==':')b=p+1;++p;}return b;}
static void parent_of(char *d,const char *p,unsigned cap)
{
    unsigned k,cut=0;
    for(k=0;p[k]&&k+1u<cap;++k){d[k]=p[k];if(p[k]=='\\')cut=k;}
    d[k]=0;
    if(cut==0u&&d[0]=='\\')d[1]=0;else d[cut]=0;
}
static void join(char *d,const char *dir,const char *name,unsigned cap)
{
    d[0]=0;scat(d,dir,cap);
    if(slen(d)&&d[slen(d)-1u]!='\\')scat(d,"\\",cap);
    scat(d,name,cap);
}
static int valid83(const char *s)
{
    unsigned k,dot=0,base=0,ext=0;
    if(!s[0])return 0;
    for(k=0;s[k];++k){
        char c=s[k];
        if(c=='.'){if(dot++||!base)return 0;continue;}
        if(c<=' '||c=='\\'||c=='/'||c==':'||c=='*'||c=='?'||c=='"'||c=='<'||c=='>'||c=='|')return 0;
        if(dot)++ext;else ++base;
    }
    return base<=8u&&ext<=3u;
}
static void upcase(char *s){while(*s){if(*s>='a'&&*s<='z')*s=(char)(*s-32);++s;}}
static void desktop_refresh(void)
{
    int32_t pid=lookup("SYSTEM.DESK");
    if(pid>0)(void)send((uint32_t)pid,FREF,0,0,0);
}
static unsigned read_file(const char *path,char *buf,unsigned cap);
/* The desktop shows \USERS\DESKTOP as icons: an item made or pasted there
   gets a LAUNCH.CFG line ("NAME=*D\USERS\DESKTOP\NAME" for a folder, the
   file's own path otherwise), then 'FDSK' makes the desktop reload it. */
static int is_desk(const char *dir)
{
    const char *d="\\USERS\\DESKTOP";unsigned k;
    for(k=0;d[k];++k){char c=dir[k];if(c>='a'&&c<='z')c=(char)(c-32);if(c!=d[k])return 0;}
    return dir[k]==0||(dir[k]=='\\'&&dir[k+1]==0);
}
static int desk_added;
static void desk_add(const char *path,const char *name)
{
    static char b[2048];unsigned n,k,i;uint32_t attr=0;uint32_t st[2];
    if(gui_call(ATOS_CALL_STAT,0,0,(void *)path,st)>=0)attr=st[1];
    n=read_file("\\SYSTEM\\LAUNCH.CFG",b,sizeof b-80u);
    if(!n){const char *dflt="COMMANDER=\\SYSTEM\\APP\\AC.APP\r\nTERMINAL=*TERMINAL\r\nSYSINFO=\\SYSTEM\\APP\\SYSINFO.APP\r\nTRASH=*TRASH\r\n";
        while(dflt[n])b[n]=dflt[n],++n;}
    /* already there (same label)? */
    for(i=0;i<n;){
        unsigned st0=i;k=0;
        while(name[k]&&st0+k<n&&b[st0+k]==name[k])++k;
        if(!name[k]&&st0+k<n&&b[st0+k]=='=')return;
        while(i<n&&b[i]!='\n')++i;
        if(i<n)++i;
    }
    if(n&&b[n-1]!='\n'){b[n++]='\r';b[n++]='\n';}
    for(k=0;name[k]&&k<12u;++k)b[n++]=name[k];
    b[n++]='=';
    if(attr&0x10u){b[n++]='*';b[n++]='D';}
    for(k=0;path[k]&&k<63u;++k)b[n++]=path[k];
    b[n++]='\r';b[n++]='\n';b[n]=0;
    if(gui_call(ATOS_CALL_SAVE,n,0,(void *)"\\SYSTEM\\LAUNCH.CFG",b)>=0)desk_added=1;
}
/* The item at path left the desktop (deleted, moved, renamed): drop its
   LAUNCH.CFG line - the one whose value is path or "*D"+path. */
static void desk_drop(const char *path)
{
    static char b[2048];unsigned n,i=0,o=0,k;
    char dir[64];
    parent_of(dir,path,sizeof dir);
    if(!is_desk(dir))return;
    n=read_file("\\SYSTEM\\LAUNCH.CFG",b,sizeof b);
    if(!n)return;
    while(i<n){
        unsigned st=i,v;int hit=1;
        while(i<n&&b[i]!='\n')++i;
        if(i<n)++i;
        v=st;while(v<i&&b[v]!='=')++v;
        if(v<i)++v;
        if(v+1u<i&&b[v]=='*'&&(b[v+1]=='D'||b[v+1]=='d'))v+=2u;
        for(k=0;path[k];++k){char a=b[v+k],c=path[k];
            if(v+k>=i){hit=0;break;}
            if(a>='a'&&a<='z')a=(char)(a-32);
            if(c>='a'&&c<='z')c=(char)(c-32);
            if(a!=c){hit=0;break;}}
        if(hit&&v+k<i&&b[v+k]!='\r'&&b[v+k]!='\n')hit=0;
        if(hit){desk_added=1;continue;}
        while(st<i)b[o++]=b[st++];
    }
    if(desk_added)(void)gui_call(ATOS_CALL_SAVE,o,0,(void *)"\\SYSTEM\\LAUNCH.CFG",b);
}
static void desk_notify(void)
{
    int32_t pid;
    if(!desk_added)return;
    pid=lookup("SYSTEM.DESK");
    if(pid>0)(void)send((uint32_t)pid,0x4644534bu,0,0,0);   /* 'FDSK' */
    desk_added=0;
}
/* Whole small file into buf (NUL-terminated); returns the length, 0 if none. */
static unsigned read_file(const char *path,char *buf,unsigned cap)
{
    int32_t fd,r=0;
    buf[0]=0;
    fd=gui_call(ATOS_CALL_OPEN,0,0,(void *)path,0);
    if(fd<0)return 0;
    r=gui_call(ATOS_CALL_READ,(uint32_t)fd,cap-1u,buf,0);
    (void)gui_call(ATOS_CALL_CLOSE,(uint32_t)fd,0,0,0);
    if(r<0)r=0;
    buf[r]=0;return (unsigned)r;
}
/* The items of an operation: arg itself, or the list file named "@path". */
static char items[1600];
static unsigned item_count;
static void items_load(void)
{
    unsigned i,k=0;
    if(arg[0]=='@')(void)read_file(arg+1,items,sizeof items);
    else{sput(items,arg,"\n",sizeof items);}
    for(i=0;items[i];++i)if(items[i]=='\r')items[i]='\n';
    item_count=0;
    for(i=0;items[i];){
        while(items[i]=='\n')++i;
        if(!items[i])break;
        ++item_count;
        while(items[i]&&items[i]!='\n')++i;
    }
    (void)k;
}
/* Next item path from *pos (items[]), copied into out; 0 when done. */
static int item_next(unsigned *pos,char *out,unsigned cap)
{
    unsigned i=*pos,k=0;
    while(items[i]=='\n')++i;
    if(!items[i])return 0;
    while(items[i]&&items[i]!='\n'){if(k+1u<cap)out[k++]=items[i];++i;}
    out[k]=0;*pos=i;return 1;
}
/* \SYSTEM\PREFS.CFG: CONFIRMDEL=0 / CONFIRMCOPY=0 switch the questions off,
   DCLICK=1..3 is the double-click speed (read by the desktop). */
static uint8_t pref_confirm_del=1,pref_confirm_copy=1,pref_dclick=2,pref_cache=1;
static int starts(const char *a,const char *k){while(*k){if(*a++!=*k++)return 0;}return 1;}
static void prefs_load(void)
{
    char b[160];unsigned n2=read_file("\\SYSTEM\\PREFS.CFG",b,sizeof b),i;
    for(i=0;i<n2;++i){
        if(i&&b[i-1]!='\n')continue;
        if(starts(b+i,"CONFIRMDEL="))pref_confirm_del=(uint8_t)(b[i+11]!='0');
        if(starts(b+i,"CONFIRMCOPY="))pref_confirm_copy=(uint8_t)(b[i+12]!='0');
        if(starts(b+i,"DCLICK=")&&b[i+7]>='1'&&b[i+7]<='3')pref_dclick=(uint8_t)(b[i+7]-'0');
        if(starts(b+i,"CACHE="))pref_cache=(uint8_t)(b[i+6]!='0');
    }
}
/* Case-insensitive file-name match with * and ? (also used for the mask). */
static int wild(const char *p,const char *n)
{
    for(;*p;++p,++n){
        char a=*p,b=*n;
        if(a=='*'){
            while(p[1]=='*')++p;
            if(!p[1])return 1;
            for(;*n;++n)if(wild(p+1,n))return 1;
            return 0;
        }
        if(!b)return 0;
        if(a>='a'&&a<='z')a=(char)(a-32);
        if(b>='a'&&b<='z')b=(char)(b-32);
        if(a!='?'&&a!=b)return 0;
    }
    return !*n;
}

/* ---- window / IPC (same contract as SETTINGS) ------------------------------- */
static void copy_message(gui_message_t *d,const gui_message_t *s)
{unsigned i;for(i=0;i<sizeof(*d);++i)((volatile uint8_t *)d)[i]=((const uint8_t *)s)[i];}
static int pop(gui_message_t *m){if(head==tail)return 0;copy_message(m,&pending[head++%16u]);return 1;}
static int32_t gfx(uint32_t op,uint32_t a,uint32_t b,uint32_t c)
{
    gui_message_t m;
    if(send((uint32_t)gfx_pid,op,a,b,c))return -1;
    for(;;){
        if(receive(&m,1))return -1;
        if(m.sender==(uint32_t)gfx_pid)return (int32_t)m.v[1];
        if(tail-head<16u)copy_message(&pending[tail++%16u],&m);
    }
}
static void add(uint16_t kind,int16_t x,int16_t y,uint16_t w,uint16_t h,uint16_t color,const char *text)
{
    gui_draw_t *d;uint8_t *p;unsigned i;
    if(n>=LIST_MAX)return;
    d=&list[n++];p=(uint8_t *)d;
    for(i=0;i<sizeof(*d);i++)p[i]=0;
    d->kind=kind;d->x=x;d->y=y;d->w=w;d->h=h;d->color=color;d->background=1;
    if(text)copytext(d->text,text,sizeof(d->text));
}
#define BTN_Y 122
#define OK_X ((int)WW-208)
#define CAN_X ((int)WW-104)
#define BTN_W 96
static void button(int x,const char *label)
{
    unsigned l=slen(label);
    add(GUI_FILL,(int16_t)x,BTN_Y,BTN_W,24,1,0);
    add(GUI_BEVEL,(int16_t)x,BTN_Y,BTN_W,24,0,0);
    add(GUI_TEXT,(int16_t)(x+(BTN_W-(int)l*8)/2),BTN_Y+4,0,0,0,label);
}
static void paint(void)
{
    unsigned i;
    n=0;
    add(GUI_FILL,0,0,WW,WH,1,0);
    for(i=0;i<LINES;++i)if(line[i][0]){   /* a draw item holds 31 characters */
        add(GUI_TEXT,12,(int16_t)(8+i*18),0,0,0,line[i]);
        if(slen(line[i])>31u)add(GUI_TEXT,12+31*8,(int16_t)(8+i*18),0,0,0,line[i]+31);
    }
    if(has_input){
        char t[16];
        add(GUI_FILL,12,92,(uint16_t)(14*8),20,1,0);
        add(GUI_FRAME,12,92,(uint16_t)(14*8),20,0,0);
        sput(t,input,"_",sizeof t);
        add(GUI_TEXT,16,94,0,0,0,t);
    }
    if(b_ok)button(OK_X,b_ok);
    if(b_cancel)button(CAN_X,b_cancel);
    (void)gfx(18,(uint32_t)(uintptr_t)list,(uint32_t)n,0);
    dirty=0;
}
static void pump(void);
static void dialog(const char *t,const char *ok,const char *cancel,void (*fn)(void))
{
    copytext(title,t,sizeof title);
    (void)gfx(21,(uint32_t)(uintptr_t)title,0,0);
    b_ok=ok;b_cancel=cancel;on_ok=fn;dirty=1;
}
static void done(const char *msg)       /* final state: message + CLOSE */
{
    unsigned i;
    for(i=1;i<LINES;++i)line[i][0]=0;
    say(LINES-2u,msg,0);
    has_input=0;dialog(title,0,"CLOSE",0);
}

/* ---- the operations ---------------------------------------------------------- */
static int32_t stat_of(const char *p,uint32_t *size,uint32_t *attr)
{
    uint32_t st[2];int32_t r=gui_call(ATOS_CALL_STAT,0,0,(void *)p,st);
    if(r>=0){if(size)*size=st[0];if(attr)*attr=st[1];}
    return r;
}
static int find_entry(const char *dir,const char *name,dent_t *out)
{
    static dent_t e[16];uint32_t skip=0;int32_t r,i;
    for(;;){
        r=gui_call(ATOS_CALL_DIR_PAGE,skip,16u,(void *)dir,e);
        if(r<=0)return 0;
        for(i=0;i<r;++i){
            unsigned k;for(k=0;k<13u&&e[i].name[k]==name[k]&&name[k];++k){}
            if(k<13u&&e[i].name[k]==name[k]){*out=e[i];return 1;}
        }
        skip+=(uint32_t)r;
    }
}
static void fmt_date(char s[20],uint32_t dt)
{
    unsigned y=1980u+((dt>>25)&0x7fu),mo=(dt>>21)&15u,d=(dt>>16)&31u,h=(dt>>11)&31u,mi=(dt>>5)&63u;
    s[0]=(char)('0'+y/1000u);s[1]=(char)('0'+(y/100u)%10u);s[2]=(char)('0'+(y/10u)%10u);s[3]=(char)('0'+y%10u);
    s[4]='-';s[5]=(char)('0'+mo/10u);s[6]=(char)('0'+mo%10u);s[7]='-';s[8]=(char)('0'+d/10u);s[9]=(char)('0'+d%10u);
    s[10]=' ';s[11]=(char)('0'+h/10u);s[12]=(char)('0'+h%10u);s[13]=':';s[14]=(char)('0'+mi/10u);s[15]=(char)('0'+mi%10u);s[16]=0;
}
static void op_info(void)
{
    uint32_t size=0,attr=0;char dir[64],b[44],v[20];dent_t e;
    if(!arg[0]){say(0,"SELECT A FILE IN A FILE WINDOW FIRST",0);dialog("SHOW INFO",0,"CLOSE",0);return;}
    if(stat_of(arg,&size,&attr)<0){say(0,"NOT FOUND: ",arg);dialog("SHOW INFO",0,"CLOSE",0);return;}
    parent_of(dir,arg,sizeof dir);
    say(0,(attr&0x10u)?"FOLDER: ":"FILE:   ",base_of(arg));
    say(1,"IN:     ",dir);
    if(attr&0x10u){
        static dent_t pg[16];uint32_t skip=0,files=0,bytes=0;int32_t r,i;
        for(;;){r=gui_call(ATOS_CALL_DIR_PAGE,skip,16u,(void *)arg,pg);if(r<=0)break;
            for(i=0;i<r;++i){if(pg[i].name[0]=='.')continue;++files;bytes+=pg[i].size;}
            skip+=(uint32_t)r;}
        unum(v,files);sput(b,"ITEMS:  ",v,sizeof b);scat(b,"   BYTES: ",sizeof b);unum(v,bytes);scat(b,v,sizeof b);say(2,b,0);
    }else{unum(v,size);sput(b,"SIZE:   ",v,sizeof b);scat(b," BYTES",sizeof b);say(2,b,0);}
    if(find_entry(dir,base_of(arg),&e)&&e.datetime){fmt_date(v,e.datetime);say(3,"DATE:   ",v);}
    sput(b,"ATTR:   ",(attr&1u)?"READ-ONLY ":"",sizeof b);
    if(attr&2u)scat(b,"HIDDEN ",sizeof b);
    if(attr&4u)scat(b,"SYSTEM ",sizeof b);
    if(attr&0x20u)scat(b,"ARCHIVE",sizeof b);
    if(!(attr&0x27u))scat(b,"-",sizeof b);
    say(4,b,0);
    dialog("SHOW INFO",0,"CLOSE",0);
}
static void do_newdir(void)
{
    char p[64];int32_t r;
    upcase(input);
    if(!valid83(input)){say(2,"NAME: 8 CHARACTERS + . + 3",0);return;}
    join(p,arg,input,sizeof p);
    r=gui_call(ATOS_CALL_MKDIR,0,0,p,0);
    if(r<0){say_rc(2,"CREATE FAILED rc=",r);return;}
    if(is_desk(arg)){desk_add(p,input);desk_notify();}
    desktop_refresh();done("FOLDER CREATED");
}
static void do_rename(void)
{
    char dir[64],p[64];int32_t r;
    upcase(input);
    if(!valid83(input)){say(2,"NAME: 8 CHARACTERS + . + 3",0);return;}
    parent_of(dir,arg,sizeof dir);join(p,dir,input,sizeof p);
    r=gui_call(ATOS_CALL_MOVE,0,0,arg,p);
    if(r<0){say_rc(2,"RENAME FAILED rc=",r);return;}
    if(is_desk(dir)){desk_drop(arg);desk_add(p,input);desk_notify();}
    desktop_refresh();done("RENAMED");
}
static void do_delete(void)
{
    char p[64];unsigned pos=0,ok=0;int32_t r=0;
    while(item_next(&pos,p,sizeof p)){
        r=gui_call(ATOS_CALL_TRASH,0,0,p,0);
        if(r<0){say(1,p,0);say_rc(2,"DELETE FAILED rc=",r);break;}
        desk_drop(p);
        ++ok;
    }
    desk_notify();
    if(ok)desktop_refresh();
    if(r<0){dialog(title,0,"CLOSE",0);return;}
    if(item_count>1u){char v[12];unum(v,ok);say(1,v," ITEMS");}
    done("MOVED TO THE TRASH");
}
/* recursive copy (folders included), depth-limited by the 64-byte paths */
static int32_t copy_tree(const char *src,const char *dst,unsigned depth)
{
    uint32_t attr=0;int32_t r;
    if(stat_of(src,0,&attr)<0)return -33;
    if(!(attr&0x10u))return gui_call(ATOS_CALL_COPY,0,0,(void *)src,(void *)dst);
    if(depth>6u)return -36;
    r=gui_call(ATOS_CALL_MKDIR,0,0,(void *)dst,0);
    if(r<0)return r;
    {dent_t pg[8];uint32_t skip=0;int32_t k;
     for(;;){
         r=gui_call(ATOS_CALL_DIR_PAGE,skip,8u,(void *)src,pg);
         if(r<=0)break;
         for(k=0;k<r;++k){
             char s2[64],d2[64];int32_t rc;
             if(pg[k].name[0]=='.')continue;
             join(s2,src,pg[k].name,sizeof s2);join(d2,dst,pg[k].name,sizeof d2);
             if(slen(s2)>62u||slen(d2)>62u)return -64;
             rc=copy_tree(s2,d2,depth+1u);
             if(rc<0)return rc;
         }
         skip+=(uint32_t)r;
     }}
    return 0;
}
static void op_clip(int cut)
{
    static char b[1604];int32_t r;
    if(!arg[0]){say(0,"SELECT A FILE IN A FILE WINDOW FIRST",0);dialog(cut?"CUT":"COPY",0,"CLOSE",0);return;}
    items_load();
    b[0]=cut?'M':'C';b[1]=0;scat(b,items,sizeof b);
    r=gui_call(ATOS_CALL_SAVE,slen(b),0,(void *)"\\SYSTEM\\CLIP.TXT",b);
    if(r<0){say_rc(0,"CLIPBOARD FAILED rc=",r);dialog(cut?"CUT":"COPY",0,"CLOSE",0);return;}
    say(0,cut?"READY TO MOVE:":"READY TO COPY:",0);
    if(item_count>1u){char v[12];unum(v,item_count);say(1,v," ITEMS");}else say(1,arg,0);
    say(3,"OPEN THE TARGET FOLDER, THEN FILE > PASTE",0);
    dialog(cut?"CUT":"COPY",0,"CLOSE",0);
}
static char clip[1604];
static int paste_go;    /* PASTEGO: close by itself after a successful paste */
static int drop_mode;   /* DROPCOPY/DROPMOVE: the clipboard is not involved */
static void do_paste(void)
{
    char dst[64],src[64];int32_t r=0;unsigned pos=0;
    copytext(items,clip+1,sizeof items);
    say(3,clip[0]=='M'?"MOVING...":"COPYING...",0);paint();
    while(item_next(&pos,src,sizeof src)){
        join(dst,arg,base_of(src),sizeof dst);
        if(clip[0]=='M'){r=gui_call(ATOS_CALL_MOVE,0,0,src,dst);if(r>=0)desk_drop(src);}
        else r=copy_tree(src,dst,0);
        if(r==-3){say(3,"ALREADY EXISTS THERE: ",base_of(src));desktop_refresh();dialog(title,0,"CLOSE",0);return;}
        if(r<0){say(1,src,0);say_rc(3,"FAILED rc=",r);desk_notify();desktop_refresh();dialog(title,0,"CLOSE",0);return;}
        if(is_desk(arg))desk_add(dst,base_of(src));
    }
    desk_notify();
    if(clip[0]=='M'&&!drop_mode)(void)gui_call(ATOS_CALL_SAVE,0,0,(void *)"\\SYSTEM\\CLIP.TXT",(void *)"");
    desktop_refresh();
    if(paste_go){quit=1;return;}
    done(clip[0]=='M'?"MOVED":"COPIED");
}
static void op_paste(void)
{
    int32_t fd,r=0;uint32_t size=0;
    clip[0]=0;
    if(stat_of("\\SYSTEM\\CLIP.TXT",&size,0)>=0&&size>1u&&size<sizeof clip){
        fd=gui_call(ATOS_CALL_OPEN,0,0,(void *)"\\SYSTEM\\CLIP.TXT",0);
        if(fd>=0){r=gui_call(ATOS_CALL_READ,(uint32_t)fd,size,clip,0);(void)gui_call(ATOS_CALL_CLOSE,(uint32_t)fd,0,0,0);}
        clip[r>0?r:0]=0;
    }
    copytext(items,clip[0]?clip+1:"",sizeof items);
    if(!clip[0]||(clip[0]!='C'&&clip[0]!='M')){say(0,"NOTHING TO PASTE - USE FILE > COPY",0);dialog("PASTE",0,"CLOSE",0);return;}
    say(0,clip[0]=='M'?"MOVE:":"COPY:",0);
    {char p1[64];unsigned pos=0,cnt=0;while(item_next(&pos,p1,sizeof p1)){if(!cnt)say(1,p1,0);++cnt;}
     if(cnt>1u){char v[12];unum(v,cnt);say(1,v," ITEMS");}}
    say(2,"INTO: ",arg);
    if(!pref_confirm_copy&&cmd[5]!='G'){dialog("PASTE",0,0,0);do_paste();return;}
    if(cmd[5]=='G'){paste_go=1;dialog("PASTE",0,0,0);do_paste();return;}   /* PASTEGO: context menu, no question */
    dialog("PASTE",clip[0]=='M'?"MOVE":"COPY","CANCEL",do_paste);
}
/* Drag & drop from the desktop: DROP.LST holds one source path per line. */
static void op_drop(void)
{
    int32_t fd,r=0;uint32_t size=0;unsigned i;int move=(cmd[4]=='M');
    clip[0]=0;clip[1]=0;
    if(stat_of("\\SYSTEM\\DROP.LST",&size,0)>=0&&size>0u&&size+2u<sizeof clip){
        fd=gui_call(ATOS_CALL_OPEN,0,0,(void *)"\\SYSTEM\\DROP.LST",0);
        if(fd>=0){r=gui_call(ATOS_CALL_READ,(uint32_t)fd,size,clip+1,0);(void)gui_call(ATOS_CALL_CLOSE,(uint32_t)fd,0,0,0);}
        clip[1+(r>0?r:0)]=0;
    }
    for(i=1;clip[i];++i)if(clip[i]=='\r')clip[i]='\n';
    if(!clip[1]||!arg[0]){say(0,"NOTHING TO DROP",0);dialog("DROP",0,"CLOSE",0);return;}
    clip[0]=move?'M':'C';
    drop_mode=1;paste_go=1;
    copytext(items,clip+1,sizeof items);
    say(0,move?"MOVE:":"COPY:",0);
    {char p1[64];unsigned pos=0,cnt=0;while(item_next(&pos,p1,sizeof p1)){if(!cnt)say(1,p1,0);++cnt;}
     if(cnt>1u){char v[12];unum(v,cnt);say(1,v," ITEMS");}}
    say(2,"INTO: ",arg);
    dialog(move?"MOVE":"COPY",0,0,0);
    do_paste();
}
/* floppy format */
static unsigned fmt_drive;
static void do_format(void)
{
    char b[44],v[8];unsigned t,s;int32_t r=0;int quick=0;
    has_input=0;b_ok=0;b_cancel=0;
    upcase(input);
    for(t=0;t<80u&&!quick;++t){
        for(s=0;s<2u;++s){
            r=gui_call(ATOS_CALL_FLOPPY_FORMAT,0,(fmt_drive<<16)|(t<<8)|s,0,0);
            if(r==-100&&t==0u&&s==0u){quick=1;break;}
            if(r<0)break;
        }
        if(r<0&&!quick)break;
        if(!quick){unum(v,t+1u);sput(b,"FORMATTING TRACK ",v,sizeof b);scat(b," / 80",sizeof b);say(2,b,0);paint();pump();}
    }
    if(r<0&&!quick){
        (void)gui_call(ATOS_CALL_FLOPPY_FORMAT,2,fmt_drive<<16,0,0);
        if(r==-13)done("DISK IS WRITE PROTECTED");else say_rc(3,"FORMAT FAILED rc=",r),dialog(title,0,"CLOSE",0);
        return;
    }
    say(2,"WRITING THE FILE SYSTEM...",0);paint();
    r=gui_call(ATOS_CALL_FLOPPY_FORMAT,1,(fmt_drive<<16)|(2u<<8),input,0);
    {int32_t r2=gui_call(ATOS_CALL_FLOPPY_FORMAT,2,fmt_drive<<16,0,0);   /* + read-back */
     if(r>=0&&r2<0)r=r2;}
    if(r==-13){done("DISK IS WRITE PROTECTED");return;}
    if(r==-20){done("WRITTEN, BUT DOES NOT READ BACK");return;}
    if(r<0){say_rc(3,"FORMAT FAILED rc=",r);dialog(title,0,"CLOSE",0);return;}
    desktop_refresh();
    done(quick?"QUICK FORMAT DONE: 720 KB, EMPTY":"FORMATTED: 720 KB, EMPTY, VERIFIED");
    if(quick)say(1,"TRACK FORMAT NOT POSSIBLE HERE",0),say(2,"(DISK/IMAGE ALREADY FORMATTED)",0);
}
static void op_format(void)
{
    fmt_drive=(arg[0]=='B'||arg[0]=='b')?1u:0u;
    say(0,fmt_drive?"FORMAT THE DISK IN DRIVE B:":"FORMAT THE DISK IN DRIVE A:",0);
    say(1,"720 KB, DOUBLE SIDED. ALL DATA WILL BE LOST.",0);
    say(3,"DISK LABEL (OPTIONAL):",0);
    has_input=1;input[0]=0;input_len=0;
    dialog("FORMAT FLOPPY","FORMAT","CANCEL",do_format);
}
static void op_about(void)
{
    say(0,"ATOS 2.1-BETA2 (2026-11-11)",0);
    say(1,"MEGA ST + 68030 (TF536/PAK68-3) + ET4000",0);
    say(2,"TOS PROGRAMS: EMUTOS 1.4 IN A WINDOW",0);
    say(3,"MENUS IN THE SPIRIT OF EMUDESK",0);
    dialog("ABOUT ATOS",0,"OK",0);
}

/* SHUT DOWN / RESTART (DESK menu).  ATOS writes are write-through and every
   FAT change is a closed transaction, so "prepare" only drops the cache and
   mutes the sound; the final picture then stays on screen with the CPU
   stopped until the power switch or the reset button. */
static int32_t power(uint32_t op){return gui_call(ATOS_CALL_POWER,op,0,0,0);}
static void power_prepare(void)
{
    unsigned i;int32_t h=power(0);
    for(i=0;i<LINES;++i)line[i][0]=0;
    has_input=0;b_ok=0;b_cancel=0;
    if(h!=1)say(3,"NOTE: DISK NOT MARKED CLEAN (FIXDISK)",0);
}
static void settle(void){unsigned t;paint();for(t=0;t<25u;++t)pause_tick();}  /* ~0.5 s: let the screen update */
static void do_shutdown(void)
{
    power_prepare();
    say(0,"IT IS NOW SAFE TO SWITCH OFF",0);
    say(1,"THE COMPUTER (OR PRESS RESET).",0);
    dialog("ATOS IS SHUT DOWN",0,0,0);
    settle();
    (void)power(2);                   /* does not return */
}
static void do_restart(void)
{
    power_prepare();
    say(0,"RESTARTING...",0);
    dialog("RESTART",0,0,0);
    settle();
    (void)power(1);
    done("RESTART IS NOT AVAILABLE HERE");
}
static void op_power(int restart)
{
    say(0,restart?"RESTART THE COMPUTER?":"SHUT DOWN ATOS?",0);
    say(1,"UNSAVED WORK IN OPEN PROGRAMS IS LOST.",0);
    dialog(restart?"RESTART":"SHUT DOWN",restart?"RESTART":"SHUT DOWN","CANCEL",restart?do_restart:do_shutdown);
}

/* SELFTEST: the operations without dialogs, results in \FOTEST\RESULT.TXT
   (automated test of the system calls behind the menu). */
static void selftest(void)
{
    char out[160];int32_t r;uint32_t size=0,attr=0;
    out[0]=0;
#define ST(label,expr) do{char v_[16];r=(expr);scat(out,label,sizeof out);if(r<0){v_[0]='-';unum(v_+1,(uint32_t)-r);}else unum(v_,(uint32_t)r);scat(out,v_,sizeof out);scat(out," ",sizeof out);}while(0)
    ST("MKDIR=",gui_call(ATOS_CALL_MKDIR,0,0,(void *)"\\FOTEST",0));
    ST("COPYTREE=",copy_tree("\\TOS\\HWTEST","\\FOTEST\\HW",0));
    ST("RENAME=",gui_call(ATOS_CALL_MOVE,0,0,(void *)"\\FOTEST\\HW\\HWTEST.TOS",(void *)"\\FOTEST\\HW\\RENAMED.TOS"));
    ST("STAT=",stat_of("\\FOTEST\\HW\\RENAMED.TOS",&size,&attr));
    ST("SIZE=",(int32_t)size);
    ST("COPY=",copy_tree("\\FOTEST\\HW\\TOS.CFG","\\FOTEST\\TOS.CFG",0));
    ST("TRASH=",gui_call(ATOS_CALL_TRASH,0,0,(void *)"\\FOTEST\\HW\\RENAMED.TOS",0));
    ST("GONE=",stat_of("\\FOTEST\\HW\\RENAMED.TOS",0,0));
#undef ST
    scat(out,"\r\n",sizeof out);
    (void)gui_call(ATOS_CALL_SAVE,slen(out),0,(void *)"\\FOTEST\\RESULT.TXT",out);
    quit=1;
}

/* TOS SETTINGS: the switches of TOS.CFG next to a TOS program (they apply to
   every program in that folder).  Click a line or press 1-4 to toggle; SAVE
   writes the file and keeps any other line that was in it. */
#define CFG_N 4u
/* char arrays, not pointer tables: an .APP is position independent and a
   table of pointers would hold link-time addresses */
static const char cfg_key[CFG_N][12]={"FULLSCREEN=","WRITE=","MACHINE=","TTRAM="};
static const char cfg_val[CFG_N][13]={"FULLSCREEN=1","WRITE=1","MACHINE=STE","TTRAM=1"};
static const char cfg_txt[CFG_N][24]={"FULL SCREEN (ST MODE)","MAY WRITE TO ITS FOLDER","STE (NOT ST)","LOAD INTO FAST TT-RAM"};
static char cfg_path[72],cfg_keep[200];
static uint8_t cfg_on[CFG_N],cfg_mode;
static void (*toggle_fn)(unsigned);      /* lines 1..toggle_n: click or key 1-n */
static unsigned toggle_n,search_mode;
static void search_page(void);
static int cfg_starts(const char *l,const char *k){while(*k){if(*l!=*k)return 0;++l;++k;}return 1;}
static void cfg_lines(void)
{
    unsigned i;char b[44];
    for(i=0;i<CFG_N;++i){sput(b,cfg_on[i]?"[X] ":"[ ] ",cfg_txt[i],sizeof b);say(i+1u,b,0);}
}
static void cfg_toggle(unsigned i){if(i<CFG_N){cfg_on[i]=(uint8_t)!cfg_on[i];cfg_lines();}}
static void do_cfg_save(void)
{
    char out[300];unsigned i;int32_t r;
    sput(out,"; TOS.CFG - ATOS TOS SETTINGS\r\n",cfg_keep,sizeof out);
    for(i=0;i<CFG_N;++i)if(cfg_on[i]){scat(out,cfg_val[i],sizeof out);scat(out,"\r\n",sizeof out);}
    r=gui_call(ATOS_CALL_SAVE,slen(out),0,(void *)cfg_path,out);
    cfg_mode=0;toggle_fn=0;
    done(r<0?"COULD NOT SAVE TOS.CFG":"SAVED - APPLIES AT THE NEXT START");
}
static void op_toscfg(void)
{
    uint32_t attr=0;char dir[64],buf[256];int32_t fd,got=0;unsigned i,k;
    if(!arg[0]||stat_of(arg,0,&attr)<0){say(0,"SELECT A TOS PROGRAM FIRST",0);dialog("TOS SETTINGS",0,"CLOSE",0);return;}
    if(attr&0x10u)copytext(dir,arg,sizeof dir);else parent_of(dir,arg,sizeof dir);
    join(cfg_path,dir,"TOS.CFG",sizeof cfg_path);
    cfg_keep[0]=0;
    fd=gui_call(ATOS_CALL_OPEN,0,0,(void *)cfg_path,0);
    if(fd>=0){got=gui_call(ATOS_CALL_READ,(uint32_t)fd,sizeof buf-1u,buf,0);(void)gui_call(ATOS_CALL_CLOSE,(uint32_t)fd,0,0,0);}
    if(got<0)got=0;
    buf[got]=0;
    for(i=0;i<(unsigned)got;){                       /* line by line */
        char l[64];unsigned n2=0,known=0;
        while(i<(unsigned)got&&buf[i]!='\r'&&buf[i]!='\n'){if(n2<63u)l[n2++]=(char)((buf[i]>='a'&&buf[i]<='z')?buf[i]-32:buf[i]);++i;}
        while(i<(unsigned)got&&(buf[i]=='\r'||buf[i]=='\n'))++i;
        l[n2]=0;
        if(!n2||l[0]==';')continue;
        for(k=0;k<CFG_N;++k)if(cfg_starts(l,cfg_key[k])){known=1;
            if(cfg_starts(l,cfg_val[k])||(k!=2u&&l[slen(cfg_key[k])]=='Y'))cfg_on[k]=1;}
        if(!known){scat(cfg_keep,l,sizeof cfg_keep);scat(cfg_keep,"\r\n",sizeof cfg_keep);}
    }
    say(0,"FOLDER: ",dir);
    cfg_lines();
    cfg_mode=1;toggle_fn=cfg_toggle;toggle_n=CFG_N;
    dialog("TOS SETTINGS","SAVE","CANCEL",do_cfg_save);
}

/* SET FILE MASK: which files the file window lists (folders always). */
static void do_mask(void)
{
    char b[20];int32_t r;
    upcase(input);
    if(!input[0])copytext(input,"*.*",sizeof input);
    sput(b,input,"\r\n",sizeof b);
    r=gui_call(ATOS_CALL_SAVE,slen(b),0,(void *)"\\SYSTEM\\FILEMASK.CFG",b);
    if(r<0){say_rc(2,"SAVE FAILED rc=",r);return;}
    desktop_refresh();
    done(input[0]=='*'&&input[1]=='.'&&input[2]=='*'&&!input[3]?"ALL FILES ARE SHOWN":"MASK SET");
}
static void op_mask(void)
{
    char b[20];unsigned k;
    (void)read_file("\\SYSTEM\\FILEMASK.CFG",b,sizeof b);
    for(k=0;b[k]&&b[k]!='\r'&&b[k]!='\n'&&k<12u;++k)input[k]=b[k];
    input[k]=0;if(!k)copytext(input,"*.*",sizeof input);
    input_len=slen(input);has_input=1;
    say(0,"SHOW ONLY FILES MATCHING:",0);
    say(1,"(* AND ? ALLOWED, *.* = ALL)",0);
    dialog("SET FILE MASK","SET","CANCEL",do_mask);
}

/* SEARCH: names matching a pattern below a folder; OPEN shows the hit in the
   desktop's file window (\SYSTEM\GOTO.TXT + message 'FGOT'). */
#define FGOT 0x46474f54u
#define HITS 24u
static char hit[HITS][64];
static unsigned hits,hit_page,hit_sel;
static unsigned search_dirs;
static void search_walk(const char *dir,unsigned depth)
{
    dent_t pg[8];uint32_t skip=0;int32_t r,k;
    if(depth>7u||hits>=HITS)return;
    ++search_dirs;
    for(;;){
        r=gui_call(ATOS_CALL_DIR_PAGE,skip,8u,(void *)dir,pg);
        if(r<=0)break;
        for(k=0;k<r&&hits<HITS;++k){
            char p[64];
            if(pg[k].name[0]=='.')continue;
            join(p,dir,pg[k].name,sizeof p);
            if(slen(p)>62u)continue;
            if(wild(input,pg[k].name))copytext(hit[hits++],p,sizeof hit[0]);
            if(pg[k].attributes&0x10u)search_walk(p,depth+1u);
        }
        skip+=(uint32_t)r;
    }
}
static void search_show(void)
{
    unsigned i;char b[44],v[12];
    unum(v,hits);sput(b,"FOUND: ",v,sizeof b);
    if(hits>4u)scat(b,"   N = MORE",sizeof b);
    say(0,b,0);
    for(i=0;i<4u;++i){
        unsigned h=hit_page*4u+i;
        if(h<hits){sput(b,h==hit_sel?"> ":"  ",hit[h],sizeof b);say(i+1u,b,0);}
        else line[i+1u][0]=0;
    }
    dirty=1;
}
static void search_pick(unsigned i){if(hit_page*4u+i<hits){hit_sel=hit_page*4u+i;search_show();}}
static void search_page(void){if(hits>4u){hit_page=(hit_page+1u)*4u<hits?hit_page+1u:0u;search_show();}}
static void do_open_hit(void)
{
    int32_t pid;
    if(hit_sel>=hits)return;
    (void)gui_call(ATOS_CALL_SAVE,slen(hit[hit_sel]),0,(void *)"\\SYSTEM\\GOTO.TXT",hit[hit_sel]);
    pid=lookup("SYSTEM.DESK");
    if(pid>0)(void)send((uint32_t)pid,FGOT,0,0,0);
    quit=1;
}
static void do_search(void)
{
    char dir[64];
    upcase(input);
    if(!input[0])return;
    copytext(dir,arg[0]?arg:"\\",sizeof dir);
    hits=0;hit_page=0;hit_sel=0;search_dirs=0;has_input=0;
    say(0,"SEARCHING...",0);say(1,dir,0);paint();
    search_walk(dir,0);
    if(!hits){say(1,"NOTHING FOUND IN ",dir);line[2][0]=0;done("NO FILE MATCHES");return;}
    search_mode=1;toggle_fn=search_pick;toggle_n=4;
    search_show();
    dialog("SEARCH","OPEN","CLOSE",do_open_hit);
}
static void op_search(void)
{
    say(0,"FIND FILES NAMED (* AND ? ALLOWED):",0);
    say(1,"IN: ",arg[0]?arg:"\\");
    copytext(input,"*.PRG",sizeof input);input_len=slen(input);has_input=1;
    dialog("SEARCH","FIND","CANCEL",do_search);
}

/* INSTALL APPLICATION: double-clicking a file of this type opens it with the
   selected ATOS program (\SYSTEM\ASSOC.CFG "EXT=program", read by the kernel's
   "open with").  "-EXT" removes the type. */
static void do_instapp(void)
{
    static char b[600],out[640];
    char ext[5];unsigned k,i,rm=0;int32_t r;
    upcase(input);
    i=0;if(input[0]=='-'){rm=1;i=1;}
    for(k=0;input[i]&&input[i]!='.'&&k<3u;++i)ext[k++]=input[i];
    ext[k]=0;
    if(!k||input[i]){say(3,"TYPE: 1-3 LETTERS, E.G. TXT",0);return;}
    (void)read_file("\\SYSTEM\\ASSOC.CFG",b,sizeof b);
    out[0]=0;
    for(i=0;b[i];){                       /* keep every other type */
        char l[80];unsigned n2=0;
        while(b[i]&&b[i]!='\n'&&b[i]!='\r'){if(n2<79u)l[n2++]=b[i];++i;}
        while(b[i]=='\n'||b[i]=='\r')++i;
        l[n2]=0;
        if(!n2||(starts(l,ext)&&l[k]=='='))continue;
        scat(out,l,sizeof out);scat(out,"\r\n",sizeof out);
    }
    if(!rm){scat(out,ext,sizeof out);scat(out,"=",sizeof out);scat(out,arg,sizeof out);scat(out,"\r\n",sizeof out);}
    r=gui_call(ATOS_CALL_SAVE,slen(out),0,(void *)"\\SYSTEM\\ASSOC.CFG",out);
    if(r<0){say_rc(3,"SAVE FAILED rc=",r);return;}
    sput(b,rm?"REMOVED: *.":"INSTALLED: *.",ext,sizeof b);
    done(b);
}
static void op_instapp(void)
{
    const char *b=base_of(arg);unsigned k=slen(b);
    if(!arg[0]||k<5u||!starts(b+k-4u,".APP")){
        say(0,"SELECT AN ATOS PROGRAM (.APP) FIRST",0);
        say(1,"IT WILL OPEN FILES OF ONE TYPE",0);
        dialog("INSTALL APPLICATION",0,"CLOSE",0);return;}
    say(0,"PROGRAM: ",b);
    say(1,"OPENS FILES OF TYPE (-TXT REMOVES):",0);
    copytext(input,"TXT",sizeof input);input_len=slen(input);has_input=1;
    dialog("INSTALL APPLICATION","INSTALL","CANCEL",do_instapp);
}

/* SET PREFERENCES */
static void prefs_lines(void)
{
    static const char sp[3][8]={"SLOW","NORMAL","FAST"};
    char b[44];
    sput(b,pref_confirm_del?"[X] ":"[ ] ","CONFIRM DELETE",sizeof b);say(1,b,0);
    sput(b,pref_confirm_copy?"[X] ":"[ ] ","CONFIRM COPY AND MOVE",sizeof b);say(2,b,0);
    sput(b,"    DOUBLE-CLICK: ",sp[pref_dclick-1u],sizeof b);say(3,b,0);
}
static void prefs_toggle(unsigned i)
{
    if(i==0u)pref_confirm_del=(uint8_t)!pref_confirm_del;
    else if(i==1u)pref_confirm_copy=(uint8_t)!pref_confirm_copy;
    else if(i==2u)pref_dclick=(uint8_t)(pref_dclick%3u+1u);
    prefs_lines();
}
static void do_prefs(void)
{
    char b[80];int32_t r;
    sput(b,"CONFIRMDEL=",pref_confirm_del?"1\r\n":"0\r\n",sizeof b);
    scat(b,"CONFIRMCOPY=",sizeof b);scat(b,pref_confirm_copy?"1\r\n":"0\r\n",sizeof b);
    scat(b,"DCLICK=",sizeof b);{char d[2];d[0]=(char)('0'+pref_dclick);d[1]=0;scat(b,d,sizeof b);}scat(b,"\r\n",sizeof b);
    scat(b,"CACHE=",sizeof b);scat(b,pref_cache?"1\r\n":"0\r\n",sizeof b);
    r=gui_call(ATOS_CALL_SAVE,slen(b),0,(void *)"\\SYSTEM\\PREFS.CFG",b);
    toggle_fn=0;
    desktop_refresh();
    done(r<0?"COULD NOT SAVE PREFS.CFG":"PREFERENCES SAVED");
}
static void op_prefs(void)
{
    say(0,"CLICK A LINE OR PRESS 1-3:",0);
    prefs_lines();
    toggle_fn=prefs_toggle;toggle_n=3;
    dialog("PREFERENCES","SAVE","CANCEL",do_prefs);
}

/* CACHE (EmuDesk OPTIONS > Cache): the 68030 instruction cache.  The choice
   is kept in PREFS.CFG (CACHE=) and applied again by the desktop at start. */
static void cache_line(void)
{
    char b[44];
    sput(b,pref_cache?"[X] ":"[ ] ","68030 INSTRUCTION CACHE",sizeof b);say(1,b,0);
}
static void cache_toggle(unsigned i){(void)i;pref_cache=(uint8_t)!pref_cache;cache_line();}
static void do_cache(void)
{
    int32_t r=gui_call(ATOS_CALL_CACHE,pref_cache?1u:2u,0,0,0);
    toggle_fn=0;
    if(r<0){done("NO 68020/030 CACHE ON THIS CPU");return;}
    do_prefs();
    say(2,r?"CACHE IS ON":"CACHE IS OFF (SLOWER)",0);
}
static void op_cache(void)
{
    int32_t r=gui_call(ATOS_CALL_CACHE,0,0,0,0);
    if(r<0){say(0,"THIS CPU HAS NO 68020/030 CACHE",0);dialog("CACHE",0,"CLOSE",0);return;}
    pref_cache=(uint8_t)(r!=0);
    say(0,"CLICK THE LINE OR PRESS 1:",0);
    cache_line();
    say(3,"OFF ONLY FOR PROGRAMS THAT NEED IT",0);
    toggle_fn=cache_toggle;toggle_n=1;
    dialog("CACHE","SET","CANCEL",do_cache);
}
/* EJECT FLOPPY: an ST drive has no eject motor; this tells ATOS that the
   disk may change (the block cache is dropped), as EmuDesk does. */
static void op_eject(void)
{
    (void)gui_call(ATOS_CALL_CACHE,3u,0,0,0);
    say(0,"YOU CAN TAKE THE FLOPPY OUT NOW.",0);
    say(1,"A NEW DISK IS READ FROM SCRATCH.",0);
    desktop_refresh();
    dialog("EJECT FLOPPY",0,"CLOSE",0);
}

/* ---- input -------------------------------------------------------------------- */
static void cancel(void){quit=1;}
static void press_ok(void){if(on_ok)on_ok();else quit=1;}
static void event(const gui_message_t *m)
{
    if(m->sender)return;
    if(m->v[0]==WCLS){quit=1;return;}
    if(m->v[0]==WMOV){wx=(int16_t)(m->v[1]>>16);wy=(int16_t)m->v[1];return;}
    if(m->v[0]==KKEY&&((m->v[1]>>24)&255u)==1u){
        unsigned scan=m->v[1]&127u,ch=m->v[2]&255u;
        if((uint32_t)(hires()-t_start)<4915u)return;   /* the Enter that opened us */
        if(scan==1u){cancel();return;}
        if(scan==0x1cu||ch==13u){if(b_ok)press_ok();else quit=1;return;}
        if(toggle_fn&&ch>='1'&&ch<'1'+toggle_n){toggle_fn(ch-'1');return;}
        if(search_mode&&(ch=='N'||ch=='n')){search_page();return;}
        if(has_input){
            if((scan==0x0eu||ch==8u)&&input_len){input[--input_len]=0;dirty=1;}
            else if(ch>32u&&ch<127u&&input_len<12u){input[input_len++]=(char)ch;input[input_len]=0;dirty=1;}
        }
        return;
    }
    if(m->v[0]==KMOU){
        int x=(int16_t)(m->v[1]>>16)-wx,y=(int16_t)m->v[1]-wy-16;
        unsigned left=(m->v[2]>>24)&1u,press=left&&!prev_left;prev_left=left;
        if(press&&toggle_fn&&y>=8+18&&y<8+18*(1+(int)toggle_n)){toggle_fn((unsigned)(y-8-18)/18u);return;}
        if(!press||y<BTN_Y||y>=BTN_Y+24)return;
        if(b_ok&&x>=OK_X&&x<OK_X+BTN_W)press_ok();
        else if(b_cancel&&x>=CAN_X&&x<CAN_X+BTN_W){if(b_ok)cancel();else quit=1;}
    }
}
static void pump(void)
{
    gui_message_t m;unsigned budget=0;
    while(budget++<16u&&(pop(&m)||receive(&m,0)==0))event(&m);
}

int app_main(void)
{
    char args[64];unsigned i=0,k;int32_t g;
    t_start=hires();
    gfx_pid=lookup("SYSTEM.GFX");if(gfx_pid<0)return 1;
    my_pid=(uint32_t)gui_call(ATOS_CALL_GETPID,0,0,0,0);
    list=(gui_draw_t *)(uintptr_t)(uint32_t)gui_call(ATOS_CALL_ALLOC,LIST_MAX*sizeof(*list),1,0,0);
    if((int32_t)(uintptr_t)list<=0)return 1;
    zero(args,sizeof args);
    (void)gui_call(ATOS_CALL_ARGS,sizeof(args)-1,0,args,0);
    for(k=0;args[i]&&args[i]!=' '&&k+1u<sizeof cmd;++i)cmd[k++]=args[i];
    cmd[k]=0;
    while(args[i]==' ')++i;
    for(k=0;args[i]&&k+1u<sizeof arg;++i)arg[k++]=args[i];
    arg[k]=0;
    while(k&&arg[k-1u]==' ')arg[--k]=0;
    g=gfx(30,0,0,0);
    if(g>0){wx=((int)((uint32_t)g>>16)-(int)WW)/2;wy=((int)(uint16_t)g-(int)WH-16)/3;if(wy<24)wy=24;}
    if(gfx(20,((uint32_t)(uint16_t)wx<<16)|(uint16_t)wy,(WW<<16)|(WH+16),0)<0)return 2;
    upcase(cmd);
    prefs_load();
    if(cmd[0]=='S'&&cmd[1]=='H')op_power(0);              /* SHUTDOWN */
    else if(cmd[0]=='R'&&cmd[1]=='E'&&cmd[2]=='S')op_power(1);   /* RESTART (not RENAME) */
    else if(cmd[0]=='I'&&cmd[2]=='S')op_instapp();          /* INSTAPP (not INFO) */
    else if(cmd[0]=='I')op_info();
    else if(cmd[0]=='T')op_toscfg();
    else if(cmd[0]=='M')op_mask();
    else if(cmd[0]=='Q')op_search();                        /* QUERY = SEARCH */
    else if(cmd[0]=='P'&&cmd[1]=='R')op_prefs();
    else if(cmd[0]=='C'&&cmd[1]=='A')op_cache();
    else if(cmd[0]=='E'&&cmd[1]=='J')op_eject();
    else if(cmd[0]=='N'){
        if(is_desk(arg))say(0,"NEW FOLDER ON THE DESKTOP",0);
        else say(0,"NEW FOLDER IN: ",arg[0]?arg:"\\");
        if(!arg[0])copytext(arg,"\\",sizeof arg);
        say(1,"NAME:",0);has_input=1;copytext(input,"NEWFOLD",sizeof input);input_len=slen(input);
        dialog("NEW FOLDER","CREATE","CANCEL",do_newdir);
    }else if(cmd[0]=='R'){
        if(!arg[0]){say(0,"SELECT A FILE IN A FILE WINDOW FIRST",0);dialog("RENAME",0,"CLOSE",0);}
        else{say(0,"RENAME: ",base_of(arg));say(1,"NEW NAME:",0);has_input=1;
             copytext(input,base_of(arg),sizeof input);input_len=slen(input);
             dialog("RENAME","RENAME","CANCEL",do_rename);}
    }else if(cmd[0]=='C'&&cmd[1]=='O')op_clip(0);
    else if(cmd[0]=='C'&&cmd[1]=='U')op_clip(1);
    else if(cmd[0]=='P')op_paste();
    else if(cmd[0]=='D'&&cmd[1]=='R')op_drop();              /* DROPCOPY / DROPMOVE */
    else if(cmd[0]=='D'){
        if(!arg[0]){say(0,"SELECT A FILE IN A FILE WINDOW FIRST",0);dialog("DELETE",0,"CLOSE",0);}
        else{
            items_load();
            say(0,"MOVE TO THE TRASH?",0);
            if(item_count>1u){char v[12];unum(v,item_count);say(1,v," ITEMS");}else say(1,arg,0);
            if(!pref_confirm_del){dialog("DELETE",0,0,0);do_delete();}
            else dialog("DELETE","DELETE","CANCEL",do_delete);}
    }else if(cmd[0]=='F')op_format();
    else if(cmd[0]=='S'){selftest();return 0;}
    else op_about();
    paint();
    (void)gfx(32,0,0,my_pid);
    while(!quit){
        pump();
        if(quit)break;
        if(dirty)paint();
        pause_tick();
    }
    (void)gfx(20,0,0,0);
    (void)gui_call(ATOS_CALL_FREE,0,0,list,0);
    return 0;
}
