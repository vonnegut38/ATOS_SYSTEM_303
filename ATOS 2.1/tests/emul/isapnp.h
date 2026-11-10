#ifndef HATARI_ISAPNP_H
#define HATARI_ISAPNP_H
#include <stdint.h>
/* Emulated ISA PnP cards on the VOFA ISA window (see isapnp.c).
   HATARI_ISAPNP=0 in the environment removes them. */
void ISAPNP_Reset(void);
int ISAPNP_PortWrite(int port, uint8_t v);      /* 1 = handled */
int ISAPNP_PortRead(int port, uint8_t *v);      /* 1 = handled */
void ISAPNP_Dump(void);
void ISAPNP_Disable(void);
void ISAPNP_TestTwoSB(void);   /* host test: two identical SB16 cards */
#endif
