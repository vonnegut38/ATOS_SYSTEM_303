/*
 * Hatari (ATOS build) - emulated ISA Plug and Play cards behind the VOFA
 * ISA window (I/O at 0x00D00000).
 *
 * Implements the ISA PnP 1.0a card side well enough for a BIOS to find,
 * read and configure cards:
 *   - initiation key (32-byte LFSR) on the ADDRESS port 0x279,
 *   - WAIT_FOR_KEY / SLEEP / ISOLATION / CONFIG states,
 *   - serial isolation with several cards (the bus "AND" of 0x55/0xAA),
 *   - CSN assignment, Wake[CSN], resource data with the status bit,
 *   - per logical device configuration registers (0x30, 0x40-0x7F).
 * Two cards are present by default: a Creative SB16 PnP (audio + gameport)
 * and a Realtek RTL8019 (NE2000 compatible, PNP80D6).
 *
 * The register reads/writes come from vofa.c (VOFA_PortRead/VOFA_PortWrite).
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "isapnp.h"

void ISAPNP_Dump(void);

#define PNP_ADDR  0x279
#define PNP_WDATA 0xa79

enum { ST_WAIT_KEY, ST_SLEEP, ST_ISOLATE, ST_CONFIG };

#define MAX_LDN 4
typedef struct {
	const char *name;
	uint8_t serial[9];          /* vendor id (4), serial (4), checksum */
	uint8_t res[512];
	int res_len;
	int nldn;
	uint8_t csn;
	int state;
	int res_ptr;                /* index into serial[9] + res[] */
	int iso_bit;                /* 0..71 during isolation */
	int iso_half;               /* 0 = next read returns 0x55 phase */
	int out;                    /* dropped out of this isolation round */
	uint8_t ldn;
	uint8_t cfg[MAX_LDN][256];
} pnp_card_t;

static pnp_card_t cards[2];
static int ncards;
static int pnp_enabled = -1;
static uint8_t addr_reg;
static int rd_port;             /* 0 = not set */
static int key_pos;
static uint8_t key_seq[32];

static void make_key(void)
{
	int i;
	uint8_t k = 0x6a;
	for (i = 0; i < 32; i++) {
		key_seq[i] = k;
		k = (uint8_t)((k >> 1) | (((k ^ (k >> 1)) << 7) & 0x80));
	}
}

/* compressed EISA id, e.g. "CTL0044" -> 4 bytes as they appear on the wire */
static void eisa(const char *s, uint8_t *o)
{
	unsigned a = s[0] - '@', b = s[1] - '@', c = s[2] - '@';
	unsigned p = (unsigned)strtoul(s + 3, NULL, 16);
	o[0] = (uint8_t)((a << 2) | (b >> 3));
	o[1] = (uint8_t)(((b & 7) << 5) | c);
	o[2] = (uint8_t)(p >> 8);
	o[3] = (uint8_t)p;
}

static void finish_serial(pnp_card_t *c, const char *vid, uint32_t sn)
{
	int i;
	uint8_t crc = 0x6a;
	eisa(vid, c->serial);
	/* the serial number goes out little-endian (byte 4 first) */
	c->serial[4] = (uint8_t)sn; c->serial[5] = (uint8_t)(sn >> 8);
	c->serial[6] = (uint8_t)(sn >> 16); c->serial[7] = (uint8_t)(sn >> 24);
	for (i = 0; i < 64; i++) {
		int bit = (c->serial[i / 8] >> (i % 8)) & 1;
		crc = (uint8_t)((crc >> 1) | (((crc ^ (crc >> 1) ^ bit) << 7) & 0x80));
	}
	c->serial[8] = crc;
}

/* resource builder */
static pnp_card_t *bc;
static void put(uint8_t b) { if (bc->res_len < (int)sizeof bc->res) bc->res[bc->res_len++] = b; }
static void ansi(const char *s)
{
	int n = (int)strlen(s), i;
	put(0x82); put((uint8_t)n); put(0);
	for (i = 0; i < n; i++) put((uint8_t)s[i]);
}
static void ldev(const char *id)
{
	uint8_t o[4]; int i;
	eisa(id, o);
	put(0x15); for (i = 0; i < 4; i++) put(o[i]); put(0x00);
	bc->nldn++;
}
static void compat(const char *id)
{
	uint8_t o[4]; int i;
	eisa(id, o);
	put(0x1c); for (i = 0; i < 4; i++) put(o[i]);
}
static void irq(uint16_t mask) { put(0x23); put((uint8_t)mask); put((uint8_t)(mask >> 8)); put(0x01); }
static void dma(uint8_t mask) { put(0x2a); put(mask); put(0x08); }
static void io(uint16_t min, uint16_t max, uint8_t align, uint8_t len)
{
	put(0x47); put(0x01); put((uint8_t)min); put((uint8_t)(min >> 8));
	put((uint8_t)max); put((uint8_t)(max >> 8)); put(align); put(len);
}
static void end(void)
{
	int i; uint8_t sum = 0;
	put(0x79);
	for (i = 0; i < bc->res_len; i++) sum = (uint8_t)(sum + bc->res[i]);
	put((uint8_t)(0 - sum));
}

