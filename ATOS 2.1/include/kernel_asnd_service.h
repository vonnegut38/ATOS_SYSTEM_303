/* ATOS Sound driver (ASND.SYS, \SYSTEM\DRV): the transport to the sound
 * coprocessor (ESP32).  The kernel keeps the policy - device owner, buffer
 * checks, session clean-up (kernel_sound_nf.c) - and loads the driver only
 * when a device was found, so a machine without one spends no memory on it.
 * Transports: 1 = Hatari NatFeats (NF_ATOS_SOUND, param = NF id); planned:
 * 2 = NetUSBee USB bulk, 3 = ATOS030 card SPI. */
#ifndef ATOS_KERNEL_ASND_SERVICE_H
#define ATOS_KERNEL_ASND_SERVICE_H
#include <stdint.h>
#define KERNEL_ASND_MAGIC   0x41534e44UL   /* "ASND" */
#define KERNEL_ASND_VERSION 1u
#define KSND_TRANSPORT_NF   1u
#define KSND_TRANSPORT_USB  2u
#define KSND_TRANSPORT_SPI  3u
typedef struct {
    uint32_t magic;
    uint16_t version, size;
    /* bind the driver to a found device; 0 = cannot drive this transport */
    int (*attach)(uint32_t transport, uint32_t param);
    /* one request/reply exchange: reply length, 0 = transport error */
    uint32_t (*xfer)(const void *req, uint32_t len, void *reply, uint32_t cap);
    const char *name;                       /* e.g. "NATFEATS" */
} kernel_asnd_service_t;
#endif
