/* USB host driver service (USB.SYS, \SYSTEM\DRV).  Today: NetUSBee (Philips
 * ISP1160 on the ROM port), polled - the ROM port has no interrupt line.
 * The kernel loads USB.SYS only when the BIOS found the controller and asks
 * it a few times a second whether a device came or went; that is what makes
 * an ATOS Sound coprocessor plugged in while the system runs usable at once. */
#ifndef ATOS_KERNEL_USB_SERVICE_H
#define ATOS_KERNEL_USB_SERVICE_H
#include <stdint.h>
#define KERNEL_USB_MAGIC   0x55534248UL   /* "USBH" */
#define KERNEL_USB_VERSION 1u
#define KUSB_EV_NONE        0
#define KUSB_EV_ASND_ARRIVED 1           /* param = device handle */
#define KUSB_EV_ASND_LEFT    2           /* param = device handle */
#define KUSB_EV_OTHER        3           /* some other device came or went */
typedef struct {
    uint32_t magic;
    uint16_t version, size;
    /* root-hub check: one event per call (KUSB_EV_*) */
    int (*poll)(uint32_t *param);
    /* one ASND request -> whole reply over the device's bulk pipes;
       reply length, or <= 0 on a USB error */
    int32_t (*bulk_exchange)(uint32_t handle, const void *req, uint32_t len,
                             void *reply, uint32_t cap);
    /* counters for diagnostics: [0] transfers, [1] NAK retries, [2] errors, [3] devices seen */
    const uint32_t *stats;
    const char *name;
} kernel_usb_service_t;
#endif
