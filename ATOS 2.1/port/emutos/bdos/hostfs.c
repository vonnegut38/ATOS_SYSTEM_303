/*
 * hostfs.c - drive H: of the windowed TOS world: a directory of the ATOS volume
 *
 * The world never mounts the ATOS volume at sector level (two FAT drivers on
 * one partition would corrupt it).  Instead GEMDOS calls that name drive H:
 * are answered here through the host table (atos_host->fs), at file level, by
 * ATOS's own FAT code.  The hooks sit at the top of the x* functions of BDOS,
 * so Pexec (xopen/xread/xlseek/xclose) loads programs from H: too.
 *
 * Handles are HOSTFS_FH0 + host slot.  Writes are decided by the host: only
 * a folder whose TOS.CFG says WRITE=1 accepts them, everything else gets
 * EACCDN, exactly like a write-protected disk.
 *
 * Copyright (C) 2026 The ATOS project.  GPL-2.0-or-later, like EmuTOS.
 */
#ifdef ATOS_KLOG
#define ENABLE_KDEBUG
#endif
#include "emutos.h"
#ifdef MACHINE_ATOS_WINDOW
#include "atos.h"
#include "fs.h"
#include "gemerror.h"
#include "bdosstub.h"
#include "string.h"
#include "hostfs.h"

#define HOSTFS_MAXPATH 128

static char cwd[HOSTFS_MAXPATH] = "\\";      /* current directory on H: */

int hostfs_present(void)
{
    return atos_host->fs != NULL;
}

static int up(int c)
{
    return (c >= 'a' && c <= 'z') ? c - 'a' + 'A' : c;
}

/* Does 'name' refer to H:?  Explicit "H:" or no drive while H: is current. */
static int on_hostfs(const char *name)
{
    if (!hostfs_present() || !name)
        return 0;
    if (name[0] && name[1] == ':')
        return up(name[0]) == 'A' + HOSTFS_DRIVE;
    return run->p_curdrv == HOSTFS_DRIVE;
}

/*
 * Make an absolute, upper-case path inside H: from 'name' (with or without
 * drive, relative to cwd).  "." is dropped, ".." goes up but never above the
 * root of the drive.  Returns 0 or EPTHNF.
 */
static int hpath(const char *name, char *out)
{
    char tmp[HOSTFS_MAXPATH * 2];
    int n = 0, i;
    const char *p;

    if (name[0] && name[1] == ':')
        name += 2;
    if (name[0] == '\\') {
        tmp[0] = 0;
    } else {
        strcpy(tmp, cwd);
    }
    n = strlen(tmp);
    if (n == 0 || tmp[n - 1] != '\\')
        tmp[n++] = '\\';
    for (p = name; *p && n < (int)sizeof tmp - 1; ++p)
        tmp[n++] = (char)up(*p);
    tmp[n] = 0;

    /* normalise components */
    n = 0;
    out[n++] = '\\';
    for (p = tmp; *p; ) {
        const char *c;
        int len;
        while (*p == '\\') ++p;
        if (!*p) break;
        c = p;
        while (*p && *p != '\\') ++p;
        len = (int)(p - c);
        if (len == 1 && c[0] == '.')
            continue;
        if (len == 2 && c[0] == '.' && c[1] == '.') {
            if (n > 1) {                     /* drop last component */
                --n;
                while (n > 1 && out[n - 1] != '\\') --n;
                if (n > 1) --n;              /* the separator */
                if (n == 0) n = 1;
            }
            continue;
        }
        if (n > 1) out[n++] = '\\';
        if (n + len >= HOSTFS_MAXPATH)
            return (int)EPTHNF;
        for (i = 0; i < len; ++i)
            out[n++] = c[i];
    }
    out[n] = 0;
    return 0;
}

int hostfs_owns(const char *name)
{
    return on_hostfs(name);
}

static LONG fs(ULONG op, ULONG a, ULONG b, ULONG c, ULONG d)
{
    return atos_host->fs(op, a, b, c, d);
}

/* ---- files -------------------------------------------------------------- */

int hostfs_is_handle(int h)
{
    return h >= HOSTFS_FH0 && h < HOSTFS_FH0 + HOSTFS_FILES;
}

