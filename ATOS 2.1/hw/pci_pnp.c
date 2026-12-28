/*
 * PCI Plug and Play core - see pci_pnp.h.  SPDX-License-Identifier: BSD-2-Clause.
 * Placement: largest naturally aligned BARs first (memory: prefetchable and non-prefetchable in one window; I/O
 * likewise), as in the usual BIOS/OS allocators (e.g. NetBSD pciconf.c: sort by size, align to size).
 */
#include "pci_pnp.h"

#define CMD_IO      0x0001u
#define CMD_MEM     0x0002u
#define CMD_MASTER  0x0004u

static void zero(void *p, unsigned n) { uint8_t *b = p; while (n--) *b++ = 0; }

typedef struct { uint8_t f, r; uint32_t size; } req_t;

static uint32_t alloc_from(uint32_t *next, uint32_t base, uint32_t limit, uint32_t size)
{
    uint32_t a = (*next + size - 1u) & ~(size - 1u);
    if (a < base || a - base + size > limit || a + size < a) return 0;
    *next = a + size;
    return a;
}

int pci_pnp_configure(const pci_bus_t *B, pci_pnp_result_t *R)
{
    req_t req[PCI_MAX_FUNCS * PCI_MAX_BARS];
    unsigned nreq = 0, i, j;
    uint32_t mem_next = B->mem_pci_base, io_next = B->io_pci_base;
    uint8_t dev, fn;
    zero(R, sizeof *R);
    for (dev = B->first_dev; dev <= B->last_dev; ++dev) {
        for (fn = 0; fn < 8; ++fn) {
            uint32_t id, v, hdr;
            pci_func_t *F;
            uint8_t b;
            if (!B->cfg_read32(B->ctx, 0, dev, fn, 0x00, &id) || (id & 0xffffu) == 0xffffu || (id & 0xffffu) == 0) {
                if (fn == 0) break;
                continue;
            }
            if (R->nfuncs >= PCI_MAX_FUNCS) return R->nfuncs;
            F = &R->func[R->nfuncs++];
            F->bus = 0; F->dev = dev; F->fn = fn;
            F->vendor = (uint16_t)id; F->device = (uint16_t)(id >> 16);
            B->cfg_read32(B->ctx, 0, dev, fn, 0x08, &v); F->class_rev = v;
            B->cfg_read32(B->ctx, 0, dev, fn, 0x0c, &hdr); F->header = (uint8_t)(hdr >> 16);
            B->cfg_read32(B->ctx, 0, dev, fn, 0x2c, &v); F->subvendor = (uint16_t)v; F->subdevice = (uint16_t)(v >> 16);
            B->cfg_read32(B->ctx, 0, dev, fn, 0x3c, &v); F->int_pin = (uint8_t)(v >> 8);
            /* decoders off while sizing */
            B->cfg_read32(B->ctx, 0, dev, fn, 0x04, &v);
            B->cfg_write32(B->ctx, 0, dev, fn, 0x04, v & ~(CMD_IO | CMD_MEM));
            if ((F->header & 0x7f) == 0) {
                for (b = 0; b < 7; ++b) {
                    uint8_t reg = b < 6 ? (uint8_t)(0x10 + 4 * b) : 0x30;
                    uint32_t old, sz, mask;
                    pci_range_t *rg;
                    B->cfg_read32(B->ctx, 0, dev, fn, reg, &old);
                    B->cfg_write32(B->ctx, 0, dev, fn, reg, b < 6 ? 0xffffffffu : 0xfffff800u);
                    B->cfg_read32(B->ctx, 0, dev, fn, reg, &sz);
                    B->cfg_write32(B->ctx, 0, dev, fn, reg, old);
                    if (b == 6) { mask = sz & 0xfffff800u; if (!mask) continue; }
                    else if (sz & 1u) { mask = sz & 0xfffffffcu; mask |= 0xffff0000u; if (!(sz & 0xfffcu)) continue; }
                    else { mask = sz & 0xfffffff0u; if (!mask) continue; }
                    rg = &F->range[F->nranges];
                    rg->bar = b; rg->size = ~mask + 1u;
                    rg->is_io = (uint8_t)(b < 6 && (sz & 1u));
                    rg->is_prefetch = (uint8_t)(b < 6 && !rg->is_io && (sz & 8u));
                    rg->is_64 = (uint8_t)(b < 6 && !rg->is_io && ((sz >> 1) & 3u) == 2u);
                    req[nreq].f = (uint8_t)(R->nfuncs - 1); req[nreq].r = F->nranges; req[nreq].size = rg->size; ++nreq;
                    F->nranges++;
                    if (rg->is_64) {               /* upper half: place below 4 GB */
                        B->cfg_write32(B->ctx, 0, dev, fn, (uint8_t)(reg + 4), 0);
                        ++b;
                    }
                }
            }
            if (fn == 0 && !(F->header & 0x80)) break;     /* single function device */
        }
    }
    /* largest first (insertion sort, n is small) */
    for (i = 1; i < nreq; ++i) {
        req_t t = req[i];
        for (j = i; j > 0 && req[j - 1].size < t.size; --j) req[j] = req[j - 1];
        req[j] = t;
    }
    for (i = 0; i < nreq; ++i) {
        pci_func_t *F = &R->func[req[i].f];
        pci_range_t *rg = &F->range[req[i].r];
        uint32_t a, sz = rg->is_io ? (rg->size < 4u ? 4u : rg->size) : (rg->size < 16u ? 16u : rg->size);
        uint8_t reg = rg->bar < 6 ? (uint8_t)(0x10 + 4 * rg->bar) : 0x30;
        if (rg->is_io) a = alloc_from(&io_next, B->io_pci_base, B->io_size, sz);
        else a = alloc_from(&mem_next, B->mem_pci_base, B->mem_size, sz);
        if (!a) { F->problem = PCI_FN_NO_ROOM; continue; }
        rg->pci_base = a;
        rg->cpu_base = rg->is_io ? a - B->io_pci_base + B->io_cpu_base : a - B->mem_pci_base + B->mem_cpu_base;
        B->cfg_write32(B->ctx, 0, F->dev, F->fn, reg, rg->bar == 6 ? a : a | (rg->is_io ? 0u : 0u));
    }
    R->mem_used = mem_next - B->mem_pci_base; R->io_used = io_next - B->io_pci_base;
    /* enable decoders and bus mastering, interrupt line */
    for (i = 0; i < R->nfuncs; ++i) {
        pci_func_t *F = &R->func[i];
        uint32_t cmd = 0, v;
        unsigned k;
        if (F->problem) { R->nproblems++; continue; }
        for (k = 0; k < F->nranges; ++k) if (F->range[k].bar < 6) cmd |= F->range[k].is_io ? CMD_IO : CMD_MEM;
        B->cfg_read32(B->ctx, 0, F->dev, F->fn, 0x04, &v);
        B->cfg_write32(B->ctx, 0, F->dev, F->fn, 0x04, (v & 0xffff0000u) | (v & 0xfff8u) | cmd | CMD_MASTER);
        if (F->int_pin) {
            B->cfg_read32(B->ctx, 0, F->dev, F->fn, 0x3c, &v);
            B->cfg_write32(B->ctx, 0, F->dev, F->fn, 0x3c, (v & ~0xffu) | B->irq_line);
        }
    }
    return R->nfuncs;
}

int32_t pci_pnp_handle(const pci_pnp_result_t *r, int index)
{
    const pci_func_t *F = &r->func[index];
    return (int32_t)((uint32_t)F->bus << 16 | (uint32_t)F->dev << 11 | (uint32_t)F->fn << 8 | (uint32_t)index);
}

const char *pci_class_name(uint32_t c)
{
    switch (c >> 24) {
    case 0x00: return "OLD";
    case 0x01: return "STORAGE";
    case 0x02: return "NETWORK";
    case 0x03: return "DISPLAY";
    case 0x04: return "MULTIMEDIA";
    case 0x05: return "MEMORY";
    case 0x06: return "BRIDGE";
    case 0x07: return "COMMS";
    case 0x0c: return "SERIAL BUS";
    default:   return "OTHER";
    }
}
