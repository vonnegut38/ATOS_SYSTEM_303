/* Hardware report for SYSINFO (ATOS_CALL_HW_REPORT): what the BIOS found
 * (its version and where it runs, the ISA PnP scan), the cartridge port and
 * the ATOS Sound transport.  The BIOS data is copied once at bring-up from
 * the handoff: the ROM's RAM is not ours afterwards. */
#include "boot_protocol.h"
#include "hw_report.h"
#include "isa_pnp.h"
#include "pci_pnp.h"

static hw_report_t khw;
/* Full PnP result kept by the kernel: drivers of PCI cards (RADEON.SYS) need
   every range, the expansion ROM included, which the short report drops. */
static pci_pnp_result_t kpci;
static uint8_t kpci_valid;
const void *khw_pci_result(void){return kpci_valid?(const void *)&kpci:(const void *)0;}

static void put_text(char *d, const char *s, unsigned cap)
{
    unsigned i = 0;
    if (s) while (s[i] && i + 1u < cap) { d[i] = s[i]; ++i; }
    d[i] = 0;
}

void khw_capture(const boot_handoff_t *h)
{
    unsigned i;
    uint8_t *p = (uint8_t *)&khw;
    for (i = 0; i < sizeof khw; ++i) p[i] = 0;
    khw.magic = HWREPORT_MAGIC; khw.version = HWREPORT_VERSION; khw.size = sizeof khw;
    khw.cart_flags = (uint8_t)((h->netusbee_ethernet ? HW_CART_NETUSBEE_ETH : 0u) |
                               (h->netusbee_usb ? HW_CART_NETUSBEE_USB : 0u));
    if (h->size < offsetof(boot_handoff_t, pci_pnp) || !h->bios_version) {
        khw.bios_source = HW_BIOS_UNKNOWN;               /* ROM older than the report */
        put_text(khw.bios_version, "older BIOS (no report)", sizeof khw.bios_version);
        return;
    }
    put_text(khw.bios_version, h->bios_version, sizeof khw.bios_version);
    khw.bios_base = h->bios_base;
    khw.bios_source = h->bios_in_ttram ? HW_BIOS_TTRAM : HW_BIOS_ROM;
    khw.isa_state = h->isa_state;
    /* PCI: appended to the handoff 22.12.2026; older ROMs leave it "not run" */
    if (h->size >= sizeof(boot_handoff_t)) {
        khw.pci_state = h->pci_state;
        if (h->pci_pnp && h->pci_state == HW_PCI_DEVICES) {
            const pci_pnp_result_t *r = (const pci_pnp_result_t *)h->pci_pnp;
            {const uint8_t *src = (const uint8_t *)r; uint8_t *dst = (uint8_t *)&kpci; unsigned b;
             for (b = 0; b < sizeof kpci; ++b) dst[b] = src[b];
             kpci_valid = 1u;}
            khw.pci_n = r->nfuncs > HWREPORT_PCI ? HWREPORT_PCI : r->nfuncs;
            khw.pci_mem_used = r->mem_used; khw.pci_io_used = r->io_used;
            for (i = 0; i < khw.pci_n; ++i) {
                const pci_func_t *f = &r->func[i];
                hw_pci_dev_t *o = &khw.pci[i];
                unsigned k;
                o->vendor = f->vendor; o->device = f->device; o->class_rev = f->class_rev;
                o->dev = f->dev; o->fn = f->fn; o->problem = f->problem; o->int_pin = f->int_pin;
                o->nranges = f->nranges > 3u ? 3u : f->nranges;
                for (k = 0; k < o->nranges; ++k) {
                    o->base[k] = f->range[k].cpu_base; o->size[k] = f->range[k].size; o->is_io[k] = f->range[k].is_io;
                }
            }
        }
    }
    if (h->isa_pnp && h->isa_state == HW_ISA_CARDS) {
        const isa_pnp_result_t *r = (const isa_pnp_result_t *)h->isa_pnp;
        khw.isa_rd_port = r->rd_port;
        khw.isa_ncards = r->ncards > HWREPORT_CARDS ? HWREPORT_CARDS : r->ncards;
        khw.isa_ndevs = r->ndevs > HWREPORT_DEVS ? HWREPORT_DEVS : r->ndevs;
        khw.isa_nactive = r->nactive;
        for (i = 0; i < khw.isa_ncards; ++i) {
            isa_pnp_id_string(r->card[i].vendor, khw.card[i].id);
            put_text(khw.card[i].name, r->card[i].name, sizeof khw.card[i].name);
            khw.card[i].serial = r->card[i].serial;
            khw.card[i].csn = r->card[i].csn; khw.card[i].ndev = r->card[i].ndev;
        }
        for (i = 0; i < khw.isa_ndevs; ++i) {
            const isa_pnp_dev_t *d = &r->dev[i];
            hw_isa_dev_t *o = &khw.dev[i];
            unsigned k;
            isa_pnp_id_string(d->id, o->id);
            if (d->compat) isa_pnp_id_string(d->compat, o->compat);
            put_text(o->name, d->name, sizeof o->name);
            o->card = d->card; o->problem = d->problem;
            o->nio = d->nio > 4u ? 4u : d->nio;
            for (k = 0; k < o->nio; ++k) o->io[k] = d->io[k];
            o->irq = d->irq; o->dma = d->dma;
        }
    }
}

int khw_report(hw_report_t *out)
{
    extern void ksnd_info(uint32_t *out);
    uint32_t snd[4];
    unsigned i;
    const uint8_t *s = (const uint8_t *)&khw;
    uint8_t *d = (uint8_t *)out;
    for (i = 0; i < sizeof khw; ++i) d[i] = s[i];
    ksnd_info(snd);                      /* live: the transport may come later */
    out->snd_available = snd[0]; out->snd_id = snd[1];
    out->snd_calls = snd[2]; out->snd_errors = snd[3];
    {   /* display adapter, live (a mode switch changes it) */
        extern const char *kvideo_adapter_name(void);
        extern const char *kvideo_monitor_name(void);
        extern int kvideo_pci_active(void);
        extern uint8_t kvideo_mode_bpp(void);
        extern uint16_t kvideo_mode_width(void), kvideo_mode_height(void);
        extern int32_t kvideo_mode_list(uint32_t index, uint16_t *hz);
        uint16_t n = 0;
        put_text(out->video_name, kvideo_adapter_name(), sizeof out->video_name);
        put_text(out->monitor_name, kvideo_monitor_name(), sizeof out->monitor_name);
        out->video_bpp = kvideo_mode_bpp(); out->video_w = kvideo_mode_width(); out->video_h = kvideo_mode_height();
        out->video_pci = (uint8_t)kvideo_pci_active();
        while (n < 255u && kvideo_mode_list(n, 0) >= 0) ++n;
        out->video_modes = n;
    }
    return 0;
}