static int two_sb;
static void build_cards(void)
{
	memset(cards, 0, sizeof cards);
	/* card 1: Sound Blaster 16 PnP */
	bc = &cards[0]; bc->name = "SB16";
	finish_serial(bc, "CTL0044", 0x12345678u);
	put(0x0a); put(0x10); put(0x10);            /* PnP 1.0, vendor 1.0 */
	ansi("Creative SB16 PnP");
	ldev("CTL0031"); ansi("Audio");
	irq((1u << 5) | (1u << 7) | (1u << 9) | (1u << 10));
	dma((1u << 1) | (1u << 3));
	io(0x220, 0x280, 0x20, 0x10);
	io(0x330, 0x330, 0x01, 0x02);
	io(0x388, 0x388, 0x01, 0x04);
	ldev("CTL7001"); compat("PNPB02F"); ansi("Game");
	io(0x200, 0x200, 0x01, 0x08);
	end();
	if (two_sb) {                                   /* test: a second SB16 */
		bc = &cards[1]; bc->name = "SB16-2";
		finish_serial(bc, "CTL0044", 0x12345679u);
		put(0x0a); put(0x10); put(0x10);
		ansi("Creative SB16 PnP");
		ldev("CTL0031"); ansi("Audio");
		irq((1u << 5) | (1u << 7) | (1u << 9) | (1u << 10));
		dma((1u << 1) | (1u << 3));
		io(0x220, 0x280, 0x20, 0x10);
		io(0x330, 0x330, 0x01, 0x02);
		end();
		ncards = 2;
		return;
	}
	/* card 2: RTL8019 NE2000 */
	bc = &cards[1]; bc->name = "RTL8019";
	finish_serial(bc, "RTL8019", 0x00c0ffeeu);
	put(0x0a); put(0x10); put(0x10);
	ansi("Realtek RTL8019 Ethernet");
	ldev("RTL8019"); compat("PNP80D6"); ansi("NE2000 compatible");
	irq((1u << 3) | (1u << 4) | (1u << 5) | (1u << 9) | (1u << 10) | (1u << 11) | (1u << 12) | (1u << 15));
	io(0x300, 0x3e0, 0x20, 0x20);
	end();
	ncards = 2;
}

static void reset_card(pnp_card_t *c, int keep_csn)
{
	int l;
	if (!keep_csn) c->csn = 0;
	for (l = 0; l < MAX_LDN; l++) {
		memset(c->cfg[l], 0, 256);
		c->cfg[l][0x74] = c->cfg[l][0x75] = 4;     /* DMA: none */
	}
}

void ISAPNP_Reset(void)
{
	int i;
	if (pnp_enabled < 0) {
		const char *e = getenv("HATARI_ISAPNP");
		pnp_enabled = !(e && e[0] == '0');
		make_key();
		build_cards();
		if (pnp_enabled)
			fprintf(stderr, "ISAPNP: %d emulated cards on the VOFA ISA window\n", ncards);
	}
	addr_reg = 0; rd_port = 0; key_pos = 0;
	for (i = 0; i < ncards; i++) {
		reset_card(&cards[i], 0);
		cards[i].state = ST_WAIT_KEY;
	}
}

static void start_isolation_reads(void)
{
	int i;
	for (i = 0; i < ncards; i++)
		if (cards[i].state == ST_ISOLATE) {
			cards[i].iso_bit = 0; cards[i].iso_half = 0; cards[i].out = 0;
		}
}

static void write_reg(uint8_t r, uint8_t v)
{
	int i;
	switch (r) {
	 case 0x00:                                       /* set RD_DATA port */
		rd_port = ((int)v << 2) | 3;
		return;
	 case 0x02:                                       /* config control */
		for (i = 0; i < ncards; i++) {
			if (v & 0x01) reset_card(&cards[i], 1);
			if (v & 0x04) cards[i].csn = 0;
			if (v & 0x02) cards[i].state = ST_WAIT_KEY;
		}
		if (v & 0x02) {
			int cfgd = 0;
			for (i = 0; i < ncards; i++) if (cards[i].csn) cfgd = 1;
			key_pos = 0;
			if (cfgd) ISAPNP_Dump();
		}
		return;
	 case 0x03:                                       /* Wake[CSN] */
		for (i = 0; i < ncards; i++) {
			pnp_card_t *c = &cards[i];
			if (c->state == ST_WAIT_KEY) continue;
			if (c->csn == v) {
				c->res_ptr = 0;
				c->state = v == 0 ? ST_ISOLATE : ST_CONFIG;
			} else c->state = ST_SLEEP;
		}
		if (v == 0) start_isolation_reads();
		return;
	 case 0x06:                                       /* card select number */
		for (i = 0; i < ncards; i++)
			if (cards[i].state == ST_ISOLATE && !cards[i].out) {
				cards[i].csn = v; cards[i].state = ST_CONFIG;
				cards[i].res_ptr = 9;                 /* serial id already read */
			}
		return;
	 case 0x07:                                       /* logical device */
		for (i = 0; i < ncards; i++)
			if (cards[i].state == ST_CONFIG) cards[i].ldn = v;
		return;
	 default:
		if (r >= 0x30)
			for (i = 0; i < ncards; i++)
				if (cards[i].state == ST_CONFIG && cards[i].ldn < MAX_LDN)
					cards[i].cfg[cards[i].ldn][r] = v;
		return;
	}
}

