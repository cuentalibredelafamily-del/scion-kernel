#define HAKIOS_SOC_FIXED
/*
 * The Galaxy S6's panel brightness (zeroflte, Exynos 7420): a Samsung S6 AMOLED in MIPI command mode (4 lanes) on
 * DSIM0 (0x13900000), sent its brightness through the DSIM's command FIFO while the DECON keeps showing what the
 * boot loader set up. Only with boot-arg panel=1 (and, to blank the panel for a halt that powers the phone off,
 * halt_off=N): every address below belongs to this phone.
 *
 * Which panel this is matters, and Samsung's own driver decides it from the panel's ID: the kernel command line's
 * lcdtype= (passed by its boot loader from the ID read) masked with 0x00C0FFC0 against 0x400000 is the S6E3HA2;
 * anything else is the S6E3HA0. This driver reads the ID itself (register 04, under the level-2 key F0, as
 * Samsung's read-init does) and makes the same decision. On an S6E3HA0 it sends no brightness at all: Samsung's
 * dynamic driver sets that panel's dim_data to NULL and its set-brightness is a no-op, so there is no sequence of
 * its to send. On an S6E3HA2, brightness is the AID dimming of Samsung's kernel (dsim_backlight.c,
 * low_level_set_brightness): a gamma worked out from the panel's factory calibration (its MTP, register C8) at
 * each of 73 luminances, the AID packet (B2, the register that takes the light down between the gamma's own
 * level and the luminance's), ELVSS, VINT, and the takes (F7 03, F7 00), all behind the F0 and FC keys.
 *
 * This driver sends the AID alone, with the takes:
 *   F0 5A 5A, FC 5A 5A   the level-2 and level-3 keys on
 *   B2 hi lo             the level's AID (hakios.s6e3ha0_aid.h: Samsung's table for the luminance the level maps
 *                        to through br_tbl, its rev.C/rev.E row set chosen by ID byte 2 & 0x0F as Samsung chooses)
 *   F7 03, F7 00         the gamma updates ("take"), as Samsung sends them around the rest
 *   FC A5 A5, F0 A5 A5   the keys off
 * and leaves the gamma as the boot loader left it, so the light moves from the boot loader's level (down to its
 * dimmest row's), as the S9 panel driver's AOR-only fallback does. Left out, and why:
 *   CA           the gamma from the MTP: that is Samsung's dimming core (dimming_core.c, ~800 lines of arithmetic
 *                over its RC tables and the panel's centre gamma) worked out at start. It is the next step, not
 *                this one; until it is here the logged MTP (below) is what it will be checked against.
 *   B6 (ELVSS),  the panel's supply voltages (its OLEDs' cathode, its internal rail), set by Samsung per luminance
 *   F4 (VINT)    and temperature: not touched, as on the S9.
 *   B5 (ACL),    the current limit, the temperature report (B8, from a thermistor this driver does not read) and
 *   B8, 53 (HBM) high-brightness mode: left as the boot loader set them.
 * Level 0 is the dimmest row (2 nits), not off: the screen's off is panel_sleep's or the halt's, below.
 *
 * Writing a packet (DSIM0 of the 7420, a different block from the S9's): the payload, four bytes a word, into
 * PAYLOAD (0x40) first, then the header into PKTHDR (0x3C: the data type, then its two parameter bytes), as
 * Samsung's dsim_write_data does. Length 1 goes short without a parameter (0x05), length 2 short with one (0x15),
 * longer long (0x39, the length in the parameter bytes). Before a header the INTSRC empty bits are cleared
 * (written back); after it, the payload's being sent shows as INTSRC bit 29 (SFR_PL_FIFO_EMPTY) and the header's
 * as bit 28 (PH), each waited for with a 50 ms bound. A FIFOCTRL full bit (23/21) is waited out first.
 *
 * Reading the panel (dsim_drv.c's dsim_read_data): first "set maximum return packet size" (0x37, the count in the
 * header's first parameter byte), then the DCS read (0x06, the register in the same place; this DSIM has no BTA
 * bit in the header - the read packet type turns the bus round). INTSRC bit 18 (RX data done) says the answer is
 * in the RX FIFO (0x44), which has no empty bit on this block: the first word's low byte is the packet type
 * (0x02 acknowledge and error report, 0x08 end of transmission, 0x21/0x22 DCS or 0x11/0x12 generic short answers
 * of 1/2 bytes in bits 15-8 and 23-16, 0x1C/0x1A long ones, their length in bits 23-8 and their bytes in the
 * words after, four a word, the first lowest), and one word more follows, DSIM_RX_FIFO_READ_DONE (0x30800002 in
 * Samsung's dsim.h): Samsung fails the read when that word is not the sentinel; this driver logs it and keeps the
 * bytes when they are the count asked for. Stale words (RX data done already set before a read) are read out to
 * the sentinel, at most 64. Read at start, each logged:
 *   F0 5A 5A            the level-2 key on (Samsung's read-init opens only F0 for these)
 *   04, 3 bytes; C8, 44 bytes   the ID, and the MTP date block (the 35-byte MTP and the 9 after it, as read)
 *   F0 A5 A5            the key off, whatever happened
 * With panel_gamma_log=1 also CA (35 bytes) and B2 (2): the gamma and AID the boot loader left.
 *
 * Blank and sleep (hakios_s6e3ha8_blank() for a halt that powers the phone off, halt_off=N, and
 * hakios_s6e3ha8_power() with panel_sleep=1): Samsung's exit sequence for both panels of this family is bare, no
 * key: display off (28), sleep in (10), and its 120 ms wait before the supplies go (the HA0's exit waits 10 ms
 * between the two as well; kept here). Wake is sleep out (11), its wait, the brightness last set again, then
 * display on (29). The entry points keep the S6E3HA8 names: the callers (hakios.input.c's start-up,
 * hakios.exynos_poweroff.c's halt, the display service's power) are common, and only one panel driver is built
 * in a kernel (drivers/core/hakios.stubs.c has the stand-ins for neither).
 *
 * Boot-args:
 *   panel=1             the driver: without it nothing here runs
 *   panel_brightness=N  a brightness of 0-255 set once at start
 *   panel_write=0       read and identify, but send no brightness packets (diagnostic override; writes default on)
 *   panel_sleep=1       the screen's off and on from iOS sleep and wake the panel (off by default: the screen is
 *                       then dark by its brightness alone)
 *   panel_gamma_log=1   also read and log the boot loader's CA and B2 at start
 *
 * Sources: the phone's device tree (dsim@0x13900000; s6e3ha0_wqhd_panel: mode 2, command mode, 1440x2560) and
 * Samsung's kernel for the Galaxy S6, github.com/ExyHyperBrick/android_kernel_samsung_exynos7420 (lineage-24.0),
 * in drivers/video/exynos/decon: dsim_drv.c (dsim_write_data, dsim_write_hl_data, dsim_read_data, the FIFO waits),
 * dsim_reg_7420.c, regs-dsim.h, dsim.h (DSIM_RX_FIFO_READ_DONE), include/video/mipi_display.h (the packet types),
 * panels/dsim_backlight.c (low_level_set_brightness, get_acutal_br_index: the nearest luminance), and
 * panels/s6e3ha2_s6e3ha0_wqhd_lcd_ctrl.c with s6e3ha2_s6e3ha0_wqhd_param.h and s6e3ha2_wqhd_aid_dimming.h (the
 * ID/MTP reads, the HA2/HA0 decision, init_dimming's rev tables, the exit and display-on sequences, the keys).
 * GPL: read for these facts, nothing copied.
 *
 * kern.hakios.brightness: 0-255, written to set it (read: what it was set to, -1 never). CTLFLAG_KERN, so that the
 * USB console's "sysctl kern.hakios.brightness" reaches it too. What iOS sets reaches the panel through
 * hakios.backlight.cpp, where this driver registers at start: the display service's "brightness", and with
 * backlight=2 AppleARMBacklight's. Each set the DSIM took is logged, at most once a second.
 */
