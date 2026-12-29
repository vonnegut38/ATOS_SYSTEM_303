/* USB.SYS - NetUSBee USB host (Philips ISP1160 on the ROM port), polled.
 *
 * Bus protocol (the ROM port is read-only; the board turns reads into writes,
 * same addresses as FreeMiNT's netusbee driver, here through the 0xFF mirror):
 *   read 0xFFFA0000+(b<<1)  latch low byte b
 *   read 0xFFFA8000         data word from the chip
 *   read 0xFFFB8000+(b<<1)  data port <- latch | b<<8
 *   read 0xFFFBC000+(b<<1)  command port <- latch | b<<8
 *
 * What it does: reset and start the controller, watch the two root-hub ports,
 * enumerate a newly connected full-speed device and recognise the ATOS Sound
 * coprocessor by its interface (class ff, subclass 53, protocol 01, bulk OUT +
 * bulk IN), and run whole ASND request/reply exchanges over those pipes.
 * 29.12.2026: a pendrive (mass storage 08/06/50, Bulk-Only Transport) is
 * recognised too; SCSI READ(10)/WRITE(10) of 512-byte sectors are offered to
 * the kernel as a block device (msd_read/msd_write).
 * One device per port (no hubs), control + bulk only, one PTD at a time. */
#include "kernel_module.h"
#include "kernel_usb_service.h"

int usb_module_main(const kernel_module_api_t *api);

#define NU_LSB(b)  (*(volatile uint16_t *)(0xfffa0000UL + ((uint32_t)(b) << 1)))
#define NU_DATA    (*(volatile uint16_t *)0xfffa8000UL)
#define NU_MSBD(b) (*(volatile uint16_t *)(0xfffb8000UL + ((uint32_t)(b) << 1)))
#define NU_MSBC(b) (*(volatile uint16_t *)(0xfffbc000UL + ((uint32_t)(b) << 1)))

#define HCCONTROL 0x01
#define HCCMDSTAT 0x02
#define HCINTSTAT 0x03
#define HCINTENB  0x04
#define HCFMINTVL 0x0d
#define HCFMNUM   0x0f
#define HCRHDESCA 0x12
#define HCRHDESCB 0x13
#define HCRHSTATUS 0x14
#define HCRHPORT1 0x15
#define HCHWCFG   0x20
#define HCXFERCTR 0x22
#define HCuPINT   0x24
#define HCuPINTENB 0x25
#define HCCHIPID  0x27
#define HCSWRES   0x29
#define HCITLBUFLEN 0x2a
#define HCATLBUFLEN 0x2b
#define HCBUFSTAT 0x2c
#define HCATLPORT 0x41
#define WR 0x80

#define PS_CCS  0x00000001UL
#define PS_PES  0x00000002UL
#define PS_PRS  0x00000010UL
#define PS_LSDA 0x00000200UL
#define PS_CSC  0x00010000UL
#define PS_PESC 0x00020000UL
#define PS_PRSC 0x00100000UL

#define DIR_SETUP 0u
#define DIR_OUT   1u
#define DIR_IN    2u
#define CC_OK       0u
#define CC_UNDERRUN 9u
#define CC_NOTACC   15u

static volatile uint16_t sink;
static kernel_usb_service_t usb_service;
static uint32_t stats[4];

typedef struct {
    uint8_t present;        /* something is connected */
    uint8_t asnd;           /* it is an ATOS Sound coprocessor */
    uint8_t msd;            /* it is a pendrive (Bulk-Only mass storage) */
    uint32_t blocks;        /* pendrive: 512-byte sectors */
    uint32_t tag;
    char model[24];
    uint8_t addr;           /* USB address (port 1 -> 1, port 2 -> 2) */
    uint8_t mps0, ep_out, ep_in;
    uint16_t mps_out, mps_in;
    unsigned tog_out, tog_in;
} usb_port_t;
static usb_port_t ports[2];

/* --- register access ------------------------------------------------------ */
static void w_addr(unsigned r) { sink = NU_LSB(r & 0xffu); sink = NU_MSBC(0); }
static void w_data(unsigned v) { sink = NU_LSB(v & 0xffu); sink = NU_MSBD((v >> 8) & 0xffu); }
static unsigned r_data(void) { return NU_DATA; }
static void wr16(unsigned r, unsigned v) { w_addr(r | WR); w_data(v); }
static unsigned rd16(unsigned r) { w_addr(r); return r_data(); }
static void wr32(unsigned r, uint32_t v) { w_addr(r | WR); w_data(v & 0xffffu); w_data(v >> 16); }
static uint32_t rd32(unsigned r) { uint32_t lo; w_addr(r); lo = r_data(); return lo | (uint32_t)r_data() << 16; }

