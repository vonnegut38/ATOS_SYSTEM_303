/*
 * NF_ATOS_HOSTFS - a host folder as ATOS drive Z: (emulator only; on real
 * hardware the same kernel interface is meant to be served over TCP/IP).
 *
 * The folder is $ATOS_HOSTFS, else ./DYSK_Z in Hatari's working directory
 * (the ATOS launcher starts Hatari in ATOS_AKTUALNY).  Host names are shown
 * to ATOS as 8.3 aliases (upper case, odd characters -> '_', collisions
 * ~1..~99), stable for a given directory content.  Names starting with '.'
 * are hidden.  Nothing outside the folder can be reached: ATOS paths are
 * resolved component by component against the aliases.
 *
 * Argument: guest address of a request block (big-endian longs):
 *   +0 op  +4 a1  +8 a2  +12 buffer  +16 capacity  +20 out0  +24 out1
 *   +28 path[64] (ATOS path without "Z:")  +92 path2[64]
 * ops: 1 STAT (out0 size, out1 attributes)   2 LIST (a1 skip, a2 count;
 *   32-byte records: name[13] attr@13 size@16 dos date/time@20; out0 total)
 *   3 READ (a1 offset, a2 length; out0 file size)   4 SAVE (a2 length)
 *   5 WRITE_AT (a1 offset, a2 length; out0 new size)   6 MKDIR   7 DELETE
 *   8 MOVE path -> path2   9 CREATE (empty file)   10 TRASH (to .atos_trash)
 * Result: >= 0 ok (bytes / records), -1 not found, -2 I/O, -3 exists,
 *   -4 invalid / not empty, -5 bad guest buffer.
 */
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <errno.h>
#include <strings.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static char hfs_root[1024];
typedef struct { char host[256]; char alias[13]; int isdir; uint32_t size; time_t mtime; } hfs_ent_t;

static void hfs_init(void)
{
	const char *e;
	if (hfs_root[0])
		return;
	e = getenv("ATOS_HOSTFS");
	if (e && *e)
		snprintf(hfs_root, sizeof hfs_root, "%s", e);
	else {
		char cwd[900];
		if (!getcwd(cwd, sizeof cwd))
			strcpy(cwd, ".");
		snprintf(hfs_root, sizeof hfs_root, "%s/DYSK_Z", cwd);
	}
	mkdir(hfs_root, 0755);
	fprintf(stderr, "NF_ATOS_HOSTFS: Z: = %s\n", hfs_root);
}
static int hfs_ok83c(char c)
{
	return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || strchr("_-!#$%&()@^{}~'", c) != NULL;
}
static void hfs_make83(const char *s, char out[13])
{
	const char *dot = strrchr(s, '.');
	int b = 0, e = 0, o = 0, i;
	char base[9], ext[4];
	size_t n = dot ? (size_t)(dot - s) : strlen(s);
	for (i = 0; i < (int)n && b < 8; i++) {
		char c = s[i];
		if (c >= 'a' && c <= 'z') c -= 32;
		if (c == ' ' || c == '.') continue;
		base[b++] = hfs_ok83c(c) ? c : '_';
	}
	if (dot)
		for (i = 1; dot[i] && e < 3; i++) {
			char c = dot[i];
			if (c >= 'a' && c <= 'z') c -= 32;
			if (c == ' ') continue;
			ext[e++] = hfs_ok83c(c) ? c : '_';
		}
	if (!b) base[b++] = '_';
	for (i = 0; i < b; i++) out[o++] = base[i];
	if (e) { out[o++] = '.'; for (i = 0; i < e; i++) out[o++] = ext[i]; }
	out[o] = 0;
}
static int hfs_cmp(const void *a, const void *b)
{
	return strcasecmp(((const hfs_ent_t *)a)->host, ((const hfs_ent_t *)b)->host);
}
/* entries of a host directory with their aliases; caller frees */
static int hfs_list(const char *dir, hfs_ent_t **out)
{
	DIR *d = opendir(dir);
	struct dirent *de;
	hfs_ent_t *v = NULL;
	int n = 0, cap = 0, i, j;
	*out = NULL;
	if (!d)
		return -1;
	while ((de = readdir(d)) != NULL) {
		char full[1400];
		struct stat st;
		if (de->d_name[0] == '.')
			continue;
		snprintf(full, sizeof full, "%s/%s", dir, de->d_name);
		if (stat(full, &st) != 0 || !(S_ISDIR(st.st_mode) || S_ISREG(st.st_mode)))
			continue;
		if (n == cap) {
			cap = cap ? cap * 2 : 32;
			v = realloc(v, cap * sizeof *v);
		}
		snprintf(v[n].host, sizeof v[n].host, "%s", de->d_name);
		v[n].isdir = S_ISDIR(st.st_mode);
		v[n].size = (uint32_t)(st.st_size > 0x7fffffff ? 0x7fffffff : st.st_size);
		v[n].mtime = st.st_mtime;
		n++;
	}
	closedir(d);
	if (n)
		qsort(v, n, sizeof *v, hfs_cmp);
	/* names that already are 8.3 keep theirs; the others are numbered after */
	for (i = 0; i < n; i++)
		hfs_make83(v[i].host, v[i].alias);
	for (i = 0; i < n; i++) {
		int clash = 0, k;
		for (j = 0; j < i; j++)
			if (!strcasecmp(v[j].alias, v[i].alias)) { clash = 1; break; }
		if (!clash)
			continue;
		for (k = 1; k < 100; k++) {
			char base[9], ext[5] = "", t[13];
			const char *dot = strchr(v[i].alias, '.');
			int bl = dot ? (int)(dot - v[i].alias) : (int)strlen(v[i].alias), keep = k < 10 ? 6 : 5;
			if (bl > keep) bl = keep;
			memcpy(base, v[i].alias, bl); base[bl] = 0;
			if (dot) snprintf(ext, sizeof ext, "%s", dot);
			snprintf(t, sizeof t, "%s~%d%s", base, k, ext);
			for (j = 0; j < n; j++)
				if (j != i && !strcasecmp(v[j].alias, t)) break;
			if (j == n) { strcpy(v[i].alias, t); break; }
		}
	}
	*out = v;
	return n;
}
/* ATOS path ("\\A\\B.TXT") -> host path.  Returns 0 found, 1 last component
   missing (host path = where it would be created), -1 not found / invalid. */