#include <kern/clock.h>
#include <kern/locks.h>
#include <libkern/libkern.h>
#include <mach/mach_time.h>
#include <mach/mach_types.h>
#include <pexpert/pexpert.h>
#include <sys/sysctl.h>
#include <sys/systm.h>
#include <sys/hakios.exynos_soc.h>
#include "hakios.s6e3ha0_aid.h"
#include <sys/hakios.log.h>
#include <sys/hakios.xnu.h>
#include "hakios.dev_strict.h"

extern int hakios_panel_register(const char *name, int (*set)(int level));	/* hakios.backlight.cpp */

SYSCTL_DECL(_kern_hakios);

#define DSIM_PA		EXYNOS_DSIM0_PA
#define DSIM_STATUS	0x04
#define DSIM_CONFIG	0x18
#define DSIM_INTSRC	0x34
#define  INTSRC_PH_EMPTY	(1u << 28)
#define  INTSRC_PL_EMPTY	(1u << 29)
#define  INTSRC_RX_DONE	(1u << 18)
#define DSIM_PKTHDR	0x3C
#define DSIM_PAYLOAD	0x40
#define DSIM_RXFIFO	0x44
#define DSIM_FIFOCTRL	0x4C
#define  FIFOCTRL_FULL_PH	(1u << 23)
#define  FIFOCTRL_FULL_PL	(1u << 21)

