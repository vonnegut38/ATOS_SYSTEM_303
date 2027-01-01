/* web_ecv.h - fast (variable-time) ECDSA verification for P-256/P-384, see web_ecv.c */
#ifndef WEB_ECV_H
#define WEB_ECV_H
#include "bearssl.h"
/* base's functions, with muladd() for P-256/P-384 replaced; for verification only */
const br_ec_impl *wecv_impl(const br_ec_impl *base);     /* 68020-68040 (built -m68030) */
const br_ec_impl *wecv_impl60(const br_ec_impl *base);   /* 68060: no 64-bit MULU.L; P-256 too */
extern int ecv_row_kind;                  /* 68030 multiply loop: 0 C, 1/2 assembler */
#endif
