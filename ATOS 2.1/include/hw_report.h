#ifndef ATOS_HW_REPORT_H
#define ATOS_HW_REPORT_H
#include <stdint.h>
/* ATOS_CALL_HW_REPORT (94): BIOS, ISA PnP, cartridge port and ATOS Sound,
   for SYSINFO.  d1 = sizeof(hw_report_t), a0 = buffer (word aligned).
   Separate from SYSTEM_REPORT (56), whose size is a frozen ABI. */
#define HWREPORT_MAGIC   0x48575250UL   /* 'HWRP' */
#define HWREPORT_VERSION 2u          /* 2: PCI section (Aramis v5) */
#define HWREPORT_PCI     8u
#define HWREPORT_CARDS   4u
#define HWREPORT_DEVS    8u
enum { HW_BIOS_UNKNOWN, HW_BIOS_ROM, HW_BIOS_TTRAM };   /* bios_source */
enum { HW_ISA_NOT_RUN, HW_ISA_NO_BUS, HW_ISA_EMPTY, HW_ISA_CARDS };
enum { HW_DEV_OK, HW_DEV_NO_RESOURCES, HW_DEV_NOT_ACTIVE, HW_DEV_UNSUPPORTED };
#define HW_CART_NETUSBEE_ETH 1u
#define HW_CART_NETUSBEE_USB 2u
typedef struct {
    char id[8], name[28];
    uint32_t serial;
    uint8_t csn, ndev, pad[2];
} hw_isa_card_t;                                  /* 44 bytes */
typedef struct {
    char id[8], compat[8], name[28];
    uint8_t card, problem, nio, irq, dma, pad[3];  /* irq/dma 0xff = none */
    uint16_t io[4];
} hw_isa_dev_t;                                   /* 60 bytes */
enum { HW_PCI_NOT_RUN, HW_PCI_NO_BUS, HW_PCI_EMPTY, HW_PCI_DEVICES };   /* = PCI_STATE_* */
typedef struct {
    uint16_t vendor, device;
    uint32_t class_rev;
    uint8_t dev, fn, nranges, problem;
    uint32_t base[3], size[3];                    /* first three ranges, CPU addresses */
    uint8_t is_io[3], int_pin;
} hw_pci_dev_t;                                   /* 40 bytes */
typedef struct {
    uint32_t magic, version, size;
    char bios_version[32];
    uint32_t bios_base;
    uint8_t bios_source, isa_state;
    uint16_t isa_rd_port;
    uint8_t isa_ncards, isa_ndevs, isa_nactive, cart_flags;
    hw_isa_card_t card[HWREPORT_CARDS];
    hw_isa_dev_t dev[HWREPORT_DEVS];
    /* ATOS Sound (ASND): transport present, NatFeats id, exchanges, errors */
    uint32_t snd_available, snd_id, snd_calls, snd_errors;
    /* v2: PCI (Aramis v5 card, PLX 9054), from the ROM's PnP scan */
    uint8_t pci_state, pci_n, pci_pad[2];
    uint32_t pci_mem_used, pci_io_used;
    hw_pci_dev_t pci[HWREPORT_PCI];
    /* v2: active display adapter (live): name from the video driver
       ("ATI RADEON 7000/VE (RV100) 32 MB, ROM PLL"), monitor from EDID,
       current depth (1/4/8/16/32) and size, number of modes it offers */
    char video_name[48], monitor_name[24];
    uint16_t video_w, video_h, video_modes;
    uint8_t video_bpp, video_pci;
} hw_report_t;
_Static_assert(sizeof(hw_isa_card_t) == 44, "hw report card ABI");
_Static_assert(sizeof(hw_isa_dev_t) == 60, "hw report device ABI");
_Static_assert(sizeof(hw_pci_dev_t) == 40, "hw report PCI device ABI");
_Static_assert(sizeof(hw_report_t) == 728 + 12 + 8 * 40 + 80, "hw report ABI");
#endif
