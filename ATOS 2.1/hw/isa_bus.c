/* ISA bus of the ATOS BIOS: the VOFA adapter's ISA window (I/O 0x00D00000,
 * one byte per port, linear), driven through the bus-error-safe probes, and
 * the ISA PnP scan on it (hw/isa_pnp.c).  Other ISA bridges (Panther/2) get
 * their own isa_pnp_bus_t here once their address map is known. */
#include "hardware.h"
#include "system.h"
#include "isa_pnp.h"
#include "vofa_et4000.h"

isa_pnp_result_t g_isa_pnp;
uint8_t g_isa_pnp_state;            /* enum isa_pnp_state */

static int vofa_rd(uint16_t port, uint8_t *v) { return probe_read8(VOFA_IO + port, v); }
static int vofa_wr(uint16_t port, uint8_t v) { return probe_write8(VOFA_IO + port, v); }
/* Microsecond-scale waits with no timer set up: every MFP register read is a
   full ST-bus cycle (~0.5 us whatever the CPU clock), so two reads cover one
   microsecond with a margin.  PnP only needs lower bounds. */
static void bus_delay(uint32_t us)
{
    volatile uint8_t *gpip = (volatile uint8_t *)0xfffffa01UL;
    uint32_t n = us * 2u;
    while (n--) (void)*gpip;
}
static const isa_pnp_bus_t vofa_bus = {vofa_rd, vofa_wr, bus_delay};

int isa_pnp_bios_scan(void)
{
    g_isa_pnp_state = ISA_PNP_STATE_NO_BUS;
    if (!g_system.nova_present || g_system.nova_adapter != NOVA_ADAPTER_VOFA) return 0;
    (void)isa_pnp_run(&vofa_bus, &g_isa_pnp);
    if (!g_isa_pnp.bus_ok) return 0;
    g_isa_pnp_state = g_isa_pnp.ncards ? ISA_PNP_STATE_CARDS : ISA_PNP_STATE_EMPTY;
    return g_isa_pnp.ncards;
}