/* The chip's 1 ms frame counter is the clock: no CPU-speed loops. */
static unsigned frame(void) { return (unsigned)(rd32(HCFMNUM) & 0xffffu); }
static void delay_ms(unsigned ms)
{
    unsigned start = frame();
    uint32_t guard = 400000UL;
    while (((frame() - start) & 0xffffu) < ms && --guard) {}
}

/* --- one transfer descriptor ------------------------------------------------ */
/* Returns the condition code; *count = bytes moved; *toggle updated. */
static unsigned td(unsigned fa, unsigned ep, unsigned dir, unsigned mps, unsigned *toggle,
                   uint8_t *buf, unsigned len, unsigned *count, unsigned *active)
{
    unsigned i, n, w0, w1, w2, w3, wait;
    if (rd16(HCBUFSTAT) & 0x04u) {       /* a stale buffer: read it out first */
        n = rd16(HCXFERCTR);
        w_addr(HCATLPORT);
        for (i = 0; i < n; i += 2) (void)r_data();
    }
    wr16(HCuPINT, 0x07u);
    n = 8u + (dir == DIR_IN ? 0u : ((len + 3u) & ~3u));
    wr16(HCXFERCTR, n);
    w_addr(HCATLPORT | WR);
    w_data(0xf000u | 0x0800u | (*toggle & 1u) << 10);         /* CC=not accessed, active */
    w_data((mps & 0x3ffu) | 0x0800u | (ep & 15u) << 12);        /* last PTD */
    w_data((len & 0x3ffu) | dir << 10);
    w_data(fa & 0x7fu);
    for (i = 0; i + 8u < n; i += 2) {
        unsigned b0 = i < len ? buf[i] : 0u, b1 = i + 1u < len ? buf[i + 1u] : 0u;
        w_data(b0 | b1 << 8);
    }
    /* done at the next frame on the real chip */
    for (wait = 0; !(rd16(HCBUFSTAT) & 0x20u); ++wait)
        if (wait > 20000u) { ++stats[2]; break; }
    n = 8u + (dir == DIR_IN ? ((len + 3u) & ~3u) : 0u);
    wr16(HCXFERCTR, n);
    w_addr(HCATLPORT);
    w0 = r_data(); w1 = r_data(); w2 = r_data(); w3 = r_data();
    (void)w1; (void)w2; (void)w3;
    for (i = 0; i + 8u < n; i += 2) {
        unsigned v = r_data();
        if (i < len) buf[i] = (uint8_t)v;
        if (i + 1u < len) buf[i + 1u] = (uint8_t)(v >> 8);
    }
    ++stats[0];
    *count = w0 & 0x3ffu;
    *toggle = (w0 >> 10) & 1u;
    *active = (w0 >> 11) & 1u;
    return w0 >> 12;
}

/* A transfer that tolerates NAKs for up to 'ms' milliseconds. */
static int xfer(unsigned fa, unsigned ep, unsigned dir, unsigned mps, unsigned *toggle,
                uint8_t *buf, unsigned len, unsigned ms)
{
    unsigned start = frame(), count, active, cc;
    for (;;) {
        cc = td(fa, ep, dir, mps, toggle, buf, len, &count, &active);
        if (cc == CC_OK || cc == CC_UNDERRUN) return (int)count;
        if (cc != CC_NOTACC && !active) { ++stats[2]; return -(int)cc; }
        ++stats[1];
        if (((frame() - start) & 0xffffu) >= ms) { ++stats[2]; return -100; }
    }
}

