/* kernel_mmu.c - punkt 1/7 wielozadaniowosci: izolacja pamieci procesow.
 *
 * Dostep nadzorcy przechodzi przez rejestr TT bez tlumaczenia, tak jak dzis
 * (jadro, przerwania, persona TOS, okno TOS):
 *   68030       TT0 = cala przestrzen, FC 4-7 (dane i program nadzorcy);
 *               bufor podrecznej pamieci dalej sterowany sygnalem CIIN plyty.
 *   68040/060   DTT0/ITT0 = cala przestrzen, tylko tryb nadzorcy, tryb
 *               pamieci podrecznej taki jak domyslny przy wylaczonej MMU.
 * Proces uzytkownika dostaje drzewo stron 4 KB (7+7+6 bitow, ten sam uklad
 * tablic na 030 i 040/060) z odwzorowaniem 1:1 tylko swoich obszarow: obrazu,
 * stosu i blokow ALLOC.  Kazdy inny adres trybu uzytkownika daje blad
 * magistrali, a kernel_try_user_fault konczy proces kodem -258.
 *
 * Tlumaczenie jest wlaczone tylko wtedy, gdy dziala wlasny proces ATOS;
 * powrot do jadra (kernel_user_*_recover), okno TOS i persona wylaczaja je
 * (kmmu_leave).  MMU wlacza sie dopiero po probie: strona A odwzorowana na
 * fizyczna strone B, odczyt MOVES z FC uzytkownika musi zwrocic znacznik B.
 * Hatari z --mmu off albo procesor bez MMU zostaje przy dzisiejszym
 * zachowaniu (kdbg_mmu_state 2). */
#include <stdint.h>
#include "kernel_memory.h"
#include "kernel_mmu.h"

uint8_t kmmu_cpu;
uint32_t kmmu_page_align=16u;
uint32_t kdbg_mmu_state;      /* 0 nie probowano, 1 dziala, 2 brak/proba nieudana, 3 wylaczona */
uint32_t kdbg_mmu_disable;    /* host: 1 przed startem = bez ochrony */
uint32_t kdbg_mmu_probe,kdbg_mmu_tc;
uint32_t kdbg_mmu_builds,kdbg_mmu_loads,kdbg_mmu_leaves,kdbg_mmu_nomem,kdbg_mmu_bytes;

/* dla asm */
uint32_t kmmu_sv[6],kmmu_guard_sp,kmmu_crp[2]={0x7fff0002u,0u},kmmu_zero,kmmu_probe_val;
uint32_t kmmu_tc_off_v,kmmu_tt_v;
uint16_t kmmu_guard_sr;
uint8_t kmmu_ops_ok,kmmu_cpu_asm;

static uint32_t tc_on,tt_super,page_flags;
static void *loaded;

extern int32_t kmmu_hw_tt(uint32_t cpu,uint32_t value);
extern uint32_t kmmu_hw_get_tc(void);
extern void kmmu_hw_load(uint32_t cpu,uint32_t root,uint32_t tc);
extern void kmmu_hw_off(uint32_t cpu,uint32_t tc);
extern uint32_t kmmu_hw_probe(uint32_t cpu,uint32_t root,uint32_t tc,uint32_t addr);

