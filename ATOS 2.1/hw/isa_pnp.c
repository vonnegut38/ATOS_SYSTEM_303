/*
 * ISA Plug and Play for the ATOS BIOS - see include/isa_pnp.h.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 * Portions: Copyright (c) 1996 Sujal M. Patel (FreeBSD isa/pnp.c),
 *           Copyright (c) 2024-2025 Anders Granlund (Raven ISA BIOS).
 * ATOS changes: Copyright (c) 2026 ATOS authors.  Same licence.
 */
#include "isa_pnp.h"

#define ADDR_PORT   0x0279u
#define WDATA_PORT  0x0a79u

#define REG_SET_RD      0x00u
#define REG_ISOLATION   0x01u
#define REG_CONFIG_CTL  0x02u
#define   CTL_RESET       0x01u
#define   CTL_WAIT_KEY    0x02u
#define   CTL_RESET_CSN   0x04u
#define REG_WAKE        0x03u
#define REG_RES_DATA    0x04u
#define REG_STATUS      0x05u
#define REG_CSN         0x06u
#define REG_LDN         0x07u
#define REG_ACTIVATE    0x30u
#define REG_IO_HI(i)    (uint8_t)(0x60u + 2u * (i))
#define REG_IO_LO(i)    (uint8_t)(0x61u + 2u * (i))
#define REG_IRQ(i)      (uint8_t)(0x70u + 2u * (i))
#define REG_IRQ_TYPE(i) (uint8_t)(0x71u + 2u * (i))
#define REG_DMA(i)      (uint8_t)(0x74u + (i))

/* Alternatives of one logical device (base set + dependent function sets). */
#define MAX_CONF   6
#define MAX_RANGE  ISA_PNP_MAX_IO
typedef struct { uint16_t min, max, align; uint8_t len; } io_range_t;
typedef struct {
    uint8_t nio, nirq, ndma, level_only;
    io_range_t io[MAX_RANGE];
    uint16_t irqmask[2];
    uint8_t dmamask[2];
} conf_t;
typedef struct { uint8_t nconf; conf_t conf[MAX_CONF]; } alts_t;

/* freestanding: struct assignment would call memcpy */
static void conf_copy(conf_t *d, const conf_t *s)
{ unsigned i; for (i = 0; i < sizeof *d; ++i) ((uint8_t *)d)[i] = ((const uint8_t *)s)[i]; }

static const isa_pnp_bus_t *B;
static uint8_t bus_fault;

static void out8(uint16_t port, uint8_t v) { if (!B->write8(port, v)) bus_fault = 1; }
static uint8_t in8(uint16_t port) { uint8_t v = 0xffu; if (!B->read8(port, &v)) bus_fault = 1; return v; }
static void wreg(uint8_t r, uint8_t v) { out8(ADDR_PORT, r); out8(WDATA_PORT, v); }
static uint8_t rreg(uint16_t rd, uint8_t r) { out8(ADDR_PORT, r); return in8(rd); }

static void copy_name(char *d, const uint8_t *s, unsigned n)
{
    unsigned i, k = 0;
    for (i = 0; i < n && k + 1u < ISA_PNP_NAME; ++i) {
        uint8_t c = s[i];
        if (c >= 'a' && c <= 'z') c = (uint8_t)(c - 32u);     /* ROM font: upper case */
        if (c < 32u || c > 126u) c = ' ';
        d[k++] = (char)c;
    }
    while (k && d[k - 1u] == ' ') --k;
    d[k] = 0;
}

void isa_pnp_id_string(uint32_t id, char out[8])
{
    static const char hex[] = "0123456789ABCDEF";
    out[0] = (char)('@' + ((id >> 26) & 31u));
    out[1] = (char)('@' + ((id >> 21) & 31u));
    out[2] = (char)('@' + ((id >> 16) & 31u));
    out[3] = hex[(id >> 12) & 15u];
    out[4] = hex[(id >> 8) & 15u];
    out[5] = hex[(id >> 4) & 15u];
    out[6] = hex[id & 15u];
    out[7] = 0;
}