#define DCS_SHORT	0x05		/* no parameter */
#define DCS_READ	0x06
#define DCS_SHORT_PARAM	0x15		/* one parameter */
#define MAX_RETURN	0x37		/* set maximum return packet size */
#define DCS_LONG	0x39
#define RX_ACK_ERROR	0x02
#define RX_EOT		0x08
#define RX_GEN_SHORT_1	0x11
#define RX_GEN_SHORT_2	0x12
#define RX_GEN_LONG	0x1A
#define RX_DCS_LONG	0x1C
#define RX_DCS_SHORT_1	0x21
#define RX_DCS_SHORT_2	0x22
#define RX_ERRORS	0x3F3F		/* MIPI_DSI_ERR_BIT_MASK */
#define RX_DONE		0x30800002u	/* DSIM_RX_FIFO_READ_DONE */
#define RX_WORDS	64		/* DSIM_MAX_RX_FIFO */

#define REG_ID		0x04
#define REG_MTP		0xC8
#define REG_GAMMA	0xCA
#define REG_AID		0xB2
#define MTP_DATE_LEN	44		/* S6E3HA2_MTP_DATE_SIZE: the 35-byte MTP and what follows it */
#define GAMMA_LEN	35		/* GAMMA_CMD_CNT (36) less the register byte */

#define ID_HA2_MASK	0x00C0FFC0u	/* LCDTYPE_MASK */
#define ID_HA2		0x00400000u	/* S6E3HA2_WQXGA_ID1 */

static vm_offset_t dsim;
static lck_mtx_t *panel_lock;
static int panel_level = -1;
static uint32_t panel_failures, read_failures, panel_id;
static int panel_write = 1;
static uint32_t panel_sleep;
static bool panel_asleep;

/* the luminance rows of the identified panel (NULL: an S6E3HA0, or the ID was not read) */
static const struct ha0_aid_row *aid_rows;
static unsigned aid_count;
static bool panel_is_ha2;

static uint64_t
deadline_us(uint64_t us)
{
	uint64_t interval;

	nanoseconds_to_absolutetime(us * NSEC_PER_USEC, &interval);
	return mach_absolute_time() + interval;
}

static inline uint32_t rd(uint32_t off) { return *(volatile uint32_t *)(dsim + off); }
static inline void wr(uint32_t off, uint32_t v) { *(volatile uint32_t *)(dsim + off) = v; }

/* wait (bounded by `us`) for INTSRC bit `bit` to show; 0 when it did */
static int
wait_intsrc(uint32_t bit, uint64_t us)
{
	uint64_t deadline = deadline_us(us);

	while (!(rd(DSIM_INTSRC) & bit) && mach_absolute_time() < deadline) {
	}
	return (rd(DSIM_INTSRC) & bit) != 0 ? 0 : -1;
}

/* one packet: its payload (if any) into PAYLOAD, then its header into PKTHDR, as dsim_write_data sends it */
static bool
dsim_packet(uint32_t header, const uint8_t *payload, uint32_t len, bool is_long)
{
	uint64_t deadline = deadline_us(50000);

	while ((rd(DSIM_FIFOCTRL) & (FIFOCTRL_FULL_PH | FIFOCTRL_FULL_PL)) != 0 &&
	    mach_absolute_time() < deadline) {
	}
	if ((rd(DSIM_FIFOCTRL) & (FIFOCTRL_FULL_PH | FIFOCTRL_FULL_PL)) != 0) {
		return false;
	}
	wr(DSIM_INTSRC, INTSRC_PH_EMPTY | INTSRC_PL_EMPTY);
	for (uint32_t i = 0; i < len; i += 4) {
		uint32_t word = 0;

		for (uint32_t j = 0; j < 4 && i + j < len; j++) {
			word |= (uint32_t)payload[i + j] << (8 * j);
		}
		wr(DSIM_PAYLOAD, word);
	}
	wr(DSIM_PKTHDR, header);
	bool ok = wait_intsrc(INTSRC_PH_EMPTY, 50000) == 0;

	if (is_long) {
		ok = (wait_intsrc(INTSRC_PL_EMPTY, 50000) == 0) && ok;
	}
	wr(DSIM_INTSRC, INTSRC_PH_EMPTY | INTSRC_PL_EMPTY);
	return ok;
}