__asm__(
"    .text\n"
"    .macro KG_ON\n"
"    move.w %sr,kmmu_guard_sr\n"
"    ori.w #0x0700,%sr\n"
"    move.l 8,kmmu_sv\n"
"    move.l 16,kmmu_sv+4\n"
"    move.l 32,kmmu_sv+8\n"
"    move.l 44,kmmu_sv+12\n"
"    move.l 224,kmmu_sv+16\n"
"    move.l #kmmu_guard_fault,8\n"
"    move.l #kmmu_guard_fault,16\n"
"    move.l #kmmu_guard_fault,32\n"
"    move.l #kmmu_guard_fault,44\n"
"    move.l #kmmu_guard_fault,224\n"
"    move.l %sp,kmmu_guard_sp\n"
"    .endm\n"
"    .macro KG_OFF\n"
"    move.l kmmu_sv,8\n"
"    move.l kmmu_sv+4,16\n"
"    move.l kmmu_sv+8,32\n"
"    move.l kmmu_sv+12,44\n"
"    move.l kmmu_sv+16,224\n"
"    move.w kmmu_guard_sr,%sr\n"
"    .endm\n"
/* Wyjatek w czasie proby: wroc z funkcji z -1, MMU wylaczona. */
"kmmu_guard_fault:\n"
"    move.l kmmu_guard_sp,%sp\n"
"    tst.b kmmu_ops_ok\n"
"    beq.s 1f\n"
"    move.l kmmu_tc_off_v,%d0\n"
"    cmpi.b #3,kmmu_cpu_asm\n"
"    bne.s 2f\n"
"    lea kmmu_tc_off_v,%a0\n"
"    .long 0xf0104000\n"            /* pmove (a0),tc */
"    .long 0xf0002400\n"            /* pflusha */
"    bra.s 1f\n"
"2:  .long 0x4e7b0003\n"            /* movec d0,tc */
"    .word 0xf518\n"                /* pflusha */
"1:  KG_OFF\n"
"    moveq #-1,%d0\n"
"    rts\n"
/* kmmu_hw_tt(cpu,value): TT dla nadzorcy; -1 = rozkazy MMU niedostepne */
"    .globl kmmu_hw_tt\n"
"kmmu_hw_tt:\n"
"    KG_ON\n"
"    move.l 4(%sp),%d1\n"
"    lea 8(%sp),%a0\n"
"    cmpi.l #3,%d1\n"
"    bne.s 1f\n"
"    .long 0xf0100800\n"            /* pmove (a0),tt0 */
"    lea kmmu_zero,%a0\n"
"    .long 0xf0100c00\n"            /* pmove (a0),tt1 */
"    bra.s 2f\n"
"1:  move.l (%a0),%d0\n"
"    .long 0x4e7b0006\n"            /* movec d0,dtt0 */
"    .long 0x4e7b0004\n"            /* movec d0,itt0 */
"    moveq #0,%d0\n"
"    .long 0x4e7b0007\n"            /* movec d0,dtt1 */
"    .long 0x4e7b0005\n"            /* movec d0,itt1 */
"2:  KG_OFF\n"
"    moveq #0,%d0\n"
"    rts\n"
/* kmmu_hw_get_tc(): TC 68040/060 (-1 = brak) */
"    .globl kmmu_hw_get_tc\n"
"kmmu_hw_get_tc:\n"
"    KG_ON\n"
"    .long 0x4e7a0003\n"            /* movec tc,d0 */
"    KG_OFF\n"
"    rts\n"
/* kmmu_hw_load(cpu,root,tc) */
"    .globl kmmu_hw_load\n"
"kmmu_hw_load:\n"
"    move.l 4(%sp),%d1\n"
"    move.l 8(%sp),%d0\n"
"    cmpi.l #3,%d1\n"
"    bne.s 1f\n"
/* Okno TOS (EmuTOS) przy starcie ustawia wlasne TT0/TT1 (DTT/ITT na 040/060):
   przed kazdym wlaczeniem drzewa procesu przywroc rejestry TT jadra. */
"    lea kmmu_tt_v,%a0\n"
"    .long 0xf0100800\n"            /* pmove (a0),tt0 */
"    lea kmmu_zero,%a0\n"
"    .long 0xf0100c00\n"            /* pmove (a0),tt1 */
"    move.l %d0,kmmu_crp+4\n"
"    lea kmmu_crp,%a0\n"
"    .long 0xf0104c00\n"            /* pmove (a0),crp */
"    lea 12(%sp),%a0\n"
"    .long 0xf0104000\n"            /* pmove (a0),tc */
"    .long 0xf0002400\n"            /* pflusha */
"    rts\n"
"1:  move.l kmmu_tt_v,%d1\n"
"    exg %d0,%d1\n"
"    .long 0x4e7b0006\n"            /* movec d0,dtt0 */
"    .long 0x4e7b0004\n"            /* movec d0,itt0 */
"    moveq #0,%d0\n"
"    .long 0x4e7b0007\n"            /* movec d0,dtt1 */
"    .long 0x4e7b0005\n"            /* movec d0,itt1 */
"    move.l %d1,%d0\n"
"    .long 0x4e7b0806\n"            /* movec d0,urp */
"    .long 0x4e7b0807\n"            /* movec d0,srp */
"    .word 0xf518\n"                /* pflusha */
"    move.l 12(%sp),%d0\n"
"    .long 0x4e7b0003\n"            /* movec d0,tc */
"    nop\n"
"    .word 0xf518\n"
"    rts\n"
/* kmmu_hw_off(cpu,tc) */
"    .globl kmmu_hw_off\n"
"kmmu_hw_off:\n"
"    move.l 4(%sp),%d1\n"
"    cmpi.l #3,%d1\n"
"    bne.s 1f\n"
"    lea 8(%sp),%a0\n"
"    .long 0xf0104000\n"            /* pmove (a0),tc */
"    .long 0xf0002400\n"
"    rts\n"
"1:  move.l 8(%sp),%d0\n"
"    .long 0x4e7b0003\n"            /* movec d0,tc */
"    nop\n"
"    .word 0xf518\n"
"    rts\n"
/* kmmu_hw_probe(cpu,root,tc,addr): MOVES.L z FC 1 (dane uzytkownika) */
"    .globl kmmu_hw_probe\n"
"kmmu_hw_probe:\n"
"    KG_ON\n"
"    move.l 12(%sp),-(%sp)\n"
"    move.l 12(%sp),-(%sp)\n"
"    move.l 12(%sp),-(%sp)\n"
"    jsr kmmu_hw_load\n"
"    lea 12(%sp),%sp\n"
"    move.l 16(%sp),%a0\n"
"    .long 0x4e7a0000\n"            /* movec sfc,d0 */
"    move.l %d0,%a1\n"
"    moveq #1,%d0\n"
"    .long 0x4e7b0000\n"            /* movec d0,sfc */
"    .word 0x0e90,0x0000\n"         /* moves.l (a0),d0 */
"    move.l %d0,kmmu_probe_val\n"
"    move.l %a1,%d0\n"
"    .long 0x4e7b0000\n"            /* movec d0,sfc */
"    move.l kmmu_tc_off_v,-(%sp)\n"
"    move.l 8(%sp),-(%sp)\n"
"    jsr kmmu_hw_off\n"
"    addq.l #8,%sp\n"
"    KG_OFF\n"
"    move.l kmmu_probe_val,%d0\n"
"    rts\n"
);

