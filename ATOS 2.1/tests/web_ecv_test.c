/* tests/web_ecv_test.c - web_ecv.c against BearSSL: 300 P-256 and 300 P-384 signatures, forged ones rejected.
   cc -O2 -Iinclude -Ithird_party/bearssl/inc tests/web_ecv_test.c system/web_ecv.c <host libbearssl.a> */
#include <stdio.h>
#include <string.h>
#include "bearssl.h"
#include "web_ecv.h"
/* default: the 68030 variant; the 68060 one with
   -DECV_NO_MUL64 -DWECV=wecv_impl60 -DECVP=ecv_p256_60 */
#ifndef WECV
#define WECV wecv_impl
#define ECVP ecv_p256
#endif
int main(){
  extern int ECVP; const br_ec_impl *f=WECV(&br_ec_all_m31); ECVP=1; int curves[2]={23,24}; int good=0,bad=0;
  br_hmac_drbg_context rng; br_hmac_drbg_init(&rng,&br_sha256_vtable,"seed",4);
  for(int c=0;c<2;c++) for(int it=0;it<300;it++){
    unsigned char kb[BR_EC_KBUF_PRIV_MAX_SIZE],pb[BR_EC_KBUF_PUB_MAX_SIZE],sig[200],h[48];
    br_ec_private_key sk; br_ec_public_key pk;
    br_ec_keygen(&rng.vtable,&br_ec_all_m31,&sk,kb,curves[c]); br_ec_compute_pub(&br_ec_all_m31,&pk,pb,&sk);
    br_hmac_drbg_generate(&rng,h,sizeof h);
    size_t hl = c? 48:32, sl=br_ecdsa_i31_sign_asn1(&br_ec_all_m31,c?&br_sha384_vtable:&br_sha256_vtable,h,&sk,sig);
    if(br_ecdsa_i31_vrfy_asn1(f,h,hl,&pk,sig,sl)) good++; else printf("valid sig rejected c%d it%d\n",curves[c],it);
    sig[sl-3]^=1; if(br_ecdsa_i31_vrfy_asn1(f,h,hl,&pk,sig,sl)) {bad++;printf("forged accepted\n");}
    sig[sl-3]^=1; h[3]^=0x40; if(br_ecdsa_i31_vrfy_asn1(f,h,hl,&pk,sig,sl)) {bad++;printf("wrong hash accepted\n");}
  }
  printf("valid accepted %d/600, forged accepted %d\n",good,bad);
}
