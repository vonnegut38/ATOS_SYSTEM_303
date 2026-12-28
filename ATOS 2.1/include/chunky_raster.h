#ifndef CHUNKY_RASTER_H
#define CHUNKY_RASTER_H
#include <stdint.h>
/* Native byte order table: no assumption about host versus m68k endianness. */
typedef union { uint32_t word; uint8_t bytes[4]; } chunky_row_t;
/* Nonzero when the CPU reads/writes misaligned longs in hardware (68020+).
   The kernel points this at its boot-time CPU test; the default keeps the
   68000-safe paths. */
#ifndef CHUNKY_UNALIGNED_OK
#define CHUNKY_UNALIGNED_OK 0
#endif
static inline void chunky_span(volatile uint8_t *p,uint32_t n,uint8_t color)
{
    uint32_t v=color;
    v|=v<<8;v|=v<<16;              /* no __mulsi3 call per row on the 68000 */
    while(n&&((uintptr_t)p&3u)){*p++=color;--n;}
#if defined(__m68k__)
    /* 32 bytes per movem.l (backwards from the end of the block run): about
       half the cost of four move.l per 16 bytes on both the 68000 and 030. */
    if(n>=64u&&n<=0x1fffe0u){
        uint32_t blocks=n>>5;volatile uint8_t *end=p+(blocks<<5);uint32_t c=blocks-1u;
        __asm__ volatile(
            "move.l %2,%%d1\n\tmove.l %2,%%d2\n\tmove.l %2,%%d3\n\t"
            "move.l %2,%%d4\n\tmove.l %2,%%d5\n\tmove.l %2,%%d6\n\t"
            "move.l %2,%%a2\n"
            "1:\tmovem.l %2/%%d1-%%d6/%%a2,-(%0)\n\t"
            "dbra %1,1b"
            :"+a"(end),"+d"(c):"d"(v):"d1","d2","d3","d4","d5","d6","a2","memory");
        p+=blocks<<5;n&=31u;
    }
#endif
    while(n>=16u){volatile uint32_t *q=(volatile uint32_t *)(void *)p;
        q[0]=v;q[1]=v;q[2]=v;q[3]=v;p+=16;n-=16u;}   /* fewer loop branches */
    while(n>=4u){*(volatile uint32_t *)(void *)p=v;p+=4;n-=4;}
    while(n--)*p++=color;
}
static inline void chunky_fill(volatile uint8_t *p,uint32_t pitch,uint32_t w,uint32_t h,uint8_t color)
{while(h--){chunky_span(p,w,color);p+=pitch;}}
static inline void chunky_glyph(volatile uint8_t *p,uint32_t pitch,const uint8_t *glyph,uint8_t fg,uint8_t bg,int opaque)
{
    static chunky_row_t table[16];static uint8_t oldfg,oldbg,valid;
    unsigned r,b,i;
    if(opaque&&(!valid||fg!=oldfg||bg!=oldbg)){
        for(i=0;i<16u;++i)for(b=0;b<4u;++b)table[i].bytes[b]=(i&(0x8u>>b))?fg:bg;
        oldfg=fg;oldbg=bg;valid=1;
    }
    if(!opaque&&(CHUNKY_UNALIGNED_OK||(!((uintptr_t)p&3u)&&!(pitch&3u)))){
        /* Transparent text (glyph pixels only): rows without ink are skipped
           and the others are merged four pixels at a time through a byte
           mask, instead of eight tests and byte stores per row.  A space
           costs nothing at all. */
        static chunky_row_t mask[16];static uint8_t mvalid;
        uint32_t fgw=(uint32_t)fg*0x01010101u;
        if(!mvalid){for(i=0;i<16u;++i)for(b=0;b<4u;++b)mask[i].bytes[b]=(i&(0x8u>>b))?0xffu:0u;mvalid=1;}
        for(r=0;r<16u;++r,p+=pitch){
            unsigned g=glyph[r];
            if(!g)continue;
            if(g>>4){volatile uint32_t *q=(volatile uint32_t *)(void *)p;uint32_t m=mask[g>>4].word;*q=(*q&~m)|(fgw&m);}
            if(g&15u){volatile uint32_t *q=(volatile uint32_t *)(void *)(p+4);uint32_t m=mask[g&15u].word;*q=(*q&~m)|(fgw&m);}
        }
        return;
    }
    for(r=0;r<16u;++r,p+=pitch){
        if(opaque&&(CHUNKY_UNALIGNED_OK||!((uintptr_t)p&3u))){
            ((volatile uint32_t *)(void *)p)[0]=table[glyph[r]>>4].word;
            ((volatile uint32_t *)(void *)p)[1]=table[glyph[r]&15u].word;
        }else for(b=0;b<8u;++b){
            if(glyph[r]&(0x80u>>b))p[b]=fg;else if(opaque)p[b]=bg;
        }
    }
}
/* Coordinates have been clipped by caller. Traverse like memmove. */
static inline void chunky_copy(volatile uint8_t *base,uint32_t pitch,int sx,int sy,int w,int h,int dx,int dy)
{
    int row,start=dy>sy?h-1:0,end=dy>sy?-1:h,step=dy>sy?-1:1,x;
    for(row=start;row!=end;row+=step){
        volatile uint8_t *s=base+(sy+row)*pitch+sx,*d=base+(dy+row)*pitch+dx;
        if(dx>sx)for(x=w;x-- >0;)d[x]=s[x];
        else for(x=0;x<w;++x)d[x]=s[x];
    }
}
#endif
