/* atos_net.h - network state for applications (ATOS_CALL_NET = 98,
 * 29.12.2026).  NETWORK.APP shows it and writes \SYSTEM\NET.CFG and
 * \SYSTEM\SMB.CFG; ATOS_CALL_NET d1=1 makes NET.SYS / SMB.SYS re-read them. */
#ifndef ATOS_NET_H
#define ATOS_NET_H
#include <stdint.h>
#define ATOS_NET_STATUS_VERSION 1u
typedef struct {
    uint16_t size, version;            /* filled by the kernel */
    uint8_t present;                   /* 1 = NET.SYS runs (NetUSBee Ethernet found) */
    uint8_t dhcp_enabled;              /* 1 = DHCP, 0 = static address */
    uint8_t dhcp_state;                /* 0 off, 1 searching, 2 requesting, 3 bound */
    uint8_t smb_state;                 /* 0 no SMB.SYS, 1 share set, not connected, 2 connected */
    uint8_t mac[6];
    uint16_t reserved;
    uint32_t ip, mask, gw, dns;        /* 10.0.2.15 = 0x0a00020f */
    uint32_t frames_out, frames_in;
    char hostname[16];
    char share[48];                    /* "\\SERVER\SHARE" of drive N: */
    /* sharing (SMBD.SYS) */
    uint8_t server_state;              /* 0 off, 1 sharing, waiting, 2 client(s) connected */
    uint8_t server_clients, reserved2[2];
    uint32_t server_logons, server_failed;
    char served[48];                   /* "\\MEGAST\ATARI = C:\" */
} atos_net_status_t;
/* TCP and DNS for applications (31.12.2026), ATOS_CALL_NET d1:
 *   2 DNS   a0 = host name, a1 = uint32_t *ip -> 1 done, 0 pending (call
 *           again), < 0 failed.  One lookup at a time.
 *   3 OPEN  d2 = port, a1 = ip (value)         -> handle > 0 or < 0
 *   4 STATE d2 = handle -> 0 closed, 1 connecting, 2 open, 3 peer closed, -1 error
 *   5 SEND  d2 = handle, a0 = data, a1 = length -> bytes taken (0 = buffer full)
 *   6 RECV  d2 = handle, a0 = buffer, a1 = size -> bytes (0 = nothing yet)
 *   7 CLOSE d2 = handle
 * Connections of a process that ended are closed by the kernel. */
#define ATOS_NET_DNS 2u
#define ATOS_NET_OPEN 3u
#define ATOS_NET_STATE 4u
#define ATOS_NET_SEND 5u
#define ATOS_NET_RECV 6u
#define ATOS_NET_CLOSE 7u
#endif