/* one DCS command, as dsim_write_hl_data sends it: 1 byte short, 2 short with a parameter, longer long */
static bool
dsim_send(const uint8_t *data, uint32_t len)
{
	if (len == 1) {
		return dsim_packet(DCS_SHORT | (uint32_t)data[0] << 8, NULL, 0, false);
	}
	if (len == 2) {
		return dsim_packet(DCS_SHORT_PARAM | (uint32_t)data[0] << 8 | (uint32_t)data[1] << 16, NULL, 0,
		    false);
	}
	return dsim_packet(DCS_LONG | (len & 0xff) << 8 | ((len >> 8) & 0xff) << 16, data, len, true);
}

/* read the RX FIFO out to its done sentinel (at most RX_WORDS words): stale words before a read */
static void
rx_drain(void)
{
	for (unsigned n = 0; n < RX_WORDS; n++) {
		uint32_t w;

		if ((rd(DSIM_INTSRC) & INTSRC_RX_DONE) == 0) {
			break;
		}
		w = rd(DSIM_RXFIFO);
		if (w == RX_DONE) {
			break;
		}
	}
}

/* a DCS read of `len' bytes (1-40) of register `reg' (dsim_read_data): true when exactly that many came */
static bool
dsim_read(uint8_t reg, uint8_t *buf, uint32_t len)
{
	uint32_t word, first = 0, got = 0, size;
	const char *why = NULL;

	rx_drain();
	wr(DSIM_INTSRC, INTSRC_RX_DONE | INTSRC_PH_EMPTY | INTSRC_PL_EMPTY);
	if (!dsim_packet(MAX_RETURN | len << 8, NULL, 0, false) ||
	    !dsim_packet(DCS_READ | (uint32_t)reg << 8, NULL, 0, false)) {
		why = "the request was not sent";
		goto out;
	}
	if (wait_intsrc(INTSRC_RX_DONE, 100000) != 0) {
		why = "no answer (RX data done never set)";
		goto out;
	}
	word = rd(DSIM_RXFIFO);
	first = word;
	switch (word & 0xff) {
	case RX_ACK_ERROR:
		why = ((word >> 8) & RX_ERRORS) != 0 ? "the panel reported an error" : "an acknowledge, no data";
		break;
	case RX_EOT:
		why = "an end of transmission, no data";
		break;
	case RX_DCS_SHORT_1:
	case RX_GEN_SHORT_1:
	case RX_DCS_SHORT_2:
	case RX_GEN_SHORT_2:
		size = (word & 0xff) == RX_DCS_SHORT_1 || (word & 0xff) == RX_GEN_SHORT_1 ? 1 : 2;
		for (uint32_t i = 0; i < size && i < len; i++) {
			buf[i] = (uint8_t)(word >> (8 + 8 * i));
		}
		got = size;
		break;
	case RX_DCS_LONG:
	case RX_GEN_LONG:
		size = (word >> 8) & 0xffff;
		for (uint32_t i = 0; i < size; i += 4) {
			uint32_t data = rd(DSIM_RXFIFO);

			for (uint32_t j = 0; j < 4 && i + j < size && i + j < len; j++) {
				buf[i + j] = (uint8_t)(data >> (8 * j));
			}
		}
		got = size;
		break;
	default:
		why = "a packet of unknown type";
		break;
	}
	if (why == NULL) {
		uint32_t done = rd(DSIM_RXFIFO);

		if (done != RX_DONE) {
			say("s6e3ha0: read %02X: after %u bytes the FIFO gave %08x, not the read-done word %08x "
			    "(%s)\n", reg, got, done, RX_DONE, got == len ? "bytes kept" : "read failed");
			if (got != len) {
				why = "an answer of another length";
			}
		} else if (got != len) {
			why = "an answer of another length";
		}
	}
out:
	{
		uint32_t intsrc = rd(DSIM_INTSRC);

		wr(DSIM_INTSRC, INTSRC_RX_DONE | INTSRC_PH_EMPTY | INTSRC_PL_EMPTY);
		if (why != NULL && read_failures++ < 8) {
			say("s6e3ha0: read %02X (%u bytes): %s (got %u, first word %08x; INTSRC %x, FIFOCTRL %x)\n",
			    reg, len, why, got, first, intsrc, rd(DSIM_FIFOCTRL));
		}
	}
	return why == NULL;
}

