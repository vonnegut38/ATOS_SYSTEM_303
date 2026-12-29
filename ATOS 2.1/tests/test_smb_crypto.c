#include <stdio.h>
#include <string.h>
#include "smb_crypto.h"
static int fails;
static void check(const char *name, const uint8_t *got, unsigned n, const char *hex)
{
    char s[80]; unsigned i;
    for (i = 0; i < n; ++i) sprintf(s + 2 * i, "%02x", got[i]);
    if (strcmp(s, hex)) { printf("%s FAIL: %s != %s\n", name, s, hex); ++fails; } else printf("%s OK\n", name);
}
static unsigned utf16(const char *a, uint8_t *o) { unsigned n = 0; while (*a) { o[n++] = (uint8_t)*a++; o[n++] = 0; } return n; }
int main(void)
{
    uint8_t out[32], big[1000], u[64], nt[16], v2[16];
    unsigned i, n;
    smb_sha256_t s;
    for (i = 0; i < 1000; ++i) big[i] = (uint8_t)i;
    smb_md4((const uint8_t *)"abc", 3, out); check("MD4 abc", out, 16, "a448017aaf21d8525fc10ae87aa6729d");
    smb_md5((const uint8_t *)"abc", 3, out); check("MD5 abc", out, 16, "900150983cd24fb0d6963f7d28e17f72");
    smb_md5(big, 1000, out); check("MD5 1000", out, 16, "cbecbdb0fdd5cec1e242493b6008cc79");
    smb_sha256_init(&s); smb_sha256_add(&s, (const uint8_t *)"abc", 3); smb_sha256_done(&s, out);
    check("SHA256 abc", out, 32, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    smb_sha256_init(&s); smb_sha256_add(&s, big, 300); smb_sha256_add(&s, big + 300, 700); smb_sha256_done(&s, out);
    check("SHA256 1000 (w czesciach)", out, 32, "a8af099bf2e878609558dbf69d8f88f4a31040a8cf84b549a0cfa912f12ffc3f");
    { uint8_t key[16]; memset(key, 0x0b, 16);
      smb_hmac_md5(key, 16, (const uint8_t *)"Hi ", 3, (const uint8_t *)"There", 5, out);
      check("HMAC-MD5 RFC2104", out, 16, "9294727a3638bb1c13f48ef8158bfc9d"); }
    { uint8_t key[16], msg[160]; for (i = 0; i < 16; ++i) key[i] = (uint8_t)i;
      for (i = 0; i < 5; ++i) memcpy(msg + 31 * i, "ATOS SMB2 signing test message", 31 - 1), msg[31 * i + 30] = 'e';
      memset(msg, 0, sizeof msg); n = 0; for (i = 0; i < 5; ++i) { memcpy(msg + n, "ATOS SMB2 signing test message", 30); n += 30; }
      smb_hmac_sha256(key, msg, n, out);
      check("HMAC-SHA256", out, 32, "1c5e1d7734ff5961ff0477da24bc0a595ee273d87e22d2249378b7ebf48dac76"); }
    /* MS-NLMP 4.2.4: NT hash of "Password", NTOWFv2("User","Domain") */
    n = utf16("Password", u); smb_md4(u, n, nt); check("NT hash (MS-NLMP)", nt, 16, "a4f49c406510bdcab6824ee7c30fd852");
    n = utf16("USERDomain", u); smb_hmac_md5(nt, 16, u, n, 0, 0, v2); check("NTOWFv2 (MS-NLMP 4.2.4.1.1)", v2, 16, "0c868a403bfd7a93a3001ef22ef02e3f");
    printf(fails ? "WYNIK: FAIL\n" : "WYNIK: PASS\n");
    return fails != 0;
}
