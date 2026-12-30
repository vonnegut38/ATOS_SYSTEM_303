/* Network service (NET.SYS, \SYSTEM\DRV), 29.12.2026.  Today: the RTL8019AS
 * (NE2000) Ethernet half of the NetUSBee on the ROM port, polled - the ROM port
 * has no interrupt line.  IPv4 with ARP, ICMP echo, UDP, DHCP client, DNS
 * resolver and a small TCP (client connections).  The kernel calls poll() on
 * every pass of its main loop; everything else is non-blocking.
 * Configuration: \SYSTEM\NET.CFG, lines KEY=VALUE (NETWORK.APP writes it):
 *   DHCP=1 | 0    IP=  MASK=  GW=  DNS=  (dotted; DNS= with DHCP=1 overrides
 *   the server's)   HOSTNAME=ATARI.  No file = DHCP. */
#ifndef ATOS_KERNEL_NET_SERVICE_H
#define ATOS_KERNEL_NET_SERVICE_H
#include <stdint.h>
#define KERNEL_NET_MAGIC   0x4e455431UL   /* "NET1" */
#define KERNEL_NET_VERSION 1u
/* TCP connection states reported by tcp_state() */
#define KNET_TCP_CLOSED      0
#define KNET_TCP_CONNECTING  1
#define KNET_TCP_OPEN        2
#define KNET_TCP_PEER_CLOSED 3            /* peer sent FIN; buffered data still readable */
#define KNET_TCP_ERROR      (-1)          /* reset, timeout or no route */
typedef struct {
    uint8_t mac[6], link, dhcp;           /* dhcp: 0 off, 1 searching, 2 requesting, 3 bound */
    uint32_t ip, mask, gw, dns;           /* host order (= network order on m68k) */
} kernel_net_status_t;
typedef struct {
    uint32_t magic;
    uint16_t version, size;
    void (*poll)(void);
    int (*status)(kernel_net_status_t *s);
    int (*tcp_open)(uint32_t ip, uint16_t port);                 /* handle > 0, or < 0 */
    int (*tcp_state)(int handle);
    int32_t (*tcp_send)(int handle, const void *data, uint32_t len);   /* bytes taken */
    int32_t (*tcp_recv)(int handle, void *data, uint32_t cap);         /* bytes, 0 = none yet */
    void (*tcp_close)(int handle);                               /* graceful; frees later */
    int (*dns_lookup)(const char *name, uint32_t *ip);           /* 1 done, 0 pending, < 0 failed */
    int (*ping)(uint32_t ip, uint32_t *rtt_ticks);               /* 1 reply, 0 pending (call again) */
    const uint32_t *stats;   /* [0] frames out [1] frames in [2] dropped [3] tcp retransmits [4] rx overruns */
    const char *name;
    uint32_t ticks_per_second;
    /* since 29.12.2026 (size >= offsetof end): \SYSTEM\NET.CFG */
    int (*reload)(void);                 /* re-read NET.CFG and apply (DHCP restart or static) */
    const char *hostname;                /* HOSTNAME= (sent to the DHCP server) */
    uint8_t dhcp_enabled;                /* DHCP=1 (default) / 0 = static address */
    /* since 30.12.2026: incoming connections (SMBD.SYS) */
    int (*tcp_listen)(uint16_t port);    /* listening handle (>= 100) or < 0; tcp_close() stops it */
    int (*tcp_accept)(int listener);     /* an established connection (handle > 0) or 0 */
} kernel_net_service_t;
#endif
