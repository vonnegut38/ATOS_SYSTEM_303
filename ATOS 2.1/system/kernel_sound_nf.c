/* ATOS Sound 1.0 — usluga jadra dla transportu ASND (NF_ATOS_SOUND).
 *
 * Po co: aplikacja nie moze (i nie powinna) wolac NatFeats bezposrednio.
 * Jadro:
 *   - sprawdza WLASCICIELA AUDIO ta sama regula co ton/kolejka/PCM
 *     (kaudio_claim), wiec dwoch chetnych nie moze jednoczesnie sterowac,
 *   - waliduje bufory uzytkownika (user_range / user_write_range),
 *   - dopiero potem wykonuje wymiane w trybie SUPERVISORA.
 *
 * Bez NatFeats usluga zwraca KSND_E_UNAVAILABLE i NIE wykonuje zadnego opcode:
 * obecnosc funkcji sprawdza raz bezpieczna sonda (system/kernel_sound_nf_probe.S),
 * ktora podmienia na czas proby tylko wektor 4 i natychmiast go przywraca.
 */
#include <stdint.h>
#include <stddef.h>
#include "app_abi.h"
#include "kernel_module.h"
#include "kernel_asnd_service.h"
#include "kernel_usb_service.h"
#include "kernel_sound_nf.h"
extern void kconsole_puts(const char *text);

/* Statusy protokolu ASND (include/atos_sound.h w reference-v1).  Kernel nie
 * wciaga tego naglowka, wiec powtarzamy TYLKO te dwie wartosci, ktorych uzywa
 * usluga - z komentarzem, skad sa (audyt r3 pokazal, ze brak definicji wyszedl
 * dopiero przy pelnej przebudowie). */
#define KSND_AS_OK     0
#define KSND_AS_E_BUSY 11 /* 10 to AS_E_STATE! */

extern int ksnd_nf_probe(const char *name, uint32_t *id_out);

#define KSND_MAX_PACKET 4128u /* AS_MAX_PACKET z ASND-v1 */
#define KSND_MIN_REPLY  256u  /* AS_MAX_REPLY */

/* Kody w rodzinie -0x3xx/-0x4xx uzywanej przez pozostale wywolania jadra. */
#define KSND_E_UNAVAILABLE (-0x400) /* nie ma NatFeats / brak NF_ATOS_SOUND */
#define KSND_E_BUFFER      (-0x401) /* zle dlugosci buforow */
#define KSND_E_PROTOCOL    (-0x402) /* odpowiedz sprzeczna z umowa ASND */

static uint32_t ksnd_owner;     /* wlasciciel URZADZENIA PCM (nie PSG!) */
static uint32_t ksnd_user_pid;  /* ostatni pid, ktory uzywal uslugi */
static uint32_t ksnd_session;   /* sesja zaobserwowana w wymianach */
static uint32_t ksnd_last_seq;  /* ostatni seq, ktory przeszedl */
static uint8_t  ksnd_probed;  /* sonda wykonana raz */
static uint32_t ksnd_id;      /* NatFeats ID funkcji (0 = brak) */
/* Transport (ASND.SYS) - only loaded when a device was found at boot or
   reported later (ksnd_device_arrived: USB hot plug). */
static const kernel_asnd_service_t *ksnd_drv;
static uint32_t ksnd_transport;
static const kernel_usb_service_t *ksnd_usb;   /* USB.SYS, only with a NetUSBee */
static uint32_t ksnd_usb_handle;               /* the USB coprocessor, 0 = none */
static uint8_t  ksnd_card;                     /* ATOS030 card found (SPI link possible) */
static uint8_t  ksnd_spi_up;                   /* ESP32 on the card's SPI link is present */
#define KSND_CARD_REG(o) (*(volatile uint8_t *)(uintptr_t)(0xF0000000UL + (o)))
static uint32_t ksnd_calls;   /* udane wymiany */
static uint32_t ksnd_errors;  /* odrzucone odpowiedzi/bledy */

uint32_t ksnd_available(void)
{
    return ksnd_drv != 0;
}
uint32_t ksnd_transport_kind(void)
{
    return ksnd_drv ? ksnd_transport : 0u;
}

/* A sound coprocessor was found (boot probe, or later a hot-plugged USB
   device reported by its bus driver): load ASND.SYS from \SYSTEM\DRV if it
   is not in memory yet and bind it.  1 = the service is usable. */