static bool
panel_read(uint8_t reg, uint8_t *buf, uint32_t len)
{
	for (int attempt = 0; attempt < 3; attempt++) {
		if (dsim_read(reg, buf, len)) {
			return true;
		}
	}
	return false;
}

static void
say_bytes(const char *what, const uint8_t *bytes, uint32_t len)
{
	char line[3 * 48 + 1];
	uint32_t at = 0;

	for (uint32_t i = 0; i < len && i < 48; i++) {
		at += (uint32_t)snprintf(line + at, sizeof(line) - at, " %02X", bytes[i]);
	}
	line[at] = 0;
	say("s6e3ha0: %s:%s\n", what, line);
}

/* the nearest luminance row to `nit' nits (dsim_backlight.c's get_acutal_br_index: the first minimum wins) */
static unsigned
aid_index_of(unsigned nit)
{
	unsigned best = 0, min = ~0u;

	for (unsigned i = 0; i < aid_count; i++) {
		unsigned gap = nit > aid_rows[i].nit ? nit - aid_rows[i].nit : aid_rows[i].nit - nit;

		if (gap < min) {
			min = gap;
			best = i;
		}
	}
	return best;
}

/* brightness 0-255: the level's AID packet behind the keys, with the takes (see the header) */
static int
panel_set(int level)
{
	static const uint8_t key2_on[] = { 0xF0, 0x5A, 0x5A }, key3_on[] = { 0xFC, 0x5A, 0x5A };
	static const uint8_t take[] = { 0xF7, 0x03 }, take_l[] = { 0xF7, 0x00 };
	static const uint8_t key3_off[] = { 0xFC, 0xA5, 0xA5 }, key2_off[] = { 0xF0, 0xA5, 0xA5 };
	unsigned idx;
	bool ok;

	if (dsim == 0 || level < 0 || level > 255) {
		return EINVAL;
	}
	if (!panel_write) {
		static uint64_t said_at;
		uint64_t now = mach_absolute_time(), second;

		panel_level = level;
		nanoseconds_to_absolutetime(NSEC_PER_SEC, &second);
		if (said_at == 0 || now - said_at >= second) {
			say("s6e3ha0: brightness %d requested; panel_write=0, no panel packet sent\n", level);
			said_at = now;
		}
		return 0;
	}
	if (aid_rows == NULL) {
		static bool said;

		if (!said) {
			said = true;
			say("s6e3ha0: brightness %d not sent: no AID table (the panel is an S6E3HA0, whose Samsung driver "
			    "sets no brightness, or its ID was not read)\n", level);
		}
		return ENODEV;
	}
	idx = aid_index_of(ha0_br_tbl[level]);
	if (aid_rows[idx].nit == 0) {
		return 0;
	}
	lck_mtx_lock(panel_lock);
	ok = dsim_send(key2_on, sizeof(key2_on));
	ok = dsim_send(key3_on, sizeof(key3_on)) && ok;
	ok = dsim_send(aid_rows[idx].aid, sizeof(aid_rows[idx].aid)) && ok;
	ok = dsim_send(take, sizeof(take)) && ok;
	ok = dsim_send(take_l, sizeof(take_l)) && ok;
	ok = dsim_send(key3_off, sizeof(key3_off)) && ok;		/* (the keys off whatever happened) */
	ok = dsim_send(key2_off, sizeof(key2_off)) && ok;
	if (ok) {
		panel_level = level;
	} else {
		panel_failures++;
	}
	lck_mtx_unlock(panel_lock);
	if (!ok && panel_failures <= 3) {
		say("s6e3ha0: brightness %d (AID %02X %02X %02X for %u nits) not sent: the DSIM's FIFO did not take "
		    "it (FIFOCTRL %x, INTSRC %x)\n", level, aid_rows[idx].aid[0], aid_rows[idx].aid[1],
		    aid_rows[idx].aid[2], aid_rows[idx].nit, rd(DSIM_FIFOCTRL), rd(DSIM_INTSRC));
	} else if (ok) {
		static uint64_t said_at;
		static uint32_t unsaid;
		uint64_t now = mach_absolute_time(), second;

		nanoseconds_to_absolutetime(NSEC_PER_SEC, &second);
		if (said_at == 0 || now - said_at >= second) {
			say("s6e3ha0: brightness %d sent (AID %02X %02X %02X for %u nits; the DSIM took every packet; "
			    "%u sets not logged since the last line)\n", level, aid_rows[idx].aid[0],
			    aid_rows[idx].aid[1], aid_rows[idx].aid[2], aid_rows[idx].nit, unsaid);
			said_at = now;
			unsaid = 0;
		} else {
			unsaid++;
		}
	}
	return ok ? 0 : EIO;
}

