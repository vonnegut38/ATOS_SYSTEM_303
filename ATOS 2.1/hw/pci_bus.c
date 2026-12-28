/*
 * PCI option of the Aramis v5 card (68040/68060 for the Mega ST) - BIOS side.
 * Detects the glue CPLD (U41) and the PLX PCI 9054 (U40), sets up the PLX direct-master windows and runs
 * PCI Plug and Play (hw/pci_pnp.c).  The result goes to the kernel through the boot handoff (pci_pnp).
 *   CPU $40000000-$5FFFFFFF = PCI memory (same address), $C0000000-$C000FFFF = PCI I/O 0-$FFFF,
 *   $E0000000 glue registers (version $31..$3F at +$0C; v1.3 = $33), $E8000000 PLX local registers (CCS#).
 * PLX registers (PCI 9054 data book, local configuration registers): DMRR $9C, DMLBAM $A0, DMLBAI $A4,
 * DMPBAM $A8 (bit 0 memory, bit 1 I/O direct master), DMCFGA $AC (31 enable, 23-16 bus, 15-11 device,
 * 10-8 function, 7-2 register).  Byte lanes are address invariant: 32-bit PCI values are byte swapped.
 * Aramis project, 22.12.2026.  SPDX-License-Identifier: BSD-2-Clause.
 */
#include "hardware.h"
#include "pci_pnp.h"
#include "pci_bus.h"

pci_pnp_result_t g_pci_pnp;
uint8_t g_pci_state = PCI_STATE_NOT_RUN;

#define GLUE   0xE0000000UL
#define PLX    0xE8000000UL
#define PCIMEM 0x40000000UL
#define PCIIO  0xC0000000UL

static uint32_t swap32(uint32_t v)
{ return (v >> 24) | ((v >> 8) & 0xff00u) | ((v << 8) & 0xff0000u) | (v << 24); }

static uint32_t cfga(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t reg)
{ return 0x80000000UL | (uint32_t)bus << 16 | (uint32_t)dev << 11 | (uint32_t)fn << 8 | (reg & 0xfcu); }

static int cfg_rd(void *ctx, uint8_t bus, uint8_t dev, uint8_t fn, uint8_t reg, uint32_t *val)
{
    uint32_t v; int ok;
    (void)ctx;
    if (!probe_write32(PLX + 0xac, cfga(bus, dev, fn, reg))) return 0;
    ok = probe_read32(PCIIO, &v);
    (void)probe_write32(PLX + 0xac, 0);
    *val = ok ? swap32(v) : 0xffffffffUL;
    return ok;
}

static int cfg_wr(void *ctx, uint8_t bus, uint8_t dev, uint8_t fn, uint8_t reg, uint32_t val)
{
    int ok;
    (void)ctx;
    if (!probe_write32(PLX + 0xac, cfga(bus, dev, fn, reg))) return 0;
    ok = probe_write32(PCIIO, swap32(val));
    (void)probe_write32(PLX + 0xac, 0);
    return ok;
}

void pci_bus_detect(void)
{
    uint32_t v;
    pci_bus_t b;
    g_pci_state = PCI_STATE_NO_BUS;
    /* 32-bit addresses only exist on an 020+ card; the probes are bus-error safe either way */
    if (!probe_read32(GLUE + 0x0c, &v) || (v >> 28) != 0x3u || ((v >> 24) & 0xfu) == 0u) return;   /* glue $31..$3F */
    if (!probe_read32(PLX, &v) || v != 0x905410B5UL) return;
    (void)probe_write32(GLUE + 0x08, 0);               /* release PCI RST#, LED automatic */
    (void)probe_write32(PLX + 0x9c, 0xE0000000UL);     /* DMRR: 512 MB */
    (void)probe_write32(PLX + 0xa0, PCIMEM);           /* DMLBAM */
    (void)probe_write32(PLX + 0xa4, PCIIO);            /* DMLBAI */
    (void)probe_write32(PLX + 0xa8, PCIMEM | 3u);      /* DMPBAM: PCI = CPU address, memory + I/O on */
    (void)probe_write32(PLX + 0xac, 0);
    b.cfg_read32 = cfg_rd; b.cfg_write32 = cfg_wr; b.ctx = 0;
    b.mem_pci_base = PCIMEM; b.mem_size = 0x20000000UL; b.mem_cpu_base = PCIMEM;
    b.io_pci_base = 0x1000u; b.io_size = 0xf000u; b.io_cpu_base = PCIIO + 0x1000u;
    b.first_dev = 0; b.last_dev = 20; b.irq_line = 5;
    pci_pnp_configure(&b, &g_pci_pnp);
    g_pci_state = g_pci_pnp.nfuncs ? PCI_STATE_DEVICES : PCI_STATE_EMPTY;
}