int ksnd_device_arrived(uint32_t transport, uint32_t param)
{
    static const char name[11] = {'A','S','N','D',' ',' ',' ',' ','S','Y','S'};
    const kernel_asnd_service_t *s;
    s = (const kernel_asnd_service_t *)kernel_find_service(KERNEL_SERVICE_ASND, KERNEL_ASND_VERSION);
    if (!s) {
        if (kernel_load_driver_module(name, 0x0109u, 1) != MODULE_READY &&
            kernel_load_system_module(name, 0x0109u, 1) != MODULE_READY)
            return 0;
        s = (const kernel_asnd_service_t *)kernel_find_service(KERNEL_SERVICE_ASND, KERNEL_ASND_VERSION);
    }
    if (!s || s->magic != KERNEL_ASND_MAGIC || s->size < sizeof(*s) || !s->attach || !s->xfer ||
        !s->attach(transport, param))
        return 0;
    ksnd_drv = s;
    ksnd_transport = transport;
    ksnd_session = 0; ksnd_last_seq = 0;
    return 1;
}
/* The device went away (USB unplug): the service stops answering; the
   driver stays loaded for the next arrival. */
void ksnd_device_left(void)
{
    ksnd_drv = 0;
    ksnd_owner = 0; ksnd_user_pid = 0; ksnd_session = 0;
}

/* The bound transport went away: take the next one still there
   (USB, then the card's SPI link, then Hatari's NatFeats). */
static void ksnd_fallback(void)
{
    if (ksnd_usb_handle && ksnd_device_arrived(KSND_TRANSPORT_USB, ksnd_usb_handle))
        kconsole_puts("ATOS SOUND: BACK TO USB\n");
    else if (ksnd_spi_up && ksnd_device_arrived(KSND_TRANSPORT_SPI, 1u))
        kconsole_puts("ATOS SOUND: BACK TO CARD SPI\n");
    else if (ksnd_id && ksnd_device_arrived(KSND_TRANSPORT_NF, ksnd_id))
        kconsole_puts("ATOS SOUND: BACK TO NATFEATS\n");
}

/* ATOS030 card: the ESP32 on J_ESP reports PRESENT once it is powered and
   its firmware runs; it may come and go while the system runs. */
static void ksnd_spi_check(void)
{
    uint8_t up = (KSND_CARD_REG(0x38u) & 0x08u) ? 1u : 0u;
    if (up == ksnd_spi_up)
        return;
    ksnd_spi_up = up;
    if (up) {
        if (ksnd_device_arrived(KSND_TRANSPORT_SPI, 1u))
            kconsole_puts("ATOS SOUND: ESP32 CONNECTED (CARD SPI) - ASND.SYS READY\n");
        else
            kconsole_puts("ATOS SOUND: ESP32 ON CARD SPI, ASND.SYS MISSING\n");
    } else {
        kconsole_puts("ATOS SOUND: ESP32 DISCONNECTED (CARD SPI)\n");
        if (ksnd_transport == KSND_TRANSPORT_SPI) {
            ksnd_device_left();
            ksnd_fallback();
        }
    }
}

/* USB root hub: one event per call.  The coprocessor on USB wins over the
   emulator's NatFeats one; when it leaves, NatFeats (if any) takes over. */
static void ksnd_usb_event(void)
{
    uint32_t param = 0;
    int ev = ksnd_usb->poll(&param);
    if (ev == KUSB_EV_ASND_ARRIVED) {
        if (ksnd_device_arrived(KSND_TRANSPORT_USB, param)) {
            ksnd_usb_handle = param;
            kconsole_puts("ATOS SOUND: ESP32 CONNECTED (USB) - ASND.SYS READY\n");
        } else
            kconsole_puts("ATOS SOUND: ESP32 ON USB, ASND.SYS MISSING\n");
    } else if (ev == KUSB_EV_MSD_ARRIVED || ev == KUSB_EV_MSD_LEFT) {
        extern void kernel_usb_storage_event(const kernel_usb_service_t *u, int ev, uint32_t handle);
        kernel_usb_storage_event(ksnd_usb, ev, param);
    } else if (ev == KUSB_EV_ASND_LEFT && param == ksnd_usb_handle) {
        ksnd_usb_handle = 0;
        kconsole_puts("ATOS SOUND: ESP32 DISCONNECTED (USB)\n");
        if (ksnd_transport == KSND_TRANSPORT_USB) {
            ksnd_device_left();
            ksnd_fallback();
        }
    }
}

/* Called from the kernel main loop a few times a second: USB hot plug. */
void ksnd_poll(void)
{
    if (ksnd_usb)
        ksnd_usb_event();
    if (ksnd_card)
        ksnd_spi_check();
}