static uint32_t be32(const uint8_t *p)
{ return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }

static void send_key(void)
{
    uint8_t k = 0x6au; unsigned i;
    out8(ADDR_PORT, 0); out8(ADDR_PORT, 0);
    for (i = 0; i < 32u; ++i) {
        out8(ADDR_PORT, k);
        k = (uint8_t)((k >> 1) | (((k ^ (k >> 1)) << 7) & 0x80u));
    }
}

static int read_res_byte(uint16_t rd, uint8_t *v)
{
    unsigned t;
    out8(ADDR_PORT, REG_STATUS);
    for (t = 0; t < 200u; ++t) {
        if (in8(rd) & 1u) break;
        B->delay_us(20u);
    }
    if (t == 200u) return 0;
    out8(ADDR_PORT, REG_RES_DATA);
    *v = in8(rd);
    return 1;
}

/* ---- resource data: one card, parsed while reading -------------------- */
static isa_pnp_result_t *R;
static alts_t alts[ISA_PNP_MAX_DEVS];

static int read_card(uint16_t rd, uint8_t csn, uint8_t cardix)
{
    uint8_t b[32];                 /* first 32 bytes of each item: names fit */
    unsigned guard = 0, i;
    int dev = -1, in_dep = 0;
    conf_t *cur = 0;
    isa_pnp_card_t *card = &R->card[cardix];
    /* Wake[CSN] restarts the resource pointer at the serial identifier. */
    wreg(REG_WAKE, csn);
    for (i = 0; i < 9u; ++i) if (!read_res_byte(rd, &b[i])) return 0;
    while (guard < 2048u) {
        uint8_t tag; unsigned len, n;
        if (!read_res_byte(rd, &tag)) return 0;
        ++guard;
        if (!(tag & 0x80u)) { n = (tag >> 3) & 15u; len = tag & 7u; }
        else {
            uint8_t lo, hi;
            if (!read_res_byte(rd, &lo) || !read_res_byte(rd, &hi)) return 0;
            n = tag; len = (unsigned)lo | ((unsigned)hi << 8); guard += 2u;
        }
        /* keep at most 32 bytes of the item, skip the rest */
        for (i = 0; i < len; ++i) {
            uint8_t v;
            if (!read_res_byte(rd, &v)) return 0;
            if (i < sizeof b) b[i] = v;
        }
        guard += len;
        if (len > sizeof b) len = sizeof b;
        switch (n) {
        case 0x02:                                         /* logical device */
            if (R->ndevs >= ISA_PNP_MAX_DEVS || len < 4u) { dev = -2; cur = 0; break; }
            dev = R->ndevs++;
            {
                isa_pnp_dev_t *d = &R->dev[dev];
                alts_t *a = &alts[dev];
                d->id = be32(b); d->compat = 0; d->name[0] = 0;
                d->card = cardix; d->ldn = card->ndev++; d->problem = ISA_PNP_OK;
                d->nio = 0; d->irq = ISA_PNP_NONE; d->dma = ISA_PNP_NONE;
                a->nconf = 1;
                for (i = 0; i < sizeof a->conf[0]; ++i) ((uint8_t *)&a->conf[0])[i] = 0;
                cur = &a->conf[0];
                in_dep = 0;
            }
            break;
        case 0x03:                                         /* compatible id */
            if (dev >= 0 && len >= 4u && !R->dev[dev].compat) R->dev[dev].compat = be32(b);
            break;
        case 0x04:                                         /* IRQ */
            if (cur && cur->nirq < 2u && len >= 2u) {
                uint8_t info = len >= 3u ? b[2] : 0x01u;
                cur->irqmask[cur->nirq++] = (uint16_t)(b[0] | (b[1] << 8));
                if (!(info & 0x01u)) cur->level_only = 1;  /* ISA wants high/edge */
            }
            break;
        case 0x05:                                         /* DMA */
            if (cur && cur->ndma < 2u && len >= 1u) cur->dmamask[cur->ndma++] = b[0];
            break;
        case 0x06:                                         /* start dependent */
            if (dev >= 0) {
                alts_t *a = &alts[dev];
                if (!in_dep) { in_dep = 1; }
                if (a->nconf < MAX_CONF) {
                    conf_t *c = &a->conf[a->nconf++];
                    conf_copy(c, &a->conf[0]);             /* dependent = base + its own */
                    cur = c;
                } else cur = 0;
            }
            break;
        case 0x07:                                         /* end dependent */
            cur = 0;                                       /* nothing follows normally */
            break;
        case 0x08:                                         /* I/O range */
            if (cur && cur->nio < MAX_RANGE && len >= 7u) {
                io_range_t *r = &cur->io[cur->nio++];
                r->min = (uint16_t)(b[1] | (b[2] << 8));
                r->max = (uint16_t)(b[3] | (b[4] << 8));
                r->align = b[5] ? b[5] : 1u;
                r->len = b[6];
            }
            break;
        case 0x09:                                         /* fixed I/O */
            if (cur && cur->nio < MAX_RANGE && len >= 3u) {
                io_range_t *r = &cur->io[cur->nio++];
                r->min = r->max = (uint16_t)((b[0] | (b[1] << 8)) & 0x3ffu);
                r->align = 1u; r->len = b[2];
            }
            break;
        case 0x0f:                                         /* end */
            /* With dependent sets the base set is only a template. */
            {
                int k;
                for (k = 0; k < (int)R->ndevs; ++k) {
                    alts_t *a = &alts[k];
                    if (R->dev[k].card != cardix || a->nconf < 2u) continue;
                    for (i = 1; i < a->nconf; ++i) conf_copy(&a->conf[i - 1u], &a->conf[i]);
                    a->nconf--;
                }
            }
            return 1;
        case 0x82:                                         /* ANSI name */
            if (dev >= 0) copy_name(R->dev[dev].name, b, len);
            else if (dev == -1) copy_name(card->name, b, len);
            break;
        default:
            break;                                         /* version, vendor, mem: ignored */
        }
    }
    return 0;
}

