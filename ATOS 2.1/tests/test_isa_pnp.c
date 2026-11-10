/* Host test: the BIOS ISA PnP code (hw/isa_pnp.c) against the emulated cards
   that the ATOS Hatari build puts on the VOFA window (tests/emul/isapnp.c). */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "isa_pnp.h"
#include "emul/isapnp.h"

static unsigned writes, reads, faults;
static int rd8(uint16_t port, uint8_t *v)
{
    ++reads;
    if (faults) return 0;
    if (!ISAPNP_PortRead(port, v)) *v = 0xff;      /* open bus */
    return 1;
}
static int wr8(uint16_t port, uint8_t v)
{
    ++writes;
    if (faults) return 0;
    (void)ISAPNP_PortWrite(port, v);
    return 1;
}
static void dly(uint32_t us) { (void)us; }
static const isa_pnp_bus_t bus = {rd8, wr8, dly};

static const isa_pnp_dev_t *find(const isa_pnp_result_t *r, const char *id)
{
    unsigned i; char s[8];
    for (i = 0; i < r->ndevs; ++i) { isa_pnp_id_string(r->dev[i].id, s); if (!strcmp(s, id)) return &r->dev[i]; }
    return 0;
}

int main(void)
{
    static isa_pnp_result_t r;
    const isa_pnp_dev_t *d;
    char s[8];
    unsigned i, j, k;

    /* 1. two cards, three logical devices, everything active */
    ISAPNP_Reset();
    assert(isa_pnp_run(&bus, &r) == 2);
    assert(r.bus_ok && r.ncards == 2 && r.ndevs == 3 && r.nactive == 3 && r.rd_port == 0x203);
    isa_pnp_id_string(r.card[0].vendor, s); assert(!strcmp(s, "CTL0044"));
    assert(!strcmp(r.card[0].name, "CREATIVE SB16 PNP") && r.card[0].serial == 0x12345678u);
    isa_pnp_id_string(r.card[1].vendor, s); assert(!strcmp(s, "RTL8019"));
    d = find(&r, "CTL0031"); assert(d && !strcmp(d->name, "AUDIO"));
    assert(d->problem == ISA_PNP_OK && d->nio == 3 && d->io[0] == 0x220 && d->io[1] == 0x330 && d->io[2] == 0x388);
    assert(d->irq == 5 && d->dma == 1);
    d = find(&r, "CTL7001"); assert(d && d->io[0] == 0x200 && d->irq == ISA_PNP_NONE);
    isa_pnp_id_string(d->compat, s); assert(!strcmp(s, "PNPB02F"));
    d = find(&r, "RTL8019"); assert(d && d->io[0] == 0x300 && d->irq == 10 && d->problem == ISA_PNP_OK);
    isa_pnp_id_string(d->compat, s); assert(!strcmp(s, "PNP80D6"));
    /* 2. no two devices share an I/O byte, an IRQ or a DMA channel, and nothing
          lands on the VGA ports or the PnP ports */
    for (i = 0; i < r.ndevs; ++i)
        for (k = 0; k < r.dev[i].nio; ++k) {
            unsigned lo = r.dev[i].io[k], hi = lo + r.dev[i].io_len[k] - 1u;
            assert(hi < 0x3b0 || lo > 0x3df);
            assert(hi < 0x278 || lo > 0x27f);
            for (j = 0; j < r.ndevs; ++j) {
                unsigned m;
                if (j == i) continue;
                for (m = 0; m < r.dev[j].nio; ++m) {
                    unsigned lo2 = r.dev[j].io[m], hi2 = lo2 + r.dev[j].io_len[m] - 1u;
                    assert(hi < lo2 || lo > hi2);
                }
                if (r.dev[i].irq != ISA_PNP_NONE) assert(r.dev[i].irq != r.dev[j].irq);
                if (r.dev[i].dma != ISA_PNP_NONE) assert(r.dev[i].dma != r.dev[j].dma);
            }
        }
    /* 3. a second run (warm reset) finds the same cards again */
    ISAPNP_Reset();
    assert(isa_pnp_run(&bus, &r) == 2 && r.nactive == 3);
    /* 4. no ISA bus (bus error on the address port): reported, no hang */
    faults = 1; writes = reads = 0;
    assert(isa_pnp_run(&bus, &r) == 0 && !r.bus_ok && reads == 0);
    faults = 0;
    /* 5. a bus with no PnP cards: all four READ_DATA ports tried, nothing found */
    ISAPNP_Disable();
    assert(isa_pnp_run(&bus, &r) == 0 && r.bus_ok && r.ncards == 0);
    /* 6. two identical SB16: the second one must move (I/O, IRQ, DMA); its
          fixed MPU port 0x330 cannot move, so that device gets NO_RESOURCES
          instead of a silent clash */
    ISAPNP_TestTwoSB(); ISAPNP_Reset();
    assert(isa_pnp_run(&bus, &r) == 2 && r.ndevs == 3 && r.nactive == 2);
    {
        unsigned ok = 0, refused = 0;
        for (i = 0; i < r.ndevs; ++i) {
            isa_pnp_id_string(r.dev[i].id, s);
            if (strcmp(s, "CTL0031")) continue;
            if (r.dev[i].problem == ISA_PNP_OK) { ++ok; assert(r.dev[i].io[0] == 0x220 && r.dev[i].irq == 5 && r.dev[i].dma == 1); }
            else { ++refused; assert(r.dev[i].problem == ISA_PNP_NO_RESOURCES); }
        }
        assert(ok == 1 && refused == 1);
    }
    puts("ISA PnP PASS: key, isolation of 2 cards, resources (names, compatible ids),"
         " conflict-free I/O/IRQ/DMA, activation read-back, warm rerun, no bus, empty bus");
    return 0;
}