int hostfs_open(const char *name, int mode, long *rc)
{
    char p[HOSTFS_MAXPATH];
    LONG r;

    if (!on_hostfs(name))
        return 0;
    if (hpath(name, p)) { *rc = EPTHNF; return 1; }
    r = fs(ATOS_FS_OPEN, (ULONG)p, (ULONG)(mode & 3), 0, 0);
    KDEBUG(("hostfs_open(%s -> %s, %d) = %ld\n", name, p, mode, (long)r));
    *rc = (r < 0) ? r : (long)(HOSTFS_FH0 + r);
    return 1;
}

int hostfs_create(const char *name, long *rc)
{
    char p[HOSTFS_MAXPATH];
    LONG r;

    if (!on_hostfs(name))
        return 0;
    if (hpath(name, p)) { *rc = EPTHNF; return 1; }
    r = fs(ATOS_FS_CREATE, (ULONG)p, 0, 0, 0);
    KDEBUG(("hostfs_create(%s -> %s) = %ld\n", name, p, (long)r));
    *rc = (r < 0) ? r : (long)(HOSTFS_FH0 + r);
    return 1;
}

long hostfs_write(int h, long len, void *buf)
{
    if (len < 0)
        return ERANGE;
    return fs(ATOS_FS_WRITE, (ULONG)(h - HOSTFS_FH0), (ULONG)buf, (ULONG)len, 0);
}

long hostfs_read(int h, long len, void *buf)
{
    return fs(ATOS_FS_READ, (ULONG)(h - HOSTFS_FH0), (ULONG)buf, (ULONG)len, 0);
}

long hostfs_lseek(long n, int h, int whence)
{
    return fs(ATOS_FS_SEEK, (ULONG)(h - HOSTFS_FH0), (ULONG)n, (ULONG)whence, 0);
}

long hostfs_close(int h)
{
    return fs(ATOS_FS_CLOSE, (ULONG)(h - HOSTFS_FH0), 0, 0, 0);
}

/* ---- directory search (Fsfirst / Fsnext) -------------------------------- */

/* The DTA keeps the search: dt_offset_drive = HOSTFS_DTA_MAGIC | index,
   dt_name = the 8.3 pattern, dt_attr = attributes; the directory itself goes
   into a small table indexed by DTA address. */
#define HOSTFS_DTA_MAGIC 0x48000000L
#define HOSTFS_SEARCHES  8
static struct { DTAINFO *dta; char dir[HOSTFS_MAXPATH]; char pat[14]; } srch[HOSTFS_SEARCHES];
static UWORD srch_next;

static int wild_match(const char *pat, const char *name)
{
    /* GEMDOS semantics on 8.3 names: '*' matches the rest of base or ext,
       '?' one character; "*.*" matches names without extension too. */
    char pb[9], pe[4], nb[9], ne[4];
    int i, j;
    for (j = 0; j < 2; ++j) {
        const char *s = j ? name : pat;
        char *b = j ? nb : pb, *e = j ? ne : pe;
        int k = 0;
        while (*s && *s != '.' && k < 8) b[k++] = (char)up(*s++);
        b[k] = 0;
        while (*s && *s != '.') ++s;
        k = 0;
        if (*s == '.') { ++s; while (*s && k < 3) e[k++] = (char)up(*s++); }
        e[k] = 0;
    }
    for (j = 0; j < 2; ++j) {
        const char *p = j ? pe : pb, *n = j ? ne : nb;
        int max = j ? 3 : 8;
        for (i = 0; i < max; ++i) {
            if (p[i] == '*') break;
            if (p[i] == 0) { if (n[i] != 0) return 0; break; }
            if (n[i] == 0) { if (p[i] != '?') return 0; continue; }
            if (p[i] != '?' && p[i] != n[i]) return 0;
        }
    }
    return 1;
}

static long fill_next(DTAINFO *dt, int slot)
{
    atos_fs_entry_t e;
    long idx = dt->dt_offset_drive & 0x00FFFFFFL;

    for (;;) {
        if (fs(ATOS_FS_LIST, (ULONG)srch[slot].dir, (ULONG)idx, (ULONG)&e, 0) < 0) {
            dt->dt_offset_drive = -1L;
            return ENMFIL;
        }
        ++idx;
        if ((e.attr & FA_VOL) || ((e.attr & (FA_SUBDIR | FA_SYSTEM | FA_HIDDEN)) & ~dt->dt_attr))
            continue;
        if (!wild_match(srch[slot].pat, e.name))
            continue;
        dt->dt_offset_drive = HOSTFS_DTA_MAGIC | idx;
        dt->dt_fattr = (char)e.attr;
        dt->dt_td.time = (UWORD)(e.datetime & 0xFFFF);
        dt->dt_td.date = (UWORD)(e.datetime >> 16);
        dt->dt_fileln = (long)e.size;
        strcpy(dt->dt_fname, e.name);
        return E_OK;
    }
}

