/* ASND.SYS - ATOS Sound transport driver (see include/kernel_asnd_service.h).
 * Loaded by the kernel only when a sound coprocessor was detected. */
#include "kernel_module.h"
#include "kernel_asnd_service.h"
#include "kernel_usb_service.h"

static kernel_asnd_service_t asnd_service;
static uint32_t asnd_transport, asnd_param;
static const kernel_module_api_t *asnd_api;
static const kernel_usb_service_t *asnd_usb;

int asnd_module_main(const kernel_module_api_t *api);

/* Hatari NatFeats: NF_CALL(id|1, req, len, reply, cap) -> reply length in d0.
   Stack layout as verified in the 2026-10-13 audit: the opcode skips the
   return-address slot, NatFeat_Call skips id|subid, arguments from sp+8. */
static uint32_t nf_call(uint32_t id_sub, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3)
{
    register uint32_t d0 __asm__("d0");
    __asm__ __volatile__("move.l %1,-(%%sp)\n\tmove.l %2,-(%%sp)\n\tmove.l %3,-(%%sp)\n\t"
                         "move.l %4,-(%%sp)\n\tmove.l %5,-(%%sp)\n\tclr.l -(%%sp)\n\t"
                         ".word 0x7301\n\tlea 24(%%sp),%%sp"
                         : "=d"(d0)
                         : "r"(a3), "r"(a2), "r"(a1), "r"(a0), "r"(id_sub)
                         : "memory", "cc");
    return d0;
}

/* ATOS030 card SPI link (J_ESP).  One packet with /CS active, then the
   ESP32 raises READY and the reply is clocked in with dummy bytes. */
#define SPI_REG(o) (*(volatile uint8_t *)(0xF0000000UL + (o)))
#define SPI_DATA 0x34u
#define SPI_CTL  0x38u
static int spi_idle(void)
{
    uint32_t g = 100000UL;
    while ((SPI_REG(SPI_CTL) & 0x02u) && --g) {}
    return g != 0;
}
static uint8_t spi_byte(uint8_t b)
{
    SPI_REG(SPI_DATA) = b;
    (void)spi_idle();
    return SPI_REG(SPI_DATA);
}
static uint32_t spi_xfer(const uint8_t *q, uint32_t len, uint8_t *a, uint32_t cap)
{
    uint32_t i, want = 32, g;
    if (cap < 32u || !(SPI_REG(SPI_CTL) & 0x08u))
        return 0;
    SPI_REG(SPI_CTL) = 1;
    for (i = 0; i < len; ++i)
        (void)spi_byte(q[i]);
    for (; i & 3u; ++i)
        (void)spi_byte(0);              /* pad to whole words for the ESP32's SPI DMA */
    SPI_REG(SPI_CTL) = 0;
    for (g = 2000000UL; !(SPI_REG(SPI_CTL) & 0x04u); )
        if (!--g || !(SPI_REG(SPI_CTL) & 0x08u))
            return 0;                   /* no reply, or the ESP32 went away */
    SPI_REG(SPI_CTL) = 1;
    for (i = 0; i < want; ++i) {
        a[i] = spi_byte(0xff);
        if (i == 31u) {
            uint32_t plen = a[20] | a[21] << 8 | (uint32_t)a[22] << 16 | (uint32_t)a[23] << 24;
            if (a[0] != 'A' || a[1] != 'S' || a[2] != 'N' || a[3] != 'D' || plen > cap - 32u) {
                SPI_REG(SPI_CTL) = 0;
                return 0;
            }
            want = 32u + plen;
        }
    }
    SPI_REG(SPI_CTL) = 0;
    return want;
}

static int asnd_attach(uint32_t transport, uint32_t param)
{
    if (!param)
        return 0;
    if (transport == KSND_TRANSPORT_USB) {
        /* the bus driver (USB.SYS) is loaded by the kernel before it reports
           a device, so its service is there now */
        const kernel_usb_service_t *u = asnd_api && asnd_api->find_service
            ? (const kernel_usb_service_t *)asnd_api->find_service(KERNEL_SERVICE_USB, KERNEL_USB_VERSION) : 0;
        if (!u || u->magic != KERNEL_USB_MAGIC || !u->bulk_exchange)
            return 0;
        asnd_usb = u;
    } else if (transport != KSND_TRANSPORT_NF && transport != KSND_TRANSPORT_SPI)
        return 0;
    asnd_transport = transport;
    asnd_param = param;
    return 1;
}

static uint32_t asnd_xfer(const void *req, uint32_t len, void *reply, uint32_t cap)
{
    if (asnd_transport == KSND_TRANSPORT_SPI)
        return spi_xfer((const uint8_t *)req, len, (uint8_t *)reply, cap);
    if (asnd_transport == KSND_TRANSPORT_USB) {
        int32_t n = asnd_usb->bulk_exchange(asnd_param, req, len, reply, cap);
        return n > 0 ? (uint32_t)n : 0u;
    }
    if (asnd_transport != KSND_TRANSPORT_NF)
        return 0;
    return nf_call(asnd_param | 1u, (uint32_t)(uintptr_t)req, len, (uint32_t)(uintptr_t)reply, cap);
}

int asnd_module_main(const kernel_module_api_t *api)
{
    if (!api || api->magic != KERNEL_MODULE_API_MAGIC || !api->register_service)
        return 0;
    asnd_api = api;
    /* PC-relative code: the table gets runtime addresses at entry time */
    asnd_service.magic = KERNEL_ASND_MAGIC;
    asnd_service.version = KERNEL_ASND_VERSION;
    asnd_service.size = (uint16_t)sizeof(asnd_service);
    asnd_service.attach = asnd_attach;
    asnd_service.xfer = asnd_xfer;
    asnd_service.name = "ASND";
    return api->register_service(KERNEL_SERVICE_ASND, KERNEL_ASND_VERSION, &asnd_service);
}
