#ifndef ATOS_SMB_CRYPTO_H
#define ATOS_SMB_CRYPTO_H
#include <stdint.h>
typedef struct { uint32_t h[8]; uint32_t len, fill; uint8_t buf[64]; } smb_sha256_t;
void smb_md4(const uint8_t *m, uint32_t n, uint8_t out[16]);
void smb_md5(const uint8_t *m, uint32_t n, uint8_t out[16]);
void smb_sha256_init(smb_sha256_t *s);
void smb_sha256_add(smb_sha256_t *s, const uint8_t *m, uint32_t n);
void smb_sha256_done(smb_sha256_t *s, uint8_t out[32]);
/* HMAC-MD5 over m1 || m2 (n1 + n2 <= 1100) */
void smb_hmac_md5(const uint8_t *key, uint32_t klen, const uint8_t *m1, uint32_t n1,
                  const uint8_t *m2, uint32_t n2, uint8_t out[16]);
/* HMAC-SHA256 with a 16-byte key (SMB 2.x signing key) */
void smb_hmac_sha256(const uint8_t key[16], const uint8_t *m, uint32_t n, uint8_t out[32]);
/* RC4 for the NTLM session key exchange (in and out may be the same) */
void smb_rc4(const uint8_t *key, uint32_t klen, const uint8_t *in, uint8_t *out, uint32_t n);
#endif
