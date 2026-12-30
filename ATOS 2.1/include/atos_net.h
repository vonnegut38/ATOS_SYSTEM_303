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
#endif