/* ---- isolation --------------------------------------------------------- */
static int isolate(uint16_t rd)
{
    uint8_t csn;
    R->ncards = 0;
    wreg(REG_CONFIG_CTL, CTL_RESET | CTL_WAIT_KEY | CTL_RESET_CSN);
    B->delay_us(2000u);
    send_key();
    wreg(REG_CONFIG_CTL, CTL_RESET | CTL_RESET_CSN);
    B->delay_us(2000u);
    wreg(REG_WAKE, 0);
    wreg(REG_SET_RD, (uint8_t)(rd >> 2));
    B->delay_us(1000u);
    for (csn = 1; csn <= ISA_PNP_MAX_CARDS; ++csn) {
        uint8_t id[9], crc = 0x6au; unsigned i; int any = 0;
        wreg(REG_WAKE, 0);
        out8(ADDR_PORT, REG_ISOLATION);
        B->delay_us(1000u);
        for (i = 0; i < 9u; ++i) id[i] = 0;
        for (i = 0; i < 72u; ++i) {
            uint8_t a = in8(rd), c;
            B->delay_us(250u);
            c = in8(rd);
            B->delay_us(250u);
            {
                int bit = (a == 0x55u && c == 0xaau) ? 1 : 0;
                any |= bit;
                if (i < 64u) crc = (uint8_t)((crc >> 1) | (((crc ^ (crc >> 1) ^ (uint8_t)bit) << 7) & 0x80u));
                id[i / 8u] = (uint8_t)((id[i / 8u] >> 1) | (bit ? 0x80u : 0u));
            }
            if (bus_fault) return 0;
        }
        if (!any || id[8] != crc) break;
        wreg(REG_CSN, csn);
        {
            isa_pnp_card_t *c = &R->card[R->ncards];
            c->vendor = be32(id);
            c->serial = (uint32_t)id[4] | ((uint32_t)id[5] << 8) | ((uint32_t)id[6] << 16) | ((uint32_t)id[7] << 24);
            c->csn = csn; c->ndev = 0; c->name[0] = 0;
            if (!read_card(rd, csn, R->ncards)) break;
            R->ncards++;
        }
    }
    return R->ncards;
}