/*
 * hakios_dev_strict=1 (drivers/core/hakios.platform.c): the brightness is set only by root and by SpringBoard and
 * backboardd (inject_sb.c's slider), panel_write only by root. Read by anybody, as before.
 */
static const char *const brightness_programs[] = { "/System/Library/CoreServices/SpringBoard.app/SpringBoard",
	                                           "/usr/libexec/backboardd", NULL };

static int
panel_sysctl_brightness(__unused struct sysctl_oid *oidp, __unused void *arg1, __unused int arg2, struct sysctl_req *req)
{
	int value = panel_level, error;

	error = sysctl_io_number(req, value, sizeof(value), &value, NULL);
	if (error != 0 || req->newptr == 0) {
		return error;
	}
	if ((error = hakios_dev_open_check("kern.hakios.brightness", brightness_programs)) != 0) {
		return error;
	}
	return panel_set(value);
}

static int
panel_sysctl_write(__unused struct sysctl_oid *oidp, __unused void *arg1, __unused int arg2, struct sysctl_req *req)
{
	int value = panel_write, error;

	error = sysctl_io_number(req, value, sizeof(value), &value, NULL);
	if (error != 0 || req->newptr == 0) {
		return error;
	}
	if ((error = hakios_dev_strict_root("kern.hakios.panel_write")) != 0) {
		return error;
	}
	panel_write = value;
	return 0;
}

SYSCTL_PROC(_kern_hakios, OID_AUTO, brightness, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED | CTLFLAG_ANYBODY | CTLFLAG_KERN,
    NULL, 0, panel_sysctl_brightness, "I", "the panel's brightness, 0-255 (-1: never set); writing sets it (Galaxy S6, panel=1)");
SYSCTL_PROC(_kern_hakios, OID_AUTO, panel_write, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED | CTLFLAG_ANYBODY | CTLFLAG_KERN,
    NULL, 0, panel_sysctl_write, "I", "allow S6E3HA0 brightness packets (defaults on; set 0 for read-only diagnostics)");
SYSCTL_UINT(_kern_hakios, OID_AUTO, panel_id, CTLFLAG_RD | CTLFLAG_LOCKED | CTLFLAG_KERN, &panel_id, 0,
    "S6 panel ID read at startup");
SYSCTL_UINT(_kern_hakios, OID_AUTO, panel_failures, CTLFLAG_RD | CTLFLAG_LOCKED | CTLFLAG_KERN, &panel_failures, 0,
    "S6E3HA0 brightness packet failures");
SYSCTL_UINT(_kern_hakios, OID_AUTO, panel_read_failures, CTLFLAG_RD | CTLFLAG_LOCKED | CTLFLAG_KERN, &read_failures, 0,
    "S6E3HA0 read failures");

/*
 * The panel dark, for a halt that powers the phone off (drivers/power/exynos/hakios.exynos_poweroff.c, halt_off=N):
 * Samsung's exit sequence for both panels (display off 28, sleep in 10, bare, no key; s6e3ha0_wqhd_exit waits
 * 10 ms between, s6e3ha2_wqhd_exit 120 ms after sleep-in before the supplies go). Without panel=1 too: the DSIM
 * is mapped here if the driver never started. The lock is only tried (a halt does not wait on a brightness change
 * that never ends); taken or not, the packets go. True when the DSIM took both.
 */
bool hakios_s6e3ha8_blank(int (*say_as)(const char *, ...));

