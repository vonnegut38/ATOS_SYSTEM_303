/*
 * up.h - archive decoders of UNPACK.APP (ATOS).  Freestanding C: no libc,
 * the whole archive sits in memory, every entry is decompressed into its own
 * buffer and handed to the sink.  The same sources build for the host test.
 */
#ifndef UP_H
#define UP_H
#include <stdint.h>

enum { UP_UNKNOWN = 0, UP_ZIP, UP_GZ, UP_TAR, UP_LZH, UP_ARC, UP_ZOO, UP_MSA, UP_RAR };
enum { UP_WHY_METHOD = 1, UP_WHY_CRC, UP_WHY_CRYPT, UP_WHY_CORRUPT, UP_WHY_MEM, UP_WHY_NAME, UP_WHY_WRITE };

typedef struct up_sink {
    /* path: relative, '/' separated, already cleaned (no "..", no drive).
       data == 0 while listing.  Return < 0 to abort the whole archive. */
    int  (*file)(struct up_sink *s, const char *path, const uint8_t *data, uint32_t size);
    int  (*dir)(struct up_sink *s, const char *path);
    void (*skip)(struct up_sink *s, const char *path, int why);
    void (*begin)(struct up_sink *s, const char *path, uint32_t size);   /* may be 0: before a long decode */
    int  listing;
    void *user;
} up_sink_t;

/* platform */
void *up_alloc(uint32_t n);
void  up_free(void *p);
void  up_poll(void);            /* called now and then during long work */

/* util */
void     up_memcpy(void *d, const void *s, uint32_t n);
void     up_memset(void *d, int c, uint32_t n);
uint32_t up_strlen(const char *s);
uint32_t up_crc32(uint32_t crc, const uint8_t *p, uint32_t n);
uint16_t up_crc16(uint16_t crc, const uint8_t *p, uint32_t n);   /* ARC/LZH/ZOO: poly 0xA001 */
uint16_t up_le16(const uint8_t *p);
uint32_t up_le32(const uint8_t *p);
uint16_t up_be16(const uint8_t *p);
uint32_t up_be32(const uint8_t *p);
/* clean an archive path into out (cap bytes): '\\' and 0xFF -> '/', drop
   drive, leading '/', "." and ".." components.  Returns length. */
unsigned up_cleanpath(char *out, unsigned cap, const char *in, uint32_t len);
int      up_has_ext(const char *name, const char *ext);   /* case-insensitive, ext without dot */

/* decoders */
int32_t up_inflate(const uint8_t *in, uint32_t inlen, uint8_t *out, uint32_t outcap, uint32_t *used);
int32_t up_lzh_decode(int method, const uint8_t *in, uint32_t inlen, uint8_t *out, uint32_t outlen);

int up_detect(const uint8_t *d, uint32_t n, const char *name);
int up_zip(const uint8_t *d, uint32_t n, up_sink_t *s);
int up_gz(const uint8_t *d, uint32_t n, const char *archname, up_sink_t *s);
int up_tar(const uint8_t *d, uint32_t n, up_sink_t *s);
int up_lzh(const uint8_t *d, uint32_t n, up_sink_t *s);
int up_arc(const uint8_t *d, uint32_t n, up_sink_t *s);
int up_zoo(const uint8_t *d, uint32_t n, up_sink_t *s);
int up_msa(const uint8_t *d, uint32_t n, up_sink_t *s);
int up_rar(const uint8_t *d, uint32_t n, up_sink_t *s);
void *up_realloc(void *p, uint32_t n);
int up_run(int type, const uint8_t *d, uint32_t n, const char *archname, up_sink_t *s);
const char *up_type_name(int type);

#define UP_E_FORMAT (-2)
#define UP_E_MEM    (-3)
#define UP_E_ABORT  (-4)
#endif