/* ---- resource assignment ------------------------------------------------ */
#define MAX_USED 40
static struct { uint16_t lo, hi; } used[MAX_USED];
static unsigned nused;
static uint16_t irq_used;
static uint8_t dma_used;

static void reserve(uint16_t lo, uint16_t hi)
{ if (nused < MAX_USED) { used[nused].lo = lo; used[nused].hi = hi; ++nused; } }
static int io_free(uint16_t lo, uint16_t hi)
{
    unsigned i;
    if (hi > 0x3ffu) return 0;                       /* 10-bit ISA I/O */
    for (i = 0; i < nused; ++i) if (lo <= used[i].hi && hi >= used[i].lo) return 0;
    return 1;
}
static void reserve_legacy(uint16_t rd)
{
    nused = 0;
    reserve(0x000u, 0x0ffu);                         /* motherboard on a PC */
    reserve(0x1f0u, 0x1f7u); reserve(0x3f6u, 0x3f7u);/* IDE */
    reserve(0x3b0u, 0x3dfu);                         /* VGA: the ET4000 */
    reserve(0x278u, 0x27fu);                         /* PnP address / LPT */
    /* READ_DATA (rd) is NOT reserved: the cards stop decoding it once they are
       back in Wait for Key, and 0x203 lies inside the game port range. */
    (void)rd;
    irq_used = (uint16_t)((1u << 0) | (1u << 1) | (1u << 2) | (1u << 8) | (1u << 13));
    dma_used = (uint8_t)(1u << 4);
}

static const uint8_t irq_pref[] = {5, 7, 10, 11, 9, 12, 15, 3, 4, 6, 14};

static int try_conf(const conf_t *c, isa_pnp_dev_t *d)
{
    unsigned i, k;
    uint16_t base[MAX_RANGE];
    uint8_t irq = ISA_PNP_NONE, dma = ISA_PNP_NONE;
    unsigned save = nused;
    if (c->level_only) return -1;
    for (i = 0; i < c->nio; ++i) {
        const io_range_t *r = &c->io[i];
        uint32_t b;
        int ok = 0;
        if (!r->len) { base[i] = 0; continue; }
        for (b = r->min; b <= r->max; b += r->align) {
            if (io_free((uint16_t)b, (uint16_t)(b + r->len - 1u))) { ok = 1; break; }
            if (r->align == 0u) break;
        }
        if (!ok) { nused = save; return 0; }
        base[i] = (uint16_t)b;
        reserve((uint16_t)b, (uint16_t)(b + r->len - 1u));
    }
    if (c->nirq) {
        for (k = 0; k < sizeof irq_pref; ++k) {
            uint8_t q = irq_pref[k];
            if ((c->irqmask[0] & (1u << q)) && !(irq_used & (1u << q))) { irq = q; break; }
        }
        if (irq == ISA_PNP_NONE) { nused = save; return 0; }
    }
    if (c->ndma) {
        for (k = 0; k < 8u; ++k)
            if ((c->dmamask[0] & (1u << k)) && !(dma_used & (1u << k))) { dma = (uint8_t)k; break; }
        if (dma == ISA_PNP_NONE) { nused = save; return 0; }
    }
    d->nio = c->nio;
    for (i = 0; i < c->nio; ++i) { d->io[i] = base[i]; d->io_len[i] = c->io[i].len; }
    d->irq = irq; d->dma = dma;
    if (irq != ISA_PNP_NONE) irq_used |= (uint16_t)(1u << irq);
    if (dma != ISA_PNP_NONE) dma_used |= (uint8_t)(1u << dma);
    return 1;
}