/* Boot: look for a sound coprocessor.  Only a found device loads the driver.
   1. NetUSBee present (BIOS handoff) -> load USB.SYS (it drives the
      controller and watches the ports) and take a device already plugged in.
   2. Hatari: NF_ATOS_SOUND (safe probe, kernel_sound_nf_probe.S).
   Neither -> nothing is loaded.  A coprocessor plugged in later arrives
   through ksnd_poll(). */
void ksnd_boot(void)
{
    extern uint8_t kernel_netusbee_usb_present(void);
    uint32_t id = 0;
    if (ksnd_probed)
        return;
    ksnd_probed = 1;
    if (kernel_netusbee_usb_present()) {
        static const char uname[11] = {'U','S','B',' ',' ',' ',' ',' ','S','Y','S'};
        const kernel_usb_service_t *u;
        if (kernel_load_driver_module(uname, 0x010au, 1) == MODULE_READY ||
            kernel_load_system_module(uname, 0x010au, 1) == MODULE_READY) {
            u = (const kernel_usb_service_t *)kernel_find_service(KERNEL_SERVICE_USB, KERNEL_USB_VERSION);
            if (u && u->magic == KERNEL_USB_MAGIC && u->size >= sizeof(*u) && u->poll && u->bulk_exchange) {
                unsigned k;
                ksnd_usb = u;
                kconsole_puts("USB: NETUSBEE ISP1160 - USB.SYS LOADED\n");
                for (k = 0; k < 4u && !ksnd_usb_handle; ++k)
                    ksnd_usb_event();          /* a device plugged in before power-on */
            }
        } else
            kconsole_puts("USB: NETUSBEE FOUND, USB.SYS FAILED\n");
    }
    if (kernel_netusbee_usb_present()) {   /* 29.12.2026: Ethernet half of the NetUSBee */
        extern void knet_boot(void);
        knet_boot();
        { extern void knetfs_boot(void); knetfs_boot(); }
        { extern void ksmbd_boot(void); ksmbd_boot(); }
    }
    {   /* ATOS030 card: SPI link to an ESP32 on J_ESP */
        extern uint32_t card030_probe_id(void);
        if (card030_probe_id() == 0xA3u) {
            ksnd_card = 1;
            if (!ksnd_usb_handle)
                ksnd_spi_check();
        }
    }
    if (ksnd_nf_probe("NF_ATOS_SOUND", &id) == 1 && id && !ksnd_usb_handle && !ksnd_spi_up) {
        ksnd_id = id;
        if (ksnd_device_arrived(KSND_TRANSPORT_NF, id))
            kconsole_puts("ATOS SOUND: ESP32 (NATFEATS) - ASND.SYS LOADED\n");
        else
            kconsole_puts("ATOS SOUND: DEVICE FOUND, ASND.SYS MISSING\n");
    } else if (id)
        ksnd_id = id;                     /* kept as the fallback for an unplug */
    else if (!ksnd_usb_handle && !ksnd_spi_up)
        kconsole_puts(ksnd_usb || ksnd_card ? "ATOS SOUND: NO DEVICE YET - WATCHING USB/CARD\n"
                                            : "ATOS SOUND: NO DEVICE - DRIVER NOT LOADED\n");
}

static uint32_t ksnd_detect(void)
{
    if (!ksnd_probed)
        ksnd_boot();
    return ksnd_drv ? 1u : 0u;
}

/* Wyjscie/awaria wlasciciela audio: jadro zwalnia wlasciciela (kaudio_release),
 * ale silnik NF musi dodatkowo usunac glosy i zasoby, inaczej zostaje dzwiek po
 * aplikacji (audyt r2, punkt 6).  Wolane tam, gdzie jadro robi kaudio_release. */
/* CRC-32 (ten sam wielomian co ASND: 0xedb88320 odbity, init ~0, final ~c). */
static uint32_t ksnd_crc(const uint8_t *p, uint32_t n)
{
    uint32_t c = ~0u, i, k;
    for (i = 0; i < n; ++i) {
        /* Pole CRC (bajty 28..31) liczy sie jako ZERA - tak samo jak packet_crc
         * w wire.c.  Bez tego suma nigdy sie nie zgadzala i jadro nie
         * zapamietywalo sesji do sprzatanie (audyt r4, punkt 2). */
        uint8_t b = (i >= 28u && i < 32u) ? 0u : p[i];
        c ^= b;
        for (k = 0; k < 8u; ++k)
            c = (c >> 1) ^ ((0u - (c & 1u)) & 0xedb88320u);
    }
    return ~c;
}

