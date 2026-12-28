/* emu060.c - 68060 "unimplemented integer instruction" (vector 61) emulation.
 *
 * The 68060 dropped a few 68020/030 integer instructions from silicon and
 * traps them through vector 61; Motorola's 060SP (and the CT60 TOS) emulate
 * them in software.  ATOS applications built with -m68020/-m68030 (Flashback,
 * Prehistorik 2, gcc's 64-bit arithmetic in general) use them, so on an
 * Aramis 060 card they ended in "SYSTEM EXCEPTION, vector 3D".  Emulated here:
 *
 *   MULU.L / MULS.L <ea>,Dh:Dl   (32x32 -> 64)
 *   DIVU.L / DIVS.L <ea>,Dr:Dq   (64 / 32 -> 32 quotient, 32 remainder)
 *   MOVEP.W / MOVEP.L            (Dn <-> d16(An), every other byte)
 *
 * Effective addresses: Dn, (An), (An)+, -(An), d16(An), d8(An,Xn) brief
 * format, abs.W, abs.L, d16(PC), d8(PC,Xn), #imm.  Not emulated (the trap
 * then reports as before): CHK2/CMP2, CAS2, misaligned CAS, the full 68020
 * extension format, division by zero (reported as vector 61).
 * Arithmetic is done with 16-bit partial products and a shift/subtract
 * divider: no 64-bit library routine, which could itself use the missing
 * instructions.  22.12.2026, Aramis project.  SPDX-License-Identifier: BSD-2-Clause.
 */
#include <stdint.h>

static uint16_t rd16(uint32_t a){return *(volatile uint16_t *)(uintptr_t)a;}
static uint32_t rd32(uint32_t a){return (uint32_t)rd16(a)<<16|rd16(a+2u);}
static uint8_t rd8(uint32_t a){return *(volatile uint8_t *)(uintptr_t)a;}
static void wr8(uint32_t a,uint8_t v){*(volatile uint8_t *)(uintptr_t)a=v;}

/* index register of a brief extension word */
static int32_t xn(const uint32_t *r,uint16_t ext)
{
    uint32_t v=r[(ext>>12)&15u];
    int32_t x=(ext&0x0800u)?(int32_t)v:(int32_t)(int16_t)v;
    return x*(int32_t)(1u<<((ext>>9)&3u));
}

/* Read the long source operand; returns 0 if the mode is not supported. */
static int ea_long(uint32_t *r,unsigned mode,unsigned reg,uint32_t *p,uint32_t *out)
{
    uint32_t a;uint16_t e;
    switch(mode){
    case 0:*out=r[reg];return 1;
    case 2:a=r[8u+reg];break;
    case 3:a=r[8u+reg];r[8u+reg]+=4u;break;
    case 4:r[8u+reg]-=4u;a=r[8u+reg];break;
    case 5:a=r[8u+reg]+(uint32_t)(int32_t)(int16_t)rd16(*p);*p+=2u;break;
    case 6:e=rd16(*p);if(e&0x0100u)return 0;
           a=r[8u+reg]+(uint32_t)(int32_t)(int8_t)(e&0xffu)+(uint32_t)xn(r,e);*p+=2u;break;
    case 7:
        switch(reg){
        case 0:a=(uint32_t)(int32_t)(int16_t)rd16(*p);*p+=2u;break;
        case 1:a=rd32(*p);*p+=4u;break;
        case 2:a=*p+(uint32_t)(int32_t)(int16_t)rd16(*p);*p+=2u;break;
        case 3:e=rd16(*p);if(e&0x0100u)return 0;
               a=*p+(uint32_t)(int32_t)(int8_t)(e&0xffu)+(uint32_t)xn(r,e);*p+=2u;break;
        case 4:*out=rd32(*p);*p+=4u;return 1;
        default:return 0;
        }
        break;
    default:return 0;
    }
    *out=rd32(a);
    return 1;
}

/* 32x32 -> 64 unsigned, from 16-bit partial products */
static void mulu64(uint32_t a,uint32_t b,uint32_t *hi,uint32_t *lo)
{
    uint32_t al=a&0xffffu,ah=a>>16,bl=b&0xffffu,bh=b>>16;
    uint32_t ll=al*bl,lh=al*bh,hl=ah*bl,hh=ah*bh,mid,l;
    mid=(ll>>16)+(lh&0xffffu)+(hl&0xffffu);
    l=(ll&0xffffu)|(mid<<16);
    *hi=hh+(lh>>16)+(hl>>16)+(mid>>16);
    *lo=l;
}
static void neg64(uint32_t *hi,uint32_t *lo){*lo=~*lo+1u;*hi=~*hi+(*lo==0u?1u:0u);}