static void configure(uint16_t rd, isa_pnp_dev_t *d, int ok)
{
    unsigned i;
    wreg(REG_WAKE, R->card[d->card].csn);
    wreg(REG_LDN, d->ldn);
    for (i = 0; i < 4u; ++i) {
        uint16_t v = (ok && i < d->nio) ? d->io[i] : 0u;
        wreg(REG_IO_HI(i), (uint8_t)(v >> 8)); wreg(REG_IO_LO(i), (uint8_t)v);
    }
    wreg(REG_IRQ(0), (uint8_t)((ok && d->irq != ISA_PNP_NONE) ? d->irq : 0u));
    wreg(REG_IRQ_TYPE(0), 0x02u);                    /* edge, high */
    wreg(REG_IRQ(1), 0u); wreg(REG_IRQ_TYPE(1), 0x02u);
    wreg(REG_DMA(0), (uint8_t)((ok && d->dma != ISA_PNP_NONE) ? d->dma : 4u));
    wreg(REG_DMA(1), 4u);
    wreg(REG_ACTIVATE, (uint8_t)(ok ? 1u : 0u));
    if (ok) {
        /* read back: the card really holds what we assigned */
        uint8_t a = rreg(rd, REG_ACTIVATE);
        uint16_t io0 = (uint16_t)((rreg(rd, REG_IO_HI(0)) << 8) | rreg(rd, REG_IO_LO(0)));
        if (!(a & 1u) || (d->nio && io0 != d->io[0])) d->problem = ISA_PNP_NOT_ACTIVE;
    }
}

int isa_pnp_run(const isa_pnp_bus_t *bus, isa_pnp_result_t *out)
{
    static const uint16_t rd_ports[] = {0x203u, 0x20bu, 0x213u, 0x2bbu};
    unsigned p, i;
    B = bus; R = out; bus_fault = 0;
    for (i = 0; i < sizeof *out; ++i) ((uint8_t *)out)[i] = 0;
    /* The address port must at least be writable (no bus error). */
    if (!B->write8(ADDR_PORT, 0)) return 0;
    out->bus_ok = 1;
    for (p = 0; p < sizeof rd_ports / sizeof rd_ports[0]; ++p) {
        out->ndevs = 0;
        if (isolate(rd_ports[p]) > 0) { out->rd_port = rd_ports[p]; break; }
        if (bus_fault) { out->bus_ok = 0; return 0; }
    }
    if (!out->ncards) { wreg(REG_CONFIG_CTL, CTL_WAIT_KEY); return 0; }
    reserve_legacy(out->rd_port);
    for (i = 0; i < out->ndevs; ++i) {
        isa_pnp_dev_t *d = &out->dev[i];
        alts_t *a = &alts[i];
        unsigned k; int r = 0, any_cfg = 0;
        for (k = 0; k < a->nconf && r <= 0; ++k) {
            const conf_t *c = &a->conf[k];
            if (c->nio || c->nirq || c->ndma) any_cfg = 1;
            r = try_conf(c, d);
        }
        if (!any_cfg) d->problem = ISA_PNP_UNSUPPORTED;
        else if (r <= 0) d->problem = r < 0 ? ISA_PNP_UNSUPPORTED : ISA_PNP_NO_RESOURCES;
        configure(out->rd_port, d, d->problem == ISA_PNP_OK);
        if (d->problem == ISA_PNP_OK) out->nactive++;
    }
    wreg(REG_CONFIG_CTL, CTL_WAIT_KEY);
    return out->ncards;
}