int hostfs_sfirst(const char *name, int att, long *rc)
{
    char p[HOSTFS_MAXPATH];
    DTAINFO *dt = (DTAINFO *)run->p_xdta;
    char *last;
    int slot, i;

    if (!on_hostfs(name))
        return 0;
    if (hpath(name, p)) { *rc = EPTHNF; return 1; }
    last = p + strlen(p);
    while (last > p && last[-1] != '\\') --last;
    {   char pat[14];                   /* 8.3 pattern: up to 12 characters */
        for (i = 0; i < 13 && last[i]; ++i) pat[i] = last[i];
        pat[i] = 0;
        for (slot = 0; slot < HOSTFS_SEARCHES; ++slot)
            if (srch[slot].dta == dt) break;
        if (slot == HOSTFS_SEARCHES)
            slot = srch_next++ % HOSTFS_SEARCHES;
        strcpy(srch[slot].pat, pat);
        for (i = 0; i < 11 && pat[i]; ++i) dt->dt_name[i] = pat[i];
        dt->dt_name[i] = 0;
    }
    if (last > p + 1) last[-1] = 0; else last[0] = 0;   /* p = directory */
    if (!p[0]) strcpy(p, "\\");
    srch[slot].dta = dt;
    strcpy(srch[slot].dir, p);
    dt->dt_attr = (char)att;
    if (att == FA_VOL) {                /* volume label search: H: has none */
        dt->dt_offset_drive = -1L;
        *rc = EFILNF;
        return 1;
    }
    dt->dt_offset_drive = HOSTFS_DTA_MAGIC;
    dt->dt_cloffset = (UWORD)slot;
    *rc = fill_next(dt, slot);
    if (*rc == ENMFIL) *rc = EFILNF;
    KDEBUG(("hostfs_sfirst(%s dir=%s pat=%s att=%x) = %ld\n", name, p, srch[slot].pat, att, *rc));
    return 1;
}

int hostfs_snext(long *rc)
{
    DTAINFO *dt = (DTAINFO *)run->p_xdta;
    int slot;

    if (!hostfs_present() || (dt->dt_offset_drive & 0xFF000000L) != HOSTFS_DTA_MAGIC)
        return 0;
    slot = dt->dt_cloffset;
    if (slot >= HOSTFS_SEARCHES || srch[slot].dta != dt) { *rc = ENMFIL; return 1; }
    *rc = fill_next(dt, slot);
    return 1;
}

/* ---- current directory, drive --------------------------------------------- */

int hostfs_chdir(const char *name, long *rc)
{
    char p[HOSTFS_MAXPATH];
    atos_fs_entry_t e;

    if (!on_hostfs(name))
        return 0;
    if (hpath(name, p)) { *rc = EPTHNF; return 1; }
    if (strcmp(p, "\\") && (fs(ATOS_FS_STAT, (ULONG)p, 0, (ULONG)&e, 0) < 0 || !(e.attr & FA_SUBDIR))) {
        *rc = EPTHNF;
        return 1;
    }
    strcpy(cwd, p);
    *rc = E_OK;
    KDEBUG(("hostfs_chdir(%s) -> %s\n", name, cwd));
    return 1;
}

int hostfs_getdir(char *buf, int drv, long *rc)
{
    int d = (drv == 0) ? run->p_curdrv : drv - 1;
    if (!hostfs_present() || d != HOSTFS_DRIVE)
        return 0;
    strcpy(buf, strcmp(cwd, "\\") ? cwd : "");   /* GEMDOS: no leading root for "\" */
    *rc = E_OK;
    return 1;
}