static uint8_t isolation_read(void)
{
	/* every card still in the round drives its current bit; the bus ANDs:
	   0x55/0xAA appears when at least one card drives a 1 */
	int i, any = 0, half = -1, bit = -1;
	for (i = 0; i < ncards; i++) {
		pnp_card_t *c = &cards[i];
		if (c->state != ST_ISOLATE || c->out || c->iso_bit >= 72) continue;
		half = c->iso_half; bit = c->iso_bit;
		if ((c->serial[c->iso_bit / 8] >> (c->iso_bit % 8)) & 1) any = 1;
	}
	if (bit < 0) return 0xff;
	for (i = 0; i < ncards; i++) {
		pnp_card_t *c = &cards[i];
		if (c->state != ST_ISOLATE || c->out || c->iso_bit >= 72) continue;
		if (half == 1) {
			int mine = (c->serial[c->iso_bit / 8] >> (c->iso_bit % 8)) & 1;
			if (any && !mine) { c->out = 1; c->state = ST_SLEEP; }
			c->iso_bit++;
		}
		c->iso_half ^= 1;
	}
	if (!any) return 0x00;
	return half == 0 ? 0x55 : 0xaa;
}

static uint8_t read_reg(uint8_t r)
{
	int i;
	if (r == 0x01) return isolation_read();
	for (i = 0; i < ncards; i++) {
		pnp_card_t *c = &cards[i];
		if (c->state != ST_CONFIG) continue;
		switch (r) {
		 case 0x04: {                                 /* resource data */
			int p = c->res_ptr;
			uint8_t v = 0xff;
			if (p < 9) v = c->serial[p];
			else if (p - 9 < c->res_len) v = c->res[p - 9];
			c->res_ptr++;
			return v;
		 }
		 case 0x05: return 0x01;                      /* data always ready */
		 case 0x06: return c->csn;
		 case 0x07: return c->ldn;
		 default:
			if (r >= 0x30 && c->ldn < MAX_LDN) return c->cfg[c->ldn][r];
			return 0x00;
		}
	}
	return 0xff;
}

int ISAPNP_PortWrite(int port, uint8_t v)
{
	if (!pnp_enabled) return 0;
	if (port == PNP_ADDR) {
		int i, waiting = 0;
		for (i = 0; i < ncards; i++) if (cards[i].state == ST_WAIT_KEY) waiting = 1;
		if (waiting) {
			if (v == key_seq[key_pos]) {
				if (++key_pos == 32) {
					for (i = 0; i < ncards; i++)
						if (cards[i].state == ST_WAIT_KEY) cards[i].state = ST_SLEEP;
					key_pos = 0;
				}
			} else key_pos = (v == key_seq[0]) ? 1 : 0;
		}
		addr_reg = v;
		return 1;
	}
	if (port == PNP_WDATA) {
		int i, active = 0;
		for (i = 0; i < ncards; i++) if (cards[i].state != ST_WAIT_KEY) active = 1;
		if (active) write_reg(addr_reg, v);
		return 1;
	}
	return 0;
}

int ISAPNP_PortRead(int port, uint8_t *v)
{
	int i, active = 0;
	if (!pnp_enabled || !rd_port || port != rd_port) return 0;
	for (i = 0; i < ncards; i++) if (cards[i].state != ST_WAIT_KEY) active = 1;
	if (!active) return 0;
	*v = read_reg(addr_reg);
	return 1;
}

void ISAPNP_Disable(void) { pnp_enabled = 0; }
void ISAPNP_TestTwoSB(void) { two_sb = 1; build_cards(); pnp_enabled = 1; }

/* After configuration: report what the BIOS programmed (debug aid). */
void ISAPNP_Dump(void)
{
	int i, l;
	for (i = 0; i < ncards; i++)
		for (l = 0; l < cards[i].nldn; l++) {
			uint8_t *c = cards[i].cfg[l];
			fprintf(stderr, "ISAPNP: card %d (%s) csn=%d ldn %d act=%d io0=%03x io1=%03x io2=%03x irq=%d dma=%d\n",
			        i, cards[i].name, cards[i].csn, l, c[0x30],
			        (c[0x60] << 8) | c[0x61], (c[0x62] << 8) | c[0x63], (c[0x64] << 8) | c[0x65],
			        c[0x70], c[0x74]);
		}
}