/* --- control transfers ------------------------------------------------------ */
static int control(unsigned fa, unsigned mps0, unsigned rt, unsigned rq, unsigned val,
                   unsigned idx, uint8_t *data, unsigned len)
{
    uint8_t setup[8];
    unsigned tog = 0, got = 0;
    int r;
    setup[0] = (uint8_t)rt; setup[1] = (uint8_t)rq;
    setup[2] = (uint8_t)val; setup[3] = (uint8_t)(val >> 8);
    setup[4] = (uint8_t)idx; setup[5] = (uint8_t)(idx >> 8);
    setup[6] = (uint8_t)len; setup[7] = (uint8_t)(len >> 8);
    if (xfer(fa, 0, DIR_SETUP, mps0, &tog, setup, 8, 50) != 8) return -1;
    tog = 1;
    if (len && (rt & 0x80u)) {
        while (got < len) {
            unsigned ask = len - got;
            if (ask > mps0) ask = mps0;
            r = xfer(fa, 0, DIR_IN, mps0, &tog, data + got, ask, 100);
            if (r < 0) return -2;
            got += (unsigned)r;
            if ((unsigned)r < ask) break;              /* short packet ends the stage */
        }
        tog = 1;
        if (xfer(fa, 0, DIR_OUT, mps0, &tog, data, 0, 100) < 0) return -3;
        return (int)got;
    }
    if (len) {
        if (xfer(fa, 0, DIR_OUT, mps0, &tog, data, len, 100) != (int)len) return -2;
        got = len;
    }
    tog = 1;
    if (xfer(fa, 0, DIR_IN, mps0, &tog, data, 0, 100) < 0) return -3;
    return (int)got;
}

/* --- enumeration ---------------------------------------------------------------- */
static int enumerate(unsigned p)
{
    usb_port_t *d = &ports[p];
    uint8_t desc[255];
    unsigned total, off, cfg, i;
    int r;
    uint32_t st;

    d->asnd = 0; d->msd = 0; d->addr = 0; d->mps0 = 8; d->blocks = 0;
    delay_ms(100);                                       /* connect debounce */
    wr32(HCRHPORT1 + p, PS_PRS);                         /* port reset */
    for (i = 0; i < 200u && (rd32(HCRHPORT1 + p) & PS_PRS); ++i) delay_ms(1);
    wr32(HCRHPORT1 + p, PS_PRSC);
    delay_ms(10);
    st = rd32(HCRHPORT1 + p);
    if (!(st & PS_CCS)) return 0;
    if (!(st & PS_PES)) wr32(HCRHPORT1 + p, PS_PES);
    if (st & PS_LSDA) return 0;                          /* low speed: not ours */

    r = control(0, 8, 0x80, 6, 0x0100, 0, desc, 8);       /* device descriptor, 8 bytes */
    if (r < 8) return 0;
    d->mps0 = desc[7] >= 8 ? desc[7] : 8;
    if (control(0, d->mps0, 0x00, 5, p + 1u, 0, desc, 0) < 0) return 0;   /* SET_ADDRESS */
    delay_ms(2);
    d->addr = (uint8_t)(p + 1u);
    r = control(d->addr, d->mps0, 0x80, 6, 0x0200, 0, desc, 9);
    if (r < 9) return 0;
    total = desc[2] | desc[3] << 8;
    if (total > sizeof desc) total = sizeof desc;
    r = control(d->addr, d->mps0, 0x80, 6, 0x0200, 0, desc, total);
    if (r < 9) return 0;
    total = (unsigned)r;
    cfg = desc[5];
    /* find interface ff/53/01 with one bulk OUT and one bulk IN */
    for (off = 0; off + 2u <= total && desc[off]; off += desc[off]) {
        if (desc[off + 1] == 4 && off + 9u <= total) {
            unsigned is_asnd = desc[off + 5] == 0xff && desc[off + 6] == 0x53 && desc[off + 7] == 0x01;
            unsigned is_msd = desc[off + 5] == 0x08 && desc[off + 6] == 0x06 && desc[off + 7] == 0x50;
            unsigned match = (is_asnd || is_msd) && !d->asnd && !d->msd;
            unsigned e = off + desc[off];
            d->ep_out = d->ep_in = 0;
            while (match && e + 7u <= total && desc[e] && desc[e + 1] != 4) {
                if (desc[e + 1] == 5 && (desc[e + 3] & 3u) == 2u) {
                    unsigned mps = desc[e + 4] | desc[e + 5] << 8;
                    if (desc[e + 2] & 0x80u) { d->ep_in = desc[e + 2] & 15u; d->mps_in = (uint16_t)mps; }
                    else { d->ep_out = desc[e + 2] & 15u; d->mps_out = (uint16_t)mps; }
                }
                e += desc[e];
            }
            if (match && d->ep_out && d->ep_in) { if (is_asnd) d->asnd = 1; else d->msd = 1; }
        }
    }
    if (control(d->addr, d->mps0, 0x00, 9, cfg, 0, desc, 0) < 0) { d->asnd = 0; d->msd = 0; return 0; }
    d->tog_out = d->tog_in = 0;
    return d->asnd ? 1 : d->msd ? 2 : 0;
}