int hostfs_getfree(long *buf, int drv, long *rc)
{
    ULONG v[4];
    int d = (drv == 0) ? run->p_curdrv : drv - 1;
    if (!hostfs_present() || d != HOSTFS_DRIVE)
        return 0;
    if (fs(ATOS_FS_FREE, 0, 0, (ULONG)v, 0) < 0) { *rc = EDRIVE; return 1; }
    buf[0] = (long)v[0]; buf[1] = (long)v[1]; buf[2] = (long)v[2]; buf[3] = (long)v[3];
    *rc = E_OK;
    return 1;
}

/* Fattrib (get only), Fdelete, Dcreate, Ddelete, Frename: read only for now. */
int hostfs_chmod(const char *name, int wrt, long *rc)
{
    char p[HOSTFS_MAXPATH];
    atos_fs_entry_t e;
    if (!on_hostfs(name))
        return 0;
    if (wrt) { *rc = EACCDN; return 1; }
    if (hpath(name, p) || fs(ATOS_FS_STAT, (ULONG)p, 0, (ULONG)&e, 0) < 0) { *rc = EFILNF; return 1; }
    *rc = (long)(e.attr & 0xFF);
    return 1;
}

/* Fdelete / Dcreate / Ddelete: op = ATOS_FS_DELETE, _MKDIR, _RMDIR. */
int hostfs_write_op(const char *name, int op, long *rc)
{
    char p[HOSTFS_MAXPATH];
    if (!on_hostfs(name))
        return 0;
    if (hpath(name, p)) { *rc = EPTHNF; return 1; }
    *rc = fs((ULONG)op, (ULONG)p, 0, 0, 0);
    KDEBUG(("hostfs op %d (%s) = %ld\n", op, p, *rc));
    return 1;
}

/* Frename inside H: only; one side on H: and the other elsewhere = ENSAME. */
int hostfs_rename(const char *p1, const char *p2, long *rc)
{
    char a[HOSTFS_MAXPATH], b[HOSTFS_MAXPATH];
    int h1 = on_hostfs(p1), h2 = on_hostfs(p2);
    if (!h1 && !h2)
        return 0;
    if (h1 != h2) { *rc = ENSAME; return 1; }
    if (hpath(p1, a) || hpath(p2, b)) { *rc = EPTHNF; return 1; }
    *rc = fs(ATOS_FS_RENAME, (ULONG)a, (ULONG)b, 0, 0);
    return 1;
}
/*
 * Window closed on the ATOS desktop while the program waits in the AES
 * (evnt_multi, form_alert ...): the host sets mailbox pad[1] = seq and wakes
 * the AES with a key.  When that AES call returns to the PROGRAM (user mode,
 * PC inside its TPA) we send it to the host's Pterm0 stub instead - exactly as
 * if it had called Pterm0 itself; sh_ldapp then cleans up after it.
 */
#define ATOS_MAILBOX   ((volatile ULONG *)(ATOS_TT_HOST + 0x600UL))  /* magic,seq,done,rc,agent,pad[3] */
#define ATOS_RUN_MAGIC 0x52554E21UL
#define ATOS_KILL_STUB (ATOS_TT_HOST + 0x780UL)
void atos_aes_kill_check(UWORD *frame);
void atos_aes_kill_check(UWORD *frame)
{
    volatile ULONG *mb = ATOS_MAILBOX;
    ULONG pc;
    if (mb[0] != ATOS_RUN_MAGIC || mb[6] == 0 || mb[6] != mb[1] || mb[1] == mb[2])
        return;
    if (frame[0] & 0x2000)
        return;                             /* returning to supervisor code */
    pc = ((ULONG)frame[1] << 16) | frame[2];
    if (!run || pc < (ULONG)run->p_lowtpa || pc >= (ULONG)run->p_hitpa)
        return;                             /* not the program (agent, ACC) */
    {
        volatile UWORD *stub = (volatile UWORD *)ATOS_KILL_STUB;
        stub[0] = 0x4267; stub[1] = 0x4E41; stub[2] = 0x60FE;   /* clr.w -(sp); trap #1; bra.s * */
    }
    frame[1] = (UWORD)(ATOS_KILL_STUB >> 16);
    frame[2] = (UWORD)ATOS_KILL_STUB;
    mb[6] = 0;                              /* request served */
    KDEBUG(("atos: program closed from the ATOS desktop -> Pterm0\n"));
}
#endif /* MACHINE_ATOS_WINDOW */