/* --- budowa drzewa ------------------------------------------------------- */
static uint32_t *arena_next,*arena_end;
static uint32_t *table(uint32_t bytes)
{uint32_t *t=arena_next,i;
 if(arena_next+bytes/4u>arena_end)return 0;
 arena_next+=bytes/4u;for(i=0;i<bytes/4u;++i)t[i]=0u;return t;}
static int map_page(uint32_t *root,uint32_t la,uint32_t pa,uint32_t fl)
{uint32_t *ptr,*pg,d;
 d=root[la>>25];
 if(!(d&3u)){ptr=table(512u);if(!ptr)return 0;root[la>>25]=(uint32_t)(uintptr_t)ptr|2u;}
 else ptr=(uint32_t *)(uintptr_t)(d&~0x1ffu);
 d=ptr[(la>>18)&0x7fu];
 if(!(d&3u)){pg=table(256u);if(!pg)return 0;ptr[(la>>18)&0x7fu]=(uint32_t)(uintptr_t)pg|2u;}
 else pg=(uint32_t *)(uintptr_t)(d&~0xffu);
 pg[(la>>12)&0x3fu]=(pa&~0xfffu)|fl;return 1;}

void *kmmu_build(void *old,uint32_t *old_size,const kmmu_region_t *r,unsigned n)
{uint32_t need=512u,i,a,e;uint32_t *root;
 if(!kmmu_cpu)return 0;
 for(i=0;i<n;++i)if(r[i].size){
     need+=((r[i].size>>18)+2u)*256u+((r[i].size>>25)+2u)*512u;}
 if(!old||*old_size<need){
     if(old)(void)kmem_free(old,KMEM_OWNER_KERNEL);
     old=kmem_alloc(need,512u,KMEM_OWNER_KERNEL,KMEM_READ|KMEM_WRITE|KMEM_SUPERVISOR,1);
     *old_size=old?need:0u;
     if(!old){++kdbg_mmu_nomem;return 0;}
     kdbg_mmu_bytes+=need;}
 arena_next=(uint32_t *)old;arena_end=arena_next+*old_size/4u;
 root=table(512u);
 for(i=0;i<n;++i)if(r[i].size){
     a=r[i].base&~0xfffu;e=r[i].base+r[i].size;
     for(;a<e;a+=4096u)if(!map_page(root,a,a,page_flags)){++kdbg_mmu_nomem;return old;}}
 ++kdbg_mmu_builds;
 if(loaded==old)loaded=(void *)1;   /* przebudowane w miejscu: zaladuj od nowa */
 return old;}