static void ksnd_put16(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}
static void ksnd_put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static uint32_t ksnd_get32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* Wyjscie/awaria wlasciciela: jadro zwalnia wlasciciela (kaudio_release), ale
 * silnik NF trzeba dodatkowo wyczyscic, inaczej zostaje dzwiek po aplikacji
 * (audyt r2, punkt 6).  Kernel nie siega do silnika (ten jest w Hatari), wiec
 * wysyla POPRAWNY AS_RESET: z sesja i seq zaobserwowanymi w wymianach.
 * Wczesniejsza wersja uzywala session=0, co dawalo AS_E_SESSION i nic nie czyscilo. */
void ksnd_owner_exit(uint32_t pid)
{
    uint8_t req[32], reply[KSND_MIN_REPLY];
    uint32_t i, n;

    if (!ksnd_user_pid || pid != ksnd_user_pid)
        return;
    ksnd_user_pid = 0;
    if (!ksnd_drv || !ksnd_session)
        return; /* usluga nie byla uzywana albo nie znamy sesji */

    for (i = 0; i < 32u; ++i)
        req[i] = 0;
    req[0] = 'A'; req[1] = 'S'; req[2] = 'N'; req[3] = 'D';
    req[4] = 1;
    ksnd_put16(req + 6, 0);
    ksnd_put16(req + 8, 11u);     /* AS_RESET = 11 (w ASND: HELLO=1 ... RESET=11) */
    ksnd_put16(req + 10, 32u);
    ksnd_put32(req + 12, ksnd_last_seq + 1u);
    ksnd_put32(req + 16, ksnd_session);
    ksnd_put32(req + 20, 0);
    ksnd_put32(req + 24, 0);
    ksnd_put32(req + 28, ksnd_crc(req, 32u));
    n = ksnd_drv->xfer(req, 32u, reply, KSND_MIN_REPLY);
    (void)n;
}

/* Wlasciciel URZADZENIA PCM to OSOBNA domena niz wlasciciel PSG (kaudio_claim).
 * Dzieki temu Arkanoid (PSG/YM2149) i odtwarzacz PCM nie blokuja sie wzajemnie,
 * a sterownik Yamahy i zachowanie Arkanoida pozostaja bez zmian (audyt r3, pkt 3). */
int32_t ksnd_claim(uint32_t pid)
{
    if (!ksnd_owner) {
        ksnd_owner = pid ? pid : 1u;
        return KSND_AS_OK;
    }
    return ksnd_owner == pid ? KSND_AS_OK : KSND_AS_E_BUSY;
}

void ksnd_release(uint32_t pid)
{
    if (ksnd_owner == pid)
        ksnd_owner = 0;
}

uint32_t ksnd_owner_pid_get(void)
{
    return ksnd_owner;
}

int32_t ksnd_exchange(uint32_t pid, const void *req, uint32_t req_len, void *reply,
                      uint32_t reply_cap)
{
    uint32_t n;

    if (!ksnd_detect())
        return KSND_E_UNAVAILABLE;
    if (!req || req_len < 32u || req_len > KSND_MAX_PACKET)
        return KSND_E_BUFFER;
    if (!reply || reply_cap < KSND_MIN_REPLY || reply_cap > KSND_MAX_PACKET)
        return KSND_E_BUFFER;

    ksnd_user_pid = pid; /* PID jawnie z jadra: wczesniej ta zmienna byla zawsze 0 */
    n = ksnd_drv->xfer(req, req_len, reply, reply_cap);
    if (!n || n > reply_cap) {
        ++ksnd_errors;
        return KSND_E_PROTOCOL;
    }
    /* Sesje zapamietujemy z POPRAWNEJ ODPOWIEDZI (magic + CRC), a nie z zadania:
     * bledne zadanie nie moze zatruc stanu sprzatania (audyt r3, punkt 2). */
    if (n >= 32u && reply) {
        const uint8_t *rp = (const uint8_t *)reply;
        if (ksnd_crc(rp, n) == ksnd_get32(rp + 28) && rp[0] == 'A' && rp[1] == 'S' &&
            rp[2] == 'N' && rp[3] == 'D') {
            ksnd_session = ksnd_get32(rp + 16);
            ksnd_last_seq = ksnd_get32(rp + 12);
        }
    }
    ++ksnd_calls;
    return (int32_t)n;
}

/* a0 = uint32[4]: dostepnosc, ID!=0, udane wymiany, bledy. */
void ksnd_info(uint32_t *out)
{
    /* Najpierw WYKRYCIE: bez tego INFO raportowalo "niedostepne" przed
     * pierwsza sonda i NFTEST konczyl sie na tym kroku (audyt r2, punkt 1). */
    (void)ksnd_detect();
    out[0] = ksnd_available();
    out[1] = ksnd_id;
    out[2] = ksnd_calls;
    out[3] = ksnd_errors;
}
