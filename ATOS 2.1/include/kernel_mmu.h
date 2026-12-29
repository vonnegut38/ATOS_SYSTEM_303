#ifndef ATOS_KERNEL_MMU_H
#define ATOS_KERNEL_MMU_H
#include <stdint.h>
/* Punkt 1/7 wielozadaniowosci: izolacja pamieci procesow przez MMU
   68030/68040/68060 (system/kernel_mmu.c).  Dostep nadzorcy (jadro, przerwania,
   persona TOS) przechodzi przez rejestr TT bez zmian; dostep uzytkownika
   wlasnego procesu idzie przez jego drzewo stron 4 KB, w ktorym sa tylko
   obraz, stos i bloki ALLOC tego procesu.  Inny adres = blad magistrali,
   ktory jadro zamienia na zakonczenie procesu (-258). */
typedef struct {uint32_t base,size;} kmmu_region_t;
extern uint8_t kmmu_cpu;                 /* 0: ochrona wylaczona */
extern uint32_t kmmu_page_align;         /* 4096 przy dzialajacej MMU, inaczej 16 */
int kmmu_init(uint8_t cpu_type);
void *kmmu_build(void *old,uint32_t *old_size,const kmmu_region_t *r,unsigned n);
void kmmu_load(void *tree,int force);
void kmmu_leave(void);
static inline uint32_t kmmu_round(uint32_t n){return (n+kmmu_page_align-1u)&~(kmmu_page_align-1u);}
#endif
