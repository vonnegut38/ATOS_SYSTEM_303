#ifndef ATOS_ISA_PNP_H
#define ATOS_ISA_PNP_H
#include <stdint.h>
/* ISA Plug and Play for the ATOS BIOS.
 *
 * Protocol and resource parsing follow the ISA PnP 1.0a specification; the
 * structure is based on FreeBSD's isa/pnp.c by way of the Raven 060 ISA BIOS
 * (Anders Granlund, BSD-2-Clause, see licenses/raven-isa-bios-BSD2.txt).
 * Differences from that code:
 *   - resources are ASSIGNED without conflicts (per-device alternatives from
 *     the dependent function sets, a map of used I/O, IRQ and DMA, legacy
 *     ranges reserved) instead of always taking the first minimum,
 *   - resource data is parsed byte by byte (no word reads from odd
 *     addresses, so it runs on a 68000),
 *   - every port access goes through isa_pnp_bus_t, so the same code is
 *     tested on the host against an emulated card (tests/test_isa_pnp.c).
 */
#define ISA_PNP_MAX_CARDS 4
#define ISA_PNP_MAX_DEVS  8
#define ISA_PNP_MAX_IO    4
#define ISA_PNP_NAME      28
#define ISA_PNP_NONE      0xffu

typedef struct {
    int  (*read8)(uint16_t port, uint8_t *value);   /* 0 = bus error */
    int  (*write8)(uint16_t port, uint8_t value);
    void (*delay_us)(uint32_t us);
} isa_pnp_bus_t;

enum isa_pnp_problem {
    ISA_PNP_OK = 0,
    ISA_PNP_NO_RESOURCES,      /* no alternative fits next to the others */
    ISA_PNP_NOT_ACTIVE,        /* the card did not take the configuration */
    ISA_PNP_UNSUPPORTED        /* level-only IRQ or nothing configurable */
};

typedef struct {
    uint32_t id;               /* logical device id (compressed EISA) */
    uint32_t compat;           /* first compatible id, 0 = none */
    char     name[ISA_PNP_NAME];
    uint8_t  card;             /* index into isa_pnp_result_t.card */
    uint8_t  ldn;
    uint8_t  problem;          /* enum isa_pnp_problem */
    uint8_t  nio;
    uint16_t io[ISA_PNP_MAX_IO];
    uint8_t  io_len[ISA_PNP_MAX_IO];
    uint8_t  irq;              /* ISA_PNP_NONE = none */
    uint8_t  dma;              /* ISA_PNP_NONE = none */
} isa_pnp_dev_t;

typedef struct {
    uint32_t vendor;           /* card id (compressed EISA) */
    uint32_t serial;
    char     name[ISA_PNP_NAME];
    uint8_t  csn;
    uint8_t  ndev;
} isa_pnp_card_t;

typedef struct {
    uint8_t  bus_ok;           /* the address/write-data ports answered */
    uint8_t  ncards, ndevs, nactive;
    uint16_t rd_port;          /* READ_DATA port that found the cards */
    isa_pnp_card_t card[ISA_PNP_MAX_CARDS];
    isa_pnp_dev_t  dev[ISA_PNP_MAX_DEVS];
} isa_pnp_result_t;

/* BIOS side (hw/isa_bus.c): the scan on the VOFA ISA window and its result. */
enum isa_pnp_state { ISA_PNP_STATE_NOT_RUN, ISA_PNP_STATE_NO_BUS,
                     ISA_PNP_STATE_EMPTY, ISA_PNP_STATE_CARDS };
extern isa_pnp_result_t g_isa_pnp;
extern uint8_t g_isa_pnp_state;
int isa_pnp_bios_scan(void);

/* Find, read, assign and activate every PnP card.  Returns ncards. */
int isa_pnp_run(const isa_pnp_bus_t *bus, isa_pnp_result_t *out);
/* "CTL0031" from a compressed EISA id; out has 8 bytes. */
void isa_pnp_id_string(uint32_t id, char out[8]);
#endif