void kmmu_load(void *tree,int force)
{if(!kmmu_cpu||!tree)return;
 if(tree==loaded&&!force)return;
 kmmu_hw_load(kmmu_cpu,(uint32_t)(uintptr_t)tree,tc_on);loaded=tree;++kdbg_mmu_loads;}

void kmmu_leave(void)
{if(!loaded)return;
 kmmu_hw_off(kmmu_cpu,kmmu_tc_off_v);loaded=0;++kdbg_mmu_leaves;}

int kmmu_init(uint8_t cpu)
{uint32_t cm=0u,tc0=0u,*a,*b,size=0u;uint8_t *mem;void *tree=0;kmmu_region_t r;
 if(kdbg_mmu_disable){kdbg_mmu_state=3u;return 0;}
 if(cpu<3u||cpu>5u){kdbg_mmu_state=2u;return 0;}
 kmmu_cpu_asm=cpu;
 if(cpu==3u){
     tc_on=0x80c07760u;kmmu_tc_off_v=0u;tt_super=0x00ff8143u;page_flags=0x19u;
 }else{
     tc0=kmmu_hw_get_tc();
     if(tc0==0xffffffffu){kdbg_mmu_state=2u;return 0;}
     kdbg_mmu_tc=tc0;kmmu_tc_off_v=tc0;
     if(cpu==5u){cm=(tc0>>8)&3u;tc_on=(tc0&0x3fffu)|0x8000u;}
     else tc_on=0x8000u;
     tt_super=0x00ffa000u|(cm<<5);page_flags=0x19u|(cm<<5);
 }
 kmmu_tt_v=tt_super;
 if(kmmu_hw_tt(cpu,tt_super)<0){kdbg_mmu_state=2u;return 0;}
 kmmu_ops_ok=1u;
 /* proba: strona A -> fizyczna B, odczyt z FC uzytkownika */
 mem=(uint8_t *)kmem_alloc(8192u,4096u,KMEM_OWNER_KERNEL,KMEM_READ|KMEM_WRITE|KMEM_SUPERVISOR,1);
 if(!mem){kdbg_mmu_state=2u;(void)kmmu_hw_tt(cpu,0u);return 0;}
 a=(uint32_t *)mem;b=(uint32_t *)(mem+4096u);a[0]=0x41414141u;b[0]=0x42424242u;
 kmmu_cpu=cpu;r.base=(uint32_t)(uintptr_t)a;r.size=4u;
 tree=kmmu_build(0,&size,&r,1u);
 if(tree){
     /* korzen jest na poczatku drzewa: przepisz deskryptor strony A na B */
     {uint32_t *root=(uint32_t *)tree,*ptr,*pg,la=(uint32_t)(uintptr_t)a;
      ptr=(uint32_t *)(uintptr_t)(root[la>>25]&~0x1ffu);
      pg=(uint32_t *)(uintptr_t)(ptr[(la>>18)&0x7fu]&~0xffu);
      pg[(la>>12)&0x3fu]=((uint32_t)(uintptr_t)b&~0xfffu)|page_flags;}
     kdbg_mmu_probe=kmmu_hw_probe(cpu,(uint32_t)(uintptr_t)tree,tc_on,(uint32_t)(uintptr_t)a);
     (void)kmem_free(tree,KMEM_OWNER_KERNEL);kdbg_mmu_bytes=0u;kdbg_mmu_builds=0u;
 }
 (void)kmem_free(mem,KMEM_OWNER_KERNEL);
 if(kdbg_mmu_probe!=0x42424242u){
     kmmu_cpu=0u;kdbg_mmu_state=2u;(void)kmmu_hw_tt(cpu,0u);return 0;}
 kmmu_page_align=4096u;kdbg_mmu_state=1u;return 1;}