static int hfs_resolve(const char *apath, char *host, size_t cap, int *isdir)
{
	char comp[64];
	const char *p = apath;
	snprintf(host, cap, "%s", hfs_root);
	if (isdir) *isdir = 1;
	while (*p == '\\' || *p == '/') p++;
	while (*p) {
		int n = 0, cnt, i, last;
		hfs_ent_t *v;
		while (*p && *p != '\\' && *p != '/' && n < 63) comp[n++] = *p++;
		comp[n] = 0;
		while (*p == '\\' || *p == '/') p++;
		last = !*p;
		if (!strcmp(comp, ".") || !strcmp(comp, "..") || !n)
			return -1;
		cnt = hfs_list(host, &v);
		for (i = 0; i < cnt; i++)
			if (!strcasecmp(v[i].alias, comp) || !strcasecmp(v[i].host, comp))
				break;
		if (i < cnt) {
			size_t l = strlen(host);
			int d = v[i].isdir;
			snprintf(host + l, cap - l, "/%s", v[i].host);
			if (isdir) *isdir = d;
			free(v);
			if (!last && !d) return -1;
			continue;
		}
		free(v);
		if (!last)
			return -1;
		{
			size_t l = strlen(host);
			for (i = 0; comp[i]; i++)
				if (comp[i] == '/' || comp[i] == ':') return -1;
			snprintf(host + l, cap - l, "/%s", comp);
		}
		if (isdir) *isdir = 0;
		return 1;
	}
	return 0;
}
static uint32_t hfs_dostime(time_t t)
{
	struct tm tm;
	localtime_r(&t, &tm);
	if (tm.tm_year < 80) return 0;
	return ((uint32_t)(tm.tm_year - 80) << 25) | ((uint32_t)(tm.tm_mon + 1) << 21) | ((uint32_t)tm.tm_mday << 16) |
	       ((uint32_t)tm.tm_hour << 11) | ((uint32_t)tm.tm_min << 5) | ((uint32_t)tm.tm_sec >> 1);
}
static void hfs_path(uint32_t addr, char out[65])
{
	int i;
	for (i = 0; i < 64; i++) {
		out[i] = (char)STMemory_ReadByte(addr + i);
		if (!out[i]) break;
	}
	out[64] = 0;
}
static uint8_t *hfs_buf(uint32_t addr, uint32_t len)
{
	if (!len) return (uint8_t *)STMemory_STAddrToPointer(addr ? addr : 0);
	if (!STMemory_CheckAreaType(addr, len, ABFLAG_RAM))
		return NULL;
	return (uint8_t *)STMemory_STAddrToPointer(addr);
}
static int32_t hfs_do(uint32_t rb)
{
	uint32_t op = STMemory_ReadLong(rb), a1 = STMemory_ReadLong(rb + 4), a2 = STMemory_ReadLong(rb + 8);
	uint32_t buf = STMemory_ReadLong(rb + 12), cap = STMemory_ReadLong(rb + 16);
	char ap[65], ap2[65], host[1400], host2[1400];
	int isdir = 0, r;
	struct stat st;
	hfs_init();
	hfs_path(rb + 28, ap);
	r = hfs_resolve(ap, host, sizeof host, &isdir);
	switch (op) {
	case 1:                                     /* STAT */
		if (r != 0 || stat(host, &st) != 0) return -1;
		STMemory_WriteLong(rb + 20, S_ISDIR(st.st_mode) ? 0 : (uint32_t)st.st_size);
		STMemory_WriteLong(rb + 24, S_ISDIR(st.st_mode) ? 0x10 : 0x20);
		return 0;
	case 2: {                                   /* LIST */
		hfs_ent_t *v; int n, i, k = 0;
		uint8_t *b;
		if (r != 0 || !isdir) return -1;
		n = hfs_list(host, &v);
		if (n < 0) return -2;
		STMemory_WriteLong(rb + 20, (uint32_t)n);
		b = hfs_buf(buf, cap);
		if (!b && cap) { free(v); return -5; }
		for (i = (int)a1; i < n && k < (int)a2 && (uint32_t)(k + 1) * 32u <= cap; i++, k++) {
			uint8_t *e = b + k * 32; uint32_t dt = hfs_dostime(v[i].mtime);
			memset(e, 0, 32);
			memcpy(e, v[i].alias, strlen(v[i].alias));
			e[13] = v[i].isdir ? 0x10 : 0x20;
			e[16] = v[i].size >> 24; e[17] = v[i].size >> 16; e[18] = v[i].size >> 8; e[19] = v[i].size;
			e[20] = dt >> 24; e[21] = dt >> 16; e[22] = dt >> 8; e[23] = dt;
		}
		free(v);
		return k;
	}
	case 3: {                                   /* READ */
		FILE *f; uint8_t *b; size_t got;
		if (r != 0 || isdir) return -1;
		f = fopen(host, "rb");
		if (!f) return -1;
		fseek(f, 0, SEEK_END);
		STMemory_WriteLong(rb + 20, (uint32_t)ftell(f));
		b = hfs_buf(buf, a2);
		if (!b && a2) { fclose(f); return -5; }
		fseek(f, (long)a1, SEEK_SET);
		got = a2 ? fread(b, 1, a2, f) : 0;
		fclose(f);
		return (int32_t)got;
	}
	case 4: case 5: case 9: {                   /* SAVE, WRITE_AT, CREATE */
		FILE *f; uint8_t *b = NULL;
		if (r < 0 || isdir) return r < 0 ? -1 : -4;
		if (op != 9) { b = hfs_buf(buf, a2); if (!b && a2) return -5; }
		f = fopen(host, op == 5 && r == 0 ? "r+b" : "wb");
		if (!f) return -2;
		if (op == 5) fseek(f, (long)a1, SEEK_SET);
		if (op != 9 && a2 && fwrite(b, 1, a2, f) != a2) { fclose(f); return -2; }
		fseek(f, 0, SEEK_END);
		STMemory_WriteLong(rb + 20, (uint32_t)ftell(f));
		fclose(f);
		return (int32_t)(op == 9 ? 0 : a2);
	}
	case 6:                                     /* MKDIR */
		if (r == 0) return -3;
		if (r < 0) return -1;
		return mkdir(host, 0755) == 0 ? 0 : -2;
	case 7:                                     /* DELETE */
		if (r != 0) return -1;
		if (isdir) return rmdir(host) == 0 ? 0 : -4;
		return unlink(host) == 0 ? 0 : -2;
	case 8: {                                   /* MOVE */
		int r2, d2;
		if (r != 0) return -1;
		hfs_path(rb + 92, ap2);
		r2 = hfs_resolve(ap2, host2, sizeof host2, &d2);
		if (r2 == 0) return -3;
		if (r2 < 0) return -1;
		return rename(host, host2) == 0 ? 0 : -2;
	}
	case 10: {                                  /* TRASH */
		char t[1400]; const char *base = strrchr(host, '/');
		int k;
		if (r != 0) return -1;
		snprintf(t, sizeof t, "%s/.atos_trash", hfs_root);
		mkdir(t, 0755);
		for (k = 0; k < 1000; k++) {
			if (k) snprintf(host2, sizeof host2, "%s/%d_%s", t, k, base + 1);
			else snprintf(host2, sizeof host2, "%s/%s", t, base + 1);
			if (stat(host2, &st) != 0) break;
		}
		return rename(host, host2) == 0 ? 0 : -2;
	}
	}
	return -4;
}
static bool nf_atos_hostfs(uint32_t stack, uint32_t subid, uint32_t *retval)
{
	uint32_t rb = STMemory_ReadLong(stack);
	(void)subid;
	if (!STMemory_CheckAreaType(rb, 156, ABFLAG_RAM)) { *retval = (uint32_t)-5; return true; }
	*retval = (uint32_t)hfs_do(rb);
	return true;
}