/* --- pendrive: Bulk-Only Transport + SCSI ------------------------------------- */
static void put32le(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static void clear_halt(usb_port_t *d, unsigned ep_addr)
{
    (void)control(d->addr, d->mps0, 0x02, 1, 0, ep_addr, 0, 0);   /* CLEAR_FEATURE(ENDPOINT_HALT) */
    if (ep_addr & 0x80u) d->tog_in = 0; else d->tog_out = 0;
}
static void bot_reset(usb_port_t *d)
{
    (void)control(d->addr, d->mps0, 0x21, 0xff, 0, 0, 0, 0);     /* Bulk-Only Mass Storage Reset */
    clear_halt(d, 0x80u | d->ep_in);
    clear_halt(d, d->ep_out);
}
/* One SCSI command: CBW, optional data stage, CSW.  Returns the CSW status
   (0 good, 1 failed) or < 0 for a transport error (then the device is reset). */
static int bot(usb_port_t *d, const uint8_t *cb, unsigned cblen, int in, uint8_t *data, uint32_t len)
{
    uint8_t cbw[31], csw[13];
    uint32_t done = 0;
    unsigned i;
    int r, tries;
    for (i = 0; i < 31u; ++i) cbw[i] = 0;
    cbw[0] = 'U'; cbw[1] = 'S'; cbw[2] = 'B'; cbw[3] = 'C';
    put32le(cbw + 4, ++d->tag);
    put32le(cbw + 8, len);
    cbw[12] = in ? 0x80u : 0x00u;
    cbw[14] = (uint8_t)cblen;
    for (i = 0; i < cblen && i < 16u; ++i) cbw[15 + i] = cb[i];
    if (xfer(d->addr, d->ep_out, DIR_OUT, d->mps_out, &d->tog_out, cbw, 31, 1000) != 31) { bot_reset(d); return -1; }
    while (done < len) {
        unsigned chunk = len - done > 512u ? 512u : (unsigned)(len - done);
        if (in) {
            r = xfer(d->addr, d->ep_in, DIR_IN, d->mps_in, &d->tog_in, data + done, chunk, 3000);
            if (r == -4) { clear_halt(d, 0x80u | d->ep_in); break; }          /* STALL: go to CSW */
            if (r < 0) { bot_reset(d); return -2; }
            done += (uint32_t)r;
            if ((unsigned)r < chunk) break;                                      /* short packet */
        } else {
            r = xfer(d->addr, d->ep_out, DIR_OUT, d->mps_out, &d->tog_out, data + done, chunk, 3000);
            if (r == -4) { clear_halt(d, d->ep_out); break; }
            if (r != (int)chunk) { bot_reset(d); return -2; }
            done += chunk;
        }
    }
    for (tries = 0; tries < 2; ++tries) {
        r = xfer(d->addr, d->ep_in, DIR_IN, d->mps_in, &d->tog_in, csw, 13, 3000);
        if (r == 13) break;
        if (r == -4) { clear_halt(d, 0x80u | d->ep_in); continue; }
        bot_reset(d); return -3;
    }
    if (r != 13 || csw[0] != 'U' || csw[1] != 'S' || csw[2] != 'B' || csw[3] != 'S') { bot_reset(d); return -4; }
    if (csw[12] > 1u) { bot_reset(d); return -5; }
    return csw[12];
}
static int msd_start(usb_port_t *d)
{
    uint8_t cb[12], buf[36];
    unsigned i, k;
    for (i = 0; i < 12u; ++i) cb[i] = 0;
    cb[0] = 0x12; cb[4] = 36;                                           /* INQUIRY */
    if (bot(d, cb, 6, 1, buf, 36) != 0) return 0;
    for (i = 0, k = 8; k < 32u && i + 1u < sizeof d->model; ++k) {
        char c = (char)buf[k];
        if (c < ' ' || c > '~') c = ' ';
        if (c == ' ' && i && d->model[i - 1] == ' ') continue;
        d->model[i++] = c;
    }
    while (i && d->model[i - 1] == ' ') --i;
    d->model[i] = 0;
    /* a stick answers TEST UNIT READY only after its media is up: up to ~3 s */
    for (k = 0; k < 30u; ++k) {
        for (i = 0; i < 12u; ++i) cb[i] = 0;
        if (bot(d, cb, 6, 0, 0, 0) == 0) break;                          /* TEST UNIT READY */
        for (i = 0; i < 12u; ++i) cb[i] = 0;
        cb[0] = 0x03; cb[4] = 18;                                       /* REQUEST SENSE */
        (void)bot(d, cb, 6, 1, buf, 18);
        delay_ms(100);
    }
    for (i = 0; i < 12u; ++i) cb[i] = 0;
    cb[0] = 0x25;                                                       /* READ CAPACITY(10) */
    if (bot(d, cb, 10, 1, buf, 8) != 0) return 0;
    if (buf[4] || buf[5] || buf[6] != 2 || buf[7]) return 0;            /* only 512-byte sectors */
    d->blocks = ((uint32_t)buf[0] << 24 | (uint32_t)buf[1] << 16 | (uint32_t)buf[2] << 8 | buf[3]) + 1u;
    return d->blocks != 0u;
}
static usb_port_t *msd_port(uint32_t handle)
{
    usb_port_t *d;
    if (handle < 1u || handle > 2u) return 0;
    d = &ports[handle - 1u];
    return d->present && d->msd && d->blocks ? d : 0;
}
static int msd_rw(uint32_t handle, uint32_t lba, uint16_t count, uint8_t *buf, int write)
{
    usb_port_t *d = msd_port(handle);
    uint8_t cb[10];
    unsigned i, tries;
    if (!d || !count || lba >= d->blocks || count > d->blocks - lba) return 0;
    for (tries = 0; tries < 3u; ++tries) {
        int r;
        for (i = 0; i < 10u; ++i) cb[i] = 0;
        cb[0] = write ? 0x2au : 0x28u;
        cb[2] = (uint8_t)(lba >> 24); cb[3] = (uint8_t)(lba >> 16); cb[4] = (uint8_t)(lba >> 8); cb[5] = (uint8_t)lba;
        cb[7] = (uint8_t)(count >> 8); cb[8] = (uint8_t)count;
        r = bot(d, cb, 10, !write, buf, (uint32_t)count << 9);
        if (r == 0) return 1;
        if (r == 1) {                                                   /* CHECK CONDITION: read sense, retry */
            uint8_t sense[18];
            for (i = 0; i < 10u; ++i) cb[i] = 0;
            cb[0] = 0x03; cb[4] = 18;
            (void)bot(d, cb, 6, 1, sense, 18);
        }
    }
    ++stats[2];
    return 0;
}
static int usb_msd_read(uint32_t handle, uint32_t lba, uint16_t count, void *buf)
{ return msd_rw(handle, lba, count, (uint8_t *)buf, 0); }
static int usb_msd_write(uint32_t handle, uint32_t lba, uint16_t count, const void *buf)
{ return msd_rw(handle, lba, count, (uint8_t *)(uintptr_t)buf, 1); }
static uint32_t usb_msd_blocks(uint32_t handle)
{ usb_port_t *d = msd_port(handle); return d ? d->blocks : 0u; }
static const char *usb_msd_name(uint32_t handle)
{ usb_port_t *d = msd_port(handle); return d ? d->model : ""; }

/* --- service ------------------------------------------------------------------ */
static int usb_poll(uint32_t *param)
{
    unsigned p;
    for (p = 0; p < 2u; ++p) {
        uint32_t st = rd32(HCRHPORT1 + p);
        int now = (st & PS_CCS) != 0;
        if (st & (PS_CSC | PS_PESC))
            wr32(HCRHPORT1 + p, st & (PS_CSC | PS_PESC));
        /* unplugged and plugged again between two polls: report the old one gone */
        if ((st & PS_CSC) && now && ports[p].present)
            now = 0;
        if (now && !ports[p].present) {
            ports[p].present = 1;
            ++stats[3];
            {
                int kind = enumerate(p);
                *param = p + 1u;
                if (kind == 1) return KUSB_EV_ASND_ARRIVED;
                if (kind == 2) {
                    ports[p].tag = 0;
                    if (msd_start(&ports[p])) return KUSB_EV_MSD_ARRIVED;
                    ports[p].msd = 0;
                }
            }
            return KUSB_EV_OTHER;
        }
        if (!now && ports[p].present) {
            int was = ports[p].asnd, was_msd = ports[p].msd && ports[p].blocks;
            ports[p].present = 0; ports[p].asnd = 0; ports[p].msd = 0; ports[p].blocks = 0;
            *param = p + 1u;
            return was ? KUSB_EV_ASND_LEFT : was_msd ? KUSB_EV_MSD_LEFT : KUSB_EV_OTHER;
        }
    }
    return KUSB_EV_NONE;
}

static int32_t usb_bulk_exchange(uint32_t handle, const void *req, uint32_t len, void *reply, uint32_t cap)
{
    usb_port_t *d;
    const uint8_t *q = (const uint8_t *)req;
    uint8_t *a = (uint8_t *)reply;
    uint32_t done = 0, want = 32;
    if (handle < 1u || handle > 2u) return -1;
    d = &ports[handle - 1u];
    if (!d->present || !d->asnd || cap < 32u) return -1;
    while (done < len) {
        unsigned chunk = len - done > 512u ? 512u : (unsigned)(len - done);
        if (xfer(d->addr, d->ep_out, DIR_OUT, d->mps_out, &d->tog_out, (uint8_t *)q + done, chunk, 500) != (int)chunk)
            return -2;
        done += chunk;
    }
    done = 0;
    while (done < want) {
        unsigned ask = cap - done > 512u ? 512u : (unsigned)(cap - done);
        int r;
        {   /* whole packets only; no division: libgcc is not position independent */
            unsigned k = 0;
            while (k + d->mps_in <= ask) k += d->mps_in;
            ask = k;
        }
        if (!ask) return -3;
        r = xfer(d->addr, d->ep_in, DIR_IN, d->mps_in, &d->tog_in, a + done, ask, 1000);
        if (r < 0) return -4;
        done += (uint32_t)r;
        if (want == 32u && done >= 32u) {
            uint32_t plen = a[20] | a[21] << 8 | (uint32_t)a[22] << 16 | (uint32_t)a[23] << 24;
            if (a[0] != 'A' || a[1] != 'S' || a[2] != 'N' || a[3] != 'D' || plen > cap - 32u) return -5;
            want = 32u + plen;
        }
    }
    return (int32_t)want;
}

static int controller_start(void)
{
    unsigned p;
    if ((rd16(HCCHIPID) & 0xff00u) != 0x6100u) return 0;
    wr16(HCSWRES, 0xf6);
    delay_ms(2);
    wr32(HCCMDSTAT, 1);
    delay_ms(2);
    wr16(HCuPINT, 0xff);
    wr16(HCuPINTENB, 0);
    wr16(HCITLBUFLEN, 0);
    wr16(HCATLBUFLEN, 4096);
    wr16(HCHWCFG, (1u << 3) | (1u << 2) | (1u << 12) | (1u << 10));   /* 16 bit, INT high, 15k, analog OC */
    wr32(HCRHDESCA, (25UL << 24) | (1UL << 9) | (1UL << 12));        /* always powered, no OC reporting */
    wr32(HCRHDESCB, 0xffff0000UL);
    wr32(HCRHSTATUS, 0);
    wr32(HCFMINTVL, 0x27782edfUL);
    wr32(HCCONTROL, 2UL << 6);                                         /* operational */
    for (p = 0; p < 2u; ++p) { wr32(HCRHPORT1 + p, PS_CCS); ports[p].present = 0; ports[p].asnd = 0; }
    wr32(HCINTENB, 0x80000040UL);
    return 1;
}

int usb_module_main(const kernel_module_api_t *api)
{
    if (!api || api->magic != KERNEL_MODULE_API_MAGIC || !api->register_service)
        return 0;
    if (!controller_start())
        return 0;
    usb_service.magic = KERNEL_USB_MAGIC;
    usb_service.version = KERNEL_USB_VERSION;
    usb_service.size = (uint16_t)sizeof(usb_service);
    usb_service.poll = usb_poll;
    usb_service.bulk_exchange = usb_bulk_exchange;
    usb_service.stats = stats;
    usb_service.name = "NETUSBEE ISP1160";
    usb_service.msd_read = usb_msd_read;
    usb_service.msd_write = usb_msd_write;
    usb_service.msd_blocks = usb_msd_blocks;
    usb_service.msd_name = usb_msd_name;
    return api->register_service(KERNEL_SERVICE_USB, KERNEL_USB_VERSION, &usb_service);
}
