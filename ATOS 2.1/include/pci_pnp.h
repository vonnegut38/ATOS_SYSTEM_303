/*
 * PCI Plug and Play for Atari-class machines (ATOS BIOS, Aramis v5 card) - portable core.
 * Scans bus 0, sizes every BAR, places memory and I/O ranges, enables the devices and records the result for the
 * PCI BIOS (XBIOS 300-342, cookie _PCI). Freestanding C (no libc), bus access through pci_bus_t.
 * Written 22.12.2026 for the Aramis project; SPDX-License-Identifier: BSD-2-Clause.
 * PCI rules: PCI Local Bus Specification 2.2 (header type 0, BAR sizing, command register, class codes).
 */
#ifndef PCI_PNP_H
#define PCI_PNP_H
#include <stdint.h>

#define PCI_MAX_FUNCS   16
#define PCI_MAX_BARS    7          /* 6 BARs + expansion ROM */

typedef struct {
    /* type 0 configuration dword read/write, value in PCI (little endian integer) order; 0 = master abort */
    int (*cfg_read32)(void *ctx, uint8_t bus, uint8_t dev, uint8_t fn, uint8_t reg, uint32_t *val);
    int (*cfg_write32)(void *ctx, uint8_t bus, uint8_t dev, uint8_t fn, uint8_t reg, uint32_t val);
    void *ctx;
    /* PCI address windows this host bridge forwards (PCI side) and where the CPU sees them */
    uint32_t mem_pci_base, mem_size, mem_cpu_base;   /* e.g. $40000000, 512 MB, $40000000 */
    uint32_t io_pci_base, io_size, io_cpu_base;      /* e.g. $1000, 60 KB, $C0001000 */
    uint8_t  first_dev, last_dev;                    /* device numbers to scan */
    uint8_t  irq_line;                               /* value written to the interrupt line register */
} pci_bus_t;

typedef struct {
    uint32_t pci_base, cpu_base, size;
    uint8_t  is_io, is_prefetch, is_64, bar;         /* bar 6 = expansion ROM */
} pci_range_t;

enum { PCI_FN_OK = 0, PCI_FN_NO_ROOM = 1 };

typedef struct {
    uint8_t  bus, dev, fn, header;
    uint16_t vendor, device, subvendor, subdevice;
    uint32_t class_rev;                              /* class << 8 | revision */
    uint8_t  int_pin, nranges, problem, used;
    uint32_t used_cb;                                /* set_card_used callback */
    pci_range_t range[PCI_MAX_BARS];
} pci_func_t;

typedef struct {
    uint8_t  nfuncs, nproblems;
    uint32_t mem_used, io_used;                      /* bytes placed */
    pci_func_t func[PCI_MAX_FUNCS];
} pci_pnp_result_t;

/* scan, size, place, enable; returns number of functions found */
int pci_pnp_configure(const pci_bus_t *bus, pci_pnp_result_t *out);
/* handle used by the PCI BIOS: bus << 16 | dev << 11 | fn << 8 | index (index = position in the table) */
int32_t pci_pnp_handle(const pci_pnp_result_t *r, int index);
const char *pci_class_name(uint32_t class_rev);
#endif