bool
hakios_s6e3ha8_blank(int (*say_as)(const char *, ...))
{
	static const uint8_t display_off[] = { 0x28 }, sleep_in[] = { 0x10 };
	bool locked = panel_lock != NULL && lck_mtx_try_lock(panel_lock), off, asleep;

	if (dsim == 0) {
		dsim = ml_io_map(DSIM_PA, 0x1000);
	}
	if (dsim == 0) {
		say_as("s6e3ha0: blank: cannot map the DSIM at 0x%lx\n", DSIM_PA);
		if (locked) {
			lck_mtx_unlock(panel_lock);
		}
		return false;
	}
	off = dsim_send(display_off, sizeof(display_off));
	say_as("s6e3ha0: blank: display off (28) %s (FIFOCTRL %x, INTSRC %x)%s\n", off ? "sent" : "NOT SENT",
	    rd(DSIM_FIFOCTRL), rd(DSIM_INTSRC), panel_lock == NULL ? "" : locked ? "" : "; the panel's lock was held: sent without it");
	delay(10 * 1000);
	asleep = dsim_send(sleep_in, sizeof(sleep_in));
	delay(120 * 1000);			/* Samsung's wait after sleep-in, before the supplies go */
	say_as("s6e3ha0: blank: sleep-in (10) %s (FIFOCTRL %x, INTSRC %x)\n", asleep ? "sent" : "NOT SENT",
	    rd(DSIM_FIFOCTRL), rd(DSIM_INTSRC));
	if (locked) {
		lck_mtx_unlock(panel_lock);
	}
	return off && asleep;
}

/*
 * panel_sleep=1 (off by default; with panel=1): the screen's off and on from iOS (backboardd's power request to
 * the display service, through hakios_display_power()) reach the panel:
 *   off  28, 10 ms, 10, 120 ms (Samsung's exit, above). The supplies stay on, and with them what the panel was
 *        set to: its gamma, TE, the boot loader's ELVSS.
 *   on   11 (sleep out), 120 ms; the brightness last set, again; then 29 (display on). Samsung's drivers send
 *        29 bare in their display-on and 11 in their init sequences; whether the panel keeps everything else
 *        through a sleep-in is for the phone to show (if the picture comes back wrong or not at all:
 *        panel_sleep=0, and the screen as before -- dark only by its brightness).
 * 0 sent, ENODEV without panel_sleep=1 (or panel=1), EIO if the DSIM did not take a packet.
 */
int hakios_s6e3ha8_power(bool on);

int
hakios_s6e3ha8_power(bool on)
{
	static const uint8_t display_off[] = { 0x28 }, sleep_in[] = { 0x10 }, sleep_out[] = { 0x11 }, display_on[] = { 0x29 };
	bool first, second;
	int level;

	if (!panel_sleep || dsim == 0 || panel_lock == NULL) {
		return ENODEV;
	}
	lck_mtx_lock(panel_lock);
	if (on == !panel_asleep) {
		lck_mtx_unlock(panel_lock);
		return 0;			/* (already so) */
	}
	if (!on) {
		first = dsim_send(display_off, sizeof(display_off));
		delay(10 * 1000);
		second = dsim_send(sleep_in, sizeof(sleep_in));
		delay(120 * 1000);		/* Samsung's wait after sleep-in */
		panel_asleep = true;
		level = panel_level;
	} else {
		first = dsim_send(sleep_out, sizeof(sleep_out));
		delay(120 * 1000);		/* the sleep-out wait (DCS 0x11) */
		panel_asleep = false;
		level = panel_level;
		second = true;
	}
	lck_mtx_unlock(panel_lock);
	if (on) {
		if (level >= 0) {
			(void)panel_set(level);		/* (logs itself) */
		}
		lck_mtx_lock(panel_lock);
		second = dsim_send(display_on, sizeof(display_on)) && second;
		lck_mtx_unlock(panel_lock);
	}
	say("s6e3ha0: panel_sleep: %s: %s %s, %s %s (brightness %d; FIFOCTRL %x, INTSRC %x)\n", on ? "screen on" : "screen off",
	    on ? "sleep-out (11)" : "display off (28)", first ? "sent" : "NOT SENT", on ? "display on (29)" : "sleep-in (10)",
	    second ? "sent" : "NOT SENT", level, rd(DSIM_FIFOCTRL), rd(DSIM_INTSRC));
	return first && second ? 0 : EIO;
}

