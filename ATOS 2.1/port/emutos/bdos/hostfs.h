/* hostfs.h - drive H: of the windowed TOS world (see hostfs.c) */
#ifndef HOSTFS_H
#define HOSTFS_H
#ifdef MACHINE_ATOS_WINDOW
#define HOSTFS_DRIVE 7              /* H: */
#define HOSTFS_FH0   0x3F00         /* first file handle served by the host */
#define HOSTFS_FILES 16
#define HOSTFS_OP_DELETE 10         /* = ATOS_FS_DELETE / _MKDIR / _RMDIR */
#define HOSTFS_OP_MKDIR  11
#define HOSTFS_OP_RMDIR  12
int hostfs_present(void);
int hostfs_owns(const char *name);
int hostfs_is_handle(int h);
int hostfs_open(const char *name, int mode, long *rc);
int hostfs_create(const char *name, long *rc);
long hostfs_read(int h, long len, void *buf);
long hostfs_lseek(long n, int h, int whence);
long hostfs_close(int h);
int hostfs_sfirst(const char *name, int att, long *rc);
int hostfs_snext(long *rc);
int hostfs_chdir(const char *name, long *rc);
int hostfs_getdir(char *buf, int drv, long *rc);
int hostfs_getfree(long *buf, int drv, long *rc);
int hostfs_chmod(const char *name, int wrt, long *rc);
int hostfs_write_op(const char *name, int op, long *rc);
long hostfs_write(int h, long len, void *buf);
int hostfs_rename(const char *p1, const char *p2, long *rc);
#endif
#endif
