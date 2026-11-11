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
 *   DELETE <path>         move to the trash, after a confirmation
 *   FORMAT <A|B>          format a floppy (ATOS_CALL_FLOPPY_FORMAT)
 *   TOSCFG <path>         switches of TOS.CFG in the program's folder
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
    desktop_refresh();done("RENAMED");
}
static void do_delete(void)
{
    int32_t r=gui_call(ATOS_CALL_TRASH,0,0,arg,0);
    if(r<0){say_rc(2,"DELETE FAILED rc=",r);dialog(title,0,"CLOSE",0);return;}
    desktop_refresh();done("MOVED TO THE TRASH");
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
    char b[66];int32_t r;
    if(!arg[0]){say(0,"SELECT A FILE IN A FILE WINDOW FIRST",0);dialog(cut?"CUT":"COPY",0,"CLOSE",0);return;}
    b[0]=cut?'M':'C';b[1]=0;scat(b,arg,sizeof b);
    r=gui_call(ATOS_CALL_SAVE,slen(b),0,(void *)"\\SYSTEM\\CLIP.TXT",b);
    if(r<0){say_rc(0,"CLIPBOARD FAILED rc=",r);dialog(cut?"CUT":"COPY",0,"CLOSE",0);return;}
    say(0,cut?"READY TO MOVE:":"READY TO COPY:",0);say(1,arg,0);
    say(3,"OPEN THE TARGET FOLDER, THEN FILE > PASTE",0);
    dialog(cut?"CUT":"COPY",0,"CLOSE",0);
}
static char clip[66];
static int paste_go;    /* PASTEGO: close by itself after a successful paste */
static void do_paste(void)
{
    char dst[64];int32_t r;
    join(dst,arg,base_of(clip+1),sizeof dst);
    say(3,clip[0]=='M'?"MOVING...":"COPYING...",0);paint();
    if(clip[0]=='M')r=gui_call(ATOS_CALL_MOVE,0,0,clip+1,dst);
    else r=copy_tree(clip+1,dst,0);
    if(r==-3){say(3,"ALREADY EXISTS THERE: ",base_of(clip+1));dialog(title,0,"CLOSE",0);return;}
    if(r<0){say_rc(3,"FAILED rc=",r);dialog(title,0,"CLOSE",0);return;}
    if(clip[0]=='M')(void)gui_call(ATOS_CALL_SAVE,0,0,(void *)"\\SYSTEM\\CLIP.TXT",(void *)"");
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
    if(!clip[0]||(clip[0]!='C'&&clip[0]!='M')){say(0,"NOTHING TO PASTE - USE FILE > COPY",0);dialog("PASTE",0,"CLOSE",0);return;}
    say(0,clip[0]=='M'?"MOVE:":"COPY:",0);say(1,clip+1,0);
    say(2,"INTO: ",arg);
    if(cmd[5]=='G'){paste_go=1;dialog("PASTE",0,0,0);do_paste();return;}   /* PASTEGO: context menu, no question */
    dialog("PASTE",clip[0]=='M'?"MOVE":"COPY","CANCEL",do_paste);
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
    say(0,"ATOS 2.1-BETA1 (2026-11-10)",0);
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
    cfg_mode=0;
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
    cfg_mode=1;
    dialog("TOS SETTINGS","SAVE","CANCEL",do_cfg_save);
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
        if(cfg_mode&&ch>='1'&&ch<'1'+CFG_N){cfg_toggle(ch-'1');return;}
        if(has_input){
            if((scan==0x0eu||ch==8u)&&input_len){input[--input_len]=0;dirty=1;}
            else if(ch>32u&&ch<127u&&input_len<12u){input[input_len++]=(char)ch;input[input_len]=0;dirty=1;}
        }
        return;
    }
    if(m->v[0]==KMOU){
        int x=(int16_t)(m->v[1]>>16)-wx,y=(int16_t)m->v[1]-wy-16;
        unsigned left=(m->v[2]>>24)&1u,press=left&&!prev_left;prev_left=left;
        if(press&&cfg_mode&&y>=8+18&&y<8+18*(1+(int)CFG_N)){cfg_toggle((unsigned)(y-8-18)/18u);return;}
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
    if(cmd[0]=='S'&&cmd[1]=='H')op_power(0);              /* SHUTDOWN */
    else if(cmd[0]=='R'&&cmd[1]=='E'&&cmd[2]=='S')op_power(1);   /* RESTART (not RENAME) */
    else if(cmd[0]=='I')op_info();
    else if(cmd[0]=='T')op_toscfg();
    else if(cmd[0]=='N'){
        say(0,"NEW FOLDER IN: ",arg[0]?arg:"\\");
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
    else if(cmd[0]=='D'){
        if(!arg[0]){say(0,"SELECT A FILE IN A FILE WINDOW FIRST",0);dialog("DELETE",0,"CLOSE",0);}
        else{say(0,"MOVE TO THE TRASH?",0);say(1,arg,0);dialog("DELETE","DELETE","CANCEL",do_delete);}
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