/* (hi:lo) / d, unsigned; 0 = quotient does not fit in 32 bits */
static int divu64(uint32_t hi,uint32_t lo,uint32_t d,uint32_t *q,uint32_t *rem)
{
    uint32_t r=hi,qq=0;int i;
    if(hi>=d)return 0;
    for(i=0;i<32;++i){
        uint32_t carry=r>>31;
        r=(r<<1)|(lo>>31);lo<<=1;qq<<=1;
        if(carry||r>=d){r-=d;qq|=1u;}
    }
    *q=qq;*rem=r;
    return 1;
}

#define CC_N 8u
#define CC_Z 4u
#define CC_V 2u
static void set_cc(uint16_t *sr,unsigned f){*sr=(uint16_t)((*sr&~0x0fu)|f);}

/* r: d0-d7, a0-a7 (a7 = the stack of the interrupted mode).
   Returns 1 when the instruction was emulated (r, *sr and *pc updated). */
int emu060_unimp(uint32_t *r,uint16_t *sr,uint32_t *pc)
{
    uint32_t p=*pc,src;
    uint16_t op=rd16(p),ext;
    p+=2u;
    if((op&0xff80u)==0x4c00u){                 /* MUL.L 0x4c00 / DIV.L 0x4c40 */
        unsigned mode=(op>>3)&7u,reg=op&7u,isdiv=(op&0x40u)!=0u;
        unsigned dl,dh,sgn;
        ext=rd16(p);p+=2u;
        if(!(ext&0x0400u))return 0;            /* 32-bit forms are in silicon */
        dl=(ext>>12)&7u;dh=ext&7u;sgn=(ext&0x0800u)!=0u;
        if(mode==1u||!ea_long(r,mode,reg,&p,&src))return 0;
        if(!isdiv){
            uint32_t a=r[dl],b=src,hi,lo;int neg=0;
            if(sgn){
                if((int32_t)a<0){a=0u-a;neg^=1;}
                if((int32_t)b<0){b=0u-b;neg^=1;}
            }
            mulu64(a,b,&hi,&lo);
            if(neg)neg64(&hi,&lo);
            r[dl]=lo;r[dh]=hi;
            set_cc(sr,((hi&0x80000000u)?CC_N:0u)|((hi|lo)==0u?CC_Z:0u));
        }else{
            uint32_t hi=r[dh],lo=r[dl],d=src,q,rem;int nq=0,nr=0;
            if(!d)return 0;                    /* divide by zero: report */
            if(sgn){
                if((int32_t)hi<0){neg64(&hi,&lo);nq^=1;nr=1;}
                if((int32_t)d<0){d=0u-d;nq^=1;}
            }
            if(!divu64(hi,lo,d,&q,&rem)||(sgn&&(nq?q>0x80000000u:q>0x7fffffffu))){
                set_cc(sr,CC_V);                /* overflow: registers unchanged */
                *pc=p;return 1;
            }
            if(nq)q=0u-q;
            if(nr)rem=0u-rem;
            r[dl]=q;
            if(dh!=dl)r[dh]=rem;
            set_cc(sr,((q&0x80000000u)?CC_N:0u)|(q==0u?CC_Z:0u));
        }
        *pc=p;
        return 1;
    }
    if((op&0xf138u)==0x0108u){                 /* MOVEP */
        unsigned dn=(op>>9)&7u,an=op&7u,opm=(op>>6)&7u;
        uint32_t a=r[8u+an]+(uint32_t)(int32_t)(int16_t)rd16(p);
        p+=2u;
        switch(opm){
        case 4:r[dn]=(r[dn]&0xffff0000u)|(uint32_t)rd8(a)<<8|rd8(a+2u);break;
        case 5:r[dn]=(uint32_t)rd8(a)<<24|(uint32_t)rd8(a+2u)<<16|(uint32_t)rd8(a+4u)<<8|rd8(a+6u);break;
        case 6:wr8(a,(uint8_t)(r[dn]>>8));wr8(a+2u,(uint8_t)r[dn]);break;
        case 7:wr8(a,(uint8_t)(r[dn]>>24));wr8(a+2u,(uint8_t)(r[dn]>>16));
               wr8(a+4u,(uint8_t)(r[dn]>>8));wr8(a+6u,(uint8_t)r[dn]);break;
        default:return 0;
        }
        *pc=p;
        return 1;
    }
    return 0;
}
