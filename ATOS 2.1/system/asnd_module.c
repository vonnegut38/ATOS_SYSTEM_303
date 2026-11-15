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
    } else if (transport != KSND_TRANSPORT_NF)
        return 0;                       /* SPI (ATOS030 card): not yet */
    asnd_transport = transport;
    asnd_param = param;
    return 1;
}

static uint32_t asnd_xfer(const void *req, uint32_t len, void *reply, uint32_t cap)
{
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