void
hakios_s6e3ha8_init(void)
{
	static const uint8_t key2_on[] = { 0xF0, 0x5A, 0x5A }, key2_off[] = { 0xF0, 0xA5, 0xA5 };
	uint32_t enabled = 0, level = 0, write_arg, gamma_log = 0;
	uint8_t id[3] = { 0 }, mtp[MTP_DATE_LEN];
	bool have_id, have_mtp;

	if (!PE_parse_boot_argn("panel", &enabled, sizeof(enabled)) || enabled == 0) {
		return;
	}
	panel_lock = lck_mtx_alloc_init(lck_grp_alloc_init("s6e3ha0", LCK_GRP_ATTR_NULL), LCK_ATTR_NULL);
	dsim = ml_io_map(DSIM_PA, 0x1000);
	if (dsim == 0) {
		say("s6e3ha0: cannot map the DSIM at 0x%lx\n", DSIM_PA);
		return;
	}
	panel_write = 1;
	if (PE_parse_boot_argn("panel_write", &write_arg, sizeof(write_arg))) {
		panel_write = write_arg != 0;
	}
	(void)PE_parse_boot_argn("panel_sleep", &panel_sleep, sizeof(panel_sleep));
	say("s6e3ha0: DSIM0: STATUS %x, CONFIG %x, INTSRC %x, FIFOCTRL %x; panel_write=%d; "
	    "kern.hakios.brightness sets the panel's brightness\n", rd(DSIM_STATUS), rd(DSIM_CONFIG),
	    rd(DSIM_INTSRC), rd(DSIM_FIFOCTRL), panel_write);
	/* the ID and the MTP, under the level-2 key as Samsung's read-init reads them */
	lck_mtx_lock(panel_lock);
	(void)dsim_send(key2_on, sizeof(key2_on));
	have_id = panel_read(REG_ID, id, sizeof(id));
	have_mtp = panel_read(REG_MTP, mtp, MTP_DATE_LEN);
	if (have_id && PE_parse_boot_argn("panel_gamma_log", &gamma_log, sizeof(gamma_log)) && gamma_log != 0) {
		uint8_t ca[GAMMA_LEN], aid[2];

		if (panel_read(REG_GAMMA, ca, sizeof(ca))) {
			say_bytes("the boot loader's gamma (CA)", ca, sizeof(ca));
		}
		if (panel_read(REG_AID, aid, sizeof(aid))) {
			say("s6e3ha0: the boot loader's AID (B2): %02X %02X\n", aid[0], aid[1]);
		}
	}
	(void)dsim_send(key2_off, sizeof(key2_off));
	lck_mtx_unlock(panel_lock);

	panel_id = (uint32_t)id[0] << 16 | (uint32_t)id[1] << 8 | id[2];
	panel_is_ha2 = have_id && ((panel_id & ID_HA2_MASK) == ID_HA2);
	if (have_mtp) {
		say_bytes("MTP date block (C8, 44 bytes; the MTP is the first 35)", mtp, MTP_DATE_LEN);
	}
	if (!have_id) {
		say("s6e3ha0: the panel ID was not read: brightness is not sent (nothing else is assumed)\n");
	} else if (!panel_is_ha2) {
		say("s6e3ha0: ID %06x: an S6E3HA0: Samsung's dynamic driver sets no brightness on it (dim_data NULL), "
		    "and neither does this one\n", panel_id);
	} else {
		unsigned rev = id[2] & 0x0F;

		if (rev <= 2) {
			aid_rows = ha0_aid_rc;
			say("s6e3ha0: ID %06x: an S6E3HA2 rev %u: the RC luminance rows\n", panel_id, rev);
		} else {
			aid_rows = ha0_aid_re;
			say("s6e3ha0: ID %06x: an S6E3HA2 rev %u: the RE luminance rows\n", panel_id, rev);
		}
		aid_count = sizeof(ha0_aid_rc) / sizeof(ha0_aid_rc[0]);
		say("s6e3ha0: brightness by the AID alone (%u luminances, %u nits at level 255; the gamma is the "
		    "boot loader's, Samsung's MTP gamma is not sent yet)\n", aid_count,
		    aid_rows[aid_index_of(ha0_br_tbl[255])].nit);
	}
	(void)hakios_panel_register("s6e3ha0", panel_set);
	if (panel_sleep) {
		say("s6e3ha0: panel_sleep=%u: the screen's off from iOS puts the panel to sleep (28, 10), its on wakes "
		    "it (11, 29)\n", panel_sleep);
	}
	if (PE_parse_boot_argn("panel_brightness", &level, sizeof(level))) {
		int error = panel_set((int)level);

		say("s6e3ha0: brightness %u: %s\n", level, error == 0 ? "sent" : "NOT SENT");
	}
}
