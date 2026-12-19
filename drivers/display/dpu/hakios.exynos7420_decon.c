/*
 * Scan-out on the Exynos 7420 DECON (Galaxy S6, zeroflte): frames are shown from buffers of their own, not from the
 * buffer the DECON is reading.
 *
 * MiniIOMobileFramebuffer.cpp draws each frame into a buffer and calls in here to have the DECON show that buffer from
 * its next refresh on. Otherwise the frame is drawn into the buffer the DECON is reading, which tears. This runs only
 * with boot-arg fb_flip=1 or fb_dpp=1 (read by MiniIOMobileFramebuffer.cpp); with neither, the DECON is only read.
 *
 * Boot state (Samsung's S-Boot sets up the display; this kernel only writes into the buffer): DECON0 (0x13930000) in
 * MIPI command mode (VIDOUTCON0's I80IF, LCD on), frames started by the panel's TE (HW trigger, TRIGCON), 1440 x 2560.
 * One window (of seven) is on: either a direct DMA channel (G0 or G1, its buffer address in the DECON's VIDW_ADD0) or
 * a VPP block (VG0 or VG1, its buffer address in the VPP's VG_BASE_ADDR_Y(0), the DECON window fed from it over OTF).
 * The window the probe finds reading the boot framebuffer is the one flipped; if none is found, or the DECON is not
 * in command mode with the HW trigger on, nothing is written and the caller draws into the boot framebuffer as before.
 *
 * Two modes, both off by default:
 *
 *   fb_flip=1   The boot window and channel as they are, into one of three buffers of the panel's size (the boot
 *               framebuffer excluded). A flip masks the HW trigger (TRIGCON bit 4, as decon_reg_set_trigger does),
 *               protects the window (SHADOWCON), writes the buffer's address (the DECON's VIDW_ADD0, or the VPP's
 *               base with its SFR update forced), unprotects, requests the standalone shadow update (DECON_UPDATE
 *               bit 0) and unmasks the trigger. The DECON takes the new address at the start of its next frame (the
 *               next TE) and clears the bit; only then is the next frame flipped, so no buffer is written while the
 *               DECON reads it. (What the shadow update is measured against is logged at the probe: the DECON's
 *               DECON_UPDATE, DECON_CFRMID and DECON_RRFRMID registers; which of the last two counts frames is for
 *               the phone's log to say.)
 *   fb_dpp=1    Scaling in hardware. The window is put on VG0 (WINCHMAP0's field for it: 2 on DECON0), or stays on
 *               the VPP the boot loader used, set up from scratch to read the caller's picture (iOS's size) and scale
 *               it to the panel's 1440 x 2560: source and scaled sizes, the ratios (source/destination in 1.20),
 *               the scaler's taps (Catmull-Rom, computed here as in hakios.exynos_dpu.c; eight across, four down,
 *               nine phases, both banks), the QoS lookup tables and dynamic gating Samsung's VPP driver writes
 *               (0x44444444, 0x3F), the frame alpha 0xFF and the smart-interface pixel count. The registers are
 *               forced in (VG_ENABLE's SFR_UPDATE_FORCE) and read back; the window is moved only if they stuck (a
 *               VPP whose power domain is off does not answer). After the move, some refreshes are waited out and
 *               the VPP's error bits are read; on any error the boot window's channel, map and buffer are restored.
 *
 * Not done: fb_psr (the DECON's HW trigger auto-mask, TRIGCON bit 6, is left as the boot loader set it) and
 * fb_planes: hakios_scanout_planes() always refuses here, and the layers are blended on the processor as before.
 *
 * The buffers are in the board's reserved-memory video region (0xE2A00000, 228 MB: exynos7420-zero_common.dtsi),
 * after the boot framebuffer UniLoader puts at its start (1440 x 2560 x 4 = 0xE10000): three of the panel's size
 * from 0xE3C00000, and fb_zc's pool of four 12 MB slots after them, all below 4 GB (the DECON and the VPP take
 * 32-bit addresses) and outside XNU's RAM as the loader leaves it. What else of that region the boot loader uses
 * is for the phone to show; the probe prints every address handed out.
 *
 * Registers and fields (from Samsung's exynos7420 decon driver; see Sources):
 *   DECON0 0x13930000: VIDCON0 0x0000 (bit 1 ENVID, bit 0 shadow ENVID, bit 2 stop status), VIDOUTCON0 0x0004
 *     (bit 23 I80IF command mode, bit 24 LCD on), SHADOWCON 0x0030 (bit 10+w window protected), WINCHMAP0 0x0040
 *     (bits 4w-4w+2: window w's channel; on DECON0 the value is the idma type: 0 G0, 1 G1, 2 VG0, 3 VG1, 4 VGR0,
 *     5 VGR1), WINCON(w) 0x0050+4w (bit 0 on, bits 2-4 the pixel format, 0 ARGB8888), VIDW_ADD0(w) 0x0080+0x10w,
 *     VIDW_WHOLE_X/Y(w) 0x0130/0x0134+8w, VIDOSD_A/B(w) 0x0230/0x0234+0x20w (x at bits 13-25, y at 0-12; B is the
 *     last pixel), TRIGCON 0x06B0 (bit 3 HW trigger on, bit 4 trigger allowed (clear masks it), bit 6 auto-mask,
 *     bit 13 save-disable), DECON_UPDATE 0x0710 (bit 0 standalone update: set to ask, cleared when taken),
 *     DECON_CFRMID 0x0714, DECON_RRFRMID 0x0718 (read and logged; see above).
 *   VPP (VG0 0x13E02000, VG1 0x13E03000; VGR0/1 are the rotation blocks): ENABLE 0x00 (bit 2 op status, bit 4 SFR
 *     update force), IRQ 0x04 (bit 17 deadlock, 19 read slave error; status, read back), IN_CON 0x08 (bits 11-15
 *     image format, 0 ARGB8888; bits 8-10 rotation, cleared here), OUT_CON 0x0C (bits 17-18 colour type, 0 is
 *     601 wide; bits 24-31 frame alpha), SRC_SIZE 0x10 (width in pixels = the stride, height; h at bits 16-28),
 *     SRC_OFFSET 0x14, IMG_SIZE 0x18, SCALED_SIZE 0x2C, H_RATIO/V_RATIO 0x44/0x48 (source/destination in 1.20,
 *     truncated as Samsung's vpp_hw_set_scale_ratio does for an integer source), BASE_ADDR_Y(0) 0x74,
 *     BASE_ADDR_CB(0) 0x94 (not touched: an RGB8888 source has no chroma plane), the scaler coefficients:
 *     vertical (4 taps) at 0x200 + 4 phase + 0x24 tap, horizontal (8 taps) at 0x290 + 4 phase + 0x24 tap, phases
 *     0-8, both banks (+0x200 the chroma one, as Samsung writes both), start positions 0x5B0-0x5CC (0 here: an
 *     integer source has no fraction, vpp_hw_set_in_size), QoS LUT 0x60/0x64, SMART_IF_PIXEL_NUM 0xA48,
 *     DYNAMIC_GATING_ENABLE 0xA54. Limits (vpp_drv.c, non-rotation RGB): sizes 16-4096, scaling 1/2 to 8 times.
 *
 * Sources: Samsung's kernel for the Galaxy S6, github.com/ExyHyperBrick/android_kernel_samsung_exynos7420
 * (lineage-24.0; the same tree as socs/exynos7420/soc.conf's): drivers/video/exynos/decon (regs-decon.h,
 * decon_reg_7420.c: the trigger, shadow-protect, window-channel and update sequences; decon_core.c's
 * __decon_update_regs order of operations), vpp/ (regs-vpp.h, vpp_regs.c: the format, sizes, ratio and
 * base-address writes, vpp_hw_set_rgb_type, vpp_hw_set_plane_alpha_fixed, vpp_hw_set_lookup_table,
 * vpp_hw_set_dynamic_clock_gating, vpp_hw_set_smart_if_pix_num; vpp_drv.c: the power-on sequence they are called
 * from, the fraction positions of an integer source), decon_common.h (the idma types); and the device trees of
 * the same tree (exynos7420.dtsi: decon_0, dsim_0, vg_0/vg_1/vgr_0/vgr_1; exynos7420-zero_common.dtsi:
 * reserved-memory's video region; exynos7420-zeroflte_eur_open_00.dts: the s6e3ha0_wqhd panel, 1440x2560,
 * command mode). GPL: read for these facts, nothing copied.
 */
#define HAKIOS_SOC_FIXED
#include <stdarg.h>
#include <kern/clock.h>
#include <libkern/libkern.h>
#include <mach/mach_types.h>
#include <pexpert/pexpert.h>
#include <sys/systm.h>
#include <sys/hakios.exynos_soc.h>
#include <sys/hakios.log.h>
#include <sys/hakios.xnu.h>

/* the display driver's side (MiniIOMobileFramebuffer.cpp); stand-ins in drivers/core/hakios.stubs.c */
int hakios_scanout_probe(uint64_t fb_phys, uint32_t width, uint32_t height, uint32_t rowbytes);
int hakios_scanout_memory(uint64_t bytes, unsigned count, uint64_t *phys);
int hakios_scanout_attach(int mode, const uint64_t *phys, unsigned count, uint32_t width, uint32_t height,
    uint32_t rowbytes, unsigned shown);
int hakios_scanout_flip(unsigned index);
int hakios_scanout_latched(void);
void hakios_scanout_detach(const char *why);
uint32_t hakios_scanout_refreshes(void);
int hakios_scanout_carve(uint64_t bytes, uint64_t *phys);
void hakios_scanout_uncarve(uint64_t phys);
int hakios_scanout_carved(uint64_t phys);
int hakios_scanout_show(uint64_t phys, uint32_t rowbytes);
int hakios_scanout_planes(uint64_t upper, uint32_t upper_rowbytes, uint64_t lower, uint32_t lower_rowbytes, uint32_t x,
    uint32_t y, uint32_t w, uint32_t h);

#define DECON_PA                EXYNOS_DECON_PA
#define DECON_SIZE              0x10000         /* the decon_0 node's reg size */
#define WINDOWS                 7               /* max_win of decon_0 */

#define VIDCON0                 0x0000
#define  VIDCON0_ENVID_F        (1u << 0)
#define  VIDCON0_ENVID          (1u << 1)
#define VIDOUTCON0              0x0004
#define  VIDOUTCON0_IF_MASK     (1u << 23)
#define  VIDOUTCON0_I80IF       (1u << 23)      /* MIPI command mode */
#define  VIDOUTCON0_LCD_ON      (1u << 24)
#define SHADOWCON               0x0030
#define  WIN_PROTECT(w)         (1u << (10 + (w)))
#define WINCHMAP0               0x0040
#define WINCON(w)               (0x0050 + 4 * (w))
#define  WINCON_ENWIN           (1u << 0)
#define  WINCON_BPPMODE         (7u << 2)
#define VIDW_ADD0(w)            (0x0080 + 0x10 * (w))
#define VIDW_WHOLE_X(w)         (0x0130 + 8 * (w))
#define VIDW_WHOLE_Y(w)         (0x0134 + 8 * (w))
#define VIDOSD_A(w)             (0x0230 + 0x20 * (w))
#define VIDOSD_B(w)             (0x0234 + 0x20 * (w))
#define TRIGCON                 0x06B0
#define  TRIGCON_HWTRIGEN       (1u << 3)
#define  TRIGCON_ALLOW0         (1u << 4)       /* set: the HW trigger may start a frame; clear: masked */
#define DECON_UPDATE            0x0710
#define  DECON_UPDATE_REQ       (1u << 0)
#define DECON_CFRMID            0x0714
#define DECON_RRFRMID           0x0718

/* WINCHMAP0's field on DECON0 is the idma type (decon_common.h) */
#define CHAN_G0                 0
#define CHAN_G1                 1
#define CHAN_VG0                2
#define CHAN_VG1                3
#define CHAN_VGR0               4
#define CHAN_VGR1               5

#define VG_ENABLE               0x000
#define  VG_ENABLE_OP_STATUS    (1u << 2)
#define  VG_SFR_UPDATE_FORCE    (1u << 4)
#define VG_IRQ                  0x004
#define  VG_IRQ_DEADLOCK        (1u << 17)
#define  VG_IRQ_READ_SLAVE_ERR  (1u << 19)
#define VG_IN_CON               0x008
#define  VG_FORMAT_MASK         (31u << 11)
#define  VG_ROTATION_MASK       (7u << 8)
#define VG_OUT_CON              0x00C
#define  VG_FRAME_ALPHA         (0xFFu << 24)
#define VG_SRC_SIZE             0x010
#define VG_SRC_OFFSET           0x014
#define VG_IMG_SIZE             0x018
#define VG_SCALED_SIZE          0x02C
#define VG_H_RATIO              0x044
#define VG_V_RATIO              0x048
#define VG_QOS_LUT0             0x060
#define VG_QOS_LUT1             0x064
#define VG_BASE_Y0              0x074
#define VG_BASE_CB0             0x094
#define VG_V_COEF(n, s, x)      (0x200 + 4 * (n) + 0x24 * (s) + 0x200 * (x))
#define VG_H_COEF(n, s, x)      (0x290 + 4 * (n) + 0x24 * (s) + 0x200 * (x))
#define VG_POSITIONS            0x5B0           /* YH, YV, CH, CV, then the odd frame's four at +0x10 */
#define VG_SMART_PIXELS         0xA48
#define VG_GATING               0xA54

static const uint64_t vpp_pa[4] = { EXYNOS_VPP_VG0_PA, EXYNOS_VPP_VG1_PA, EXYNOS_VPP_VGR0_PA, EXYNOS_VPP_VGR1_PA };
static const char *const vpp_name[4] = { "VG0", "VG1", "VGR0", "VGR1" };

/* the video region's layout (see the header): three scan-out buffers, then the pool */
#define SCAN_PA                 (EXYNOS_7420_MEM_VIDEO_PA + 0x2200000ULL)  /* 0xE3C00000: the boot framebuffer's 0xE10000 rounded up past 32 MB */
#define SCAN_END                (EXYNOS_7420_MEM_VIDEO_PA + EXYNOS_7420_MEM_VIDEO_SIZE)
#define POOL_PA                 (SCAN_PA + 0x2A30000ULL)                  /* after three buffers of 0xE10000 */
#define SCAN_SLOT               (12ULL << 20)
static const uint64_t scan_slots[] = {
	POOL_PA, POOL_PA + SCAN_SLOT, POOL_PA + 2 * SCAN_SLOT, POOL_PA + 3 * SCAN_SLOT,
};
#define SCAN_SLOTS              ((unsigned)(sizeof(scan_slots) / sizeof(scan_slots[0])))
_Static_assert(POOL_PA + 4 * SCAN_SLOT <= EXYNOS_7420_MEM_VIDEO_PA + EXYNOS_7420_MEM_VIDEO_SIZE,
    "exynos7420_decon: every pool slot inside the video region");
_Static_assert(SCAN_PA + 3 * 0xE10000ULL <= POOL_PA, "exynos7420_decon: the scan-out buffers do not reach the pool");
static uint32_t pool_used;

static vm_offset_t decon;
static vm_offset_t vpp_map[4];
static int probed;                      /* 0 until probed; 1 if the DECON is as expected; -1 if not (nothing written) */
static unsigned win;                    /* the boot loader's window */
static unsigned boot_chan;              /* its WINCHMAP0 channel (the idma type) */
static uint32_t boot_base, boot_winchmap, boot_wincon;
static uint32_t panel_w, panel_h;       /* the boot window's size on the panel */
static int mode;                        /* 0 the boot loader's, 1 flips on its channel, 2 the VPP scaler */
static int vpp_id;                      /* the VPP mode 2 (or a VPP boot window in mode 1) reads through, -1: a DMA channel */
static unsigned flipped_chan;           /* the channel mode 2 moved the window to (boot_chan when it did not move it) */
static uint64_t buffers[4];
static unsigned nbuffers;
static uint32_t scan_rowbytes, shown_rowbytes;

static inline uint32_t rd(vm_offset_t base, uint32_t off) { return *(volatile uint32_t *)(base + off); }
static inline void wr(vm_offset_t base, uint32_t off, uint32_t v) { *(volatile uint32_t *)(base + off) = v; }
static inline void wrm(vm_offset_t base, uint32_t off, uint32_t v, uint32_t mask)
{
	wr(base, off, (rd(base, off) & ~mask) | (v & mask));
}
static inline unsigned chan_of(unsigned w) { return (rd(decon, WINCHMAP0) >> (4 * w)) & 7u; }

/* the VPP block `id`, mapped on first use (0 when it does not map: its power domain may be off) */
static vm_offset_t
vpp_of(int id)
{
	if (id < 0 || id > 3) {
		return 0;
	}
	if (vpp_map[id] == 0) {
		vpp_map[id] = ml_io_map((vm_offset_t)vpp_pa[id], 0x1000);
	}
	return vpp_map[id];
}

/* the shadow update taken (DECON_UPDATE's request bit clear); up to `ms` milliseconds */
static int
wait_taken(unsigned ms)
{
	for (unsigned i = 0; i <= ms; i++) {
		if ((rd(decon, DECON_UPDATE) & DECON_UPDATE_REQ) == 0) {
			return 0;
		}
		if (i < ms) {
			IOSleep(1);
		}
	}
	return -1;
}

/* mask the HW trigger, write under the window's shadow protection, update, unmask: then `body` runs protected */
static void
trig_mask(void)
{
	wrm(decon, TRIGCON, 0, TRIGCON_ALLOW0);
}

static void
trig_unmask(void)
{
	wrm(decon, TRIGCON, ~0u, TRIGCON_ALLOW0);
}

static void
update_request(void)
{
	__asm__ volatile ("dsb sy" ::: "memory");
	wrm(decon, DECON_UPDATE, ~0u, DECON_UPDATE_REQ);
	trig_unmask();
}

/* show `phys` from the next refresh on, on the channel `mode` uses; the caller has waited for any earlier update */
static int
flip_to(uint32_t phys)
{
	vm_offset_t v;

	if (mode == 0) {
		return -1;
	}
	trig_mask();
	wrm(decon, SHADOWCON, ~0u, WIN_PROTECT(win));
	if (vpp_id >= 0) {
		v = vpp_of(vpp_id);
		if (v == 0) {
			wrm(decon, SHADOWCON, 0, WIN_PROTECT(win));
			trig_unmask();
			return -1;
		}
		wr(v, VG_BASE_Y0, phys);
		wrm(v, VG_ENABLE, ~0u, VG_SFR_UPDATE_FORCE);
	} else {
		wr(decon, VIDW_ADD0(win), phys);
	}
	wrm(decon, SHADOWCON, 0, WIN_PROTECT(win));
	update_request();
	return 0;
}

static void
dump_vpp(const char *what, int id)
{
	vm_offset_t v = vpp_of(id);

	if (v == 0) {
		say("exynos7420_decon: %s %s at %#llx: cannot map\n", what, vpp_name[id], vpp_pa[id]);
		return;
	}
	say("exynos7420_decon: %s %s: enable %x irq %x in %x out %x src %x offset %x img %x scaled %x ratio %x/%x "
	    "base-y0 %08x base-cb0 %08x gating %x\n", what, vpp_name[id], rd(v, VG_ENABLE), rd(v, VG_IRQ),
	    rd(v, VG_IN_CON), rd(v, VG_OUT_CON), rd(v, VG_SRC_SIZE), rd(v, VG_SRC_OFFSET), rd(v, VG_IMG_SIZE),
	    rd(v, VG_SCALED_SIZE), rd(v, VG_H_RATIO), rd(v, VG_V_RATIO), rd(v, VG_BASE_Y0), rd(v, VG_BASE_CB0),
	    rd(v, VG_GATING));
}

/*
 * Is the display what this file expects: DECON0 in MIPI command mode and running, HW trigger on, and a window
 * reading the boot framebuffer at the given size, on a DMA channel or a VG VPP. Reads only. 0 if it is.
 */
int
hakios_scanout_probe(uint64_t fb_phys, uint32_t width, uint32_t height, uint32_t rowbytes)
{
	uint32_t vidcon0, vidoutcon0, trigcon, winchmap0;
	unsigned found = 0, found_win = 0, found_chan = 0;
	uint32_t found_base = 0;

	if (!HAKIOS_SOC_HAS(DECON_PA)) {
		return -1;
	}
	if (probed != 0) {
		return probed > 0 ? 0 : -1;
	}
	probed = -1;
	vpp_id = -1;
	if ((fb_phys >> 32) != 0 || width == 0 || height == 0 || rowbytes != width * 4) {
		say("exynos7420_decon: the boot framebuffer is at %#llx, %ux%u, %u bytes a row: not a packed 32-bit "
		    "framebuffer the DECON can read: it is left alone\n", fb_phys, width, height, rowbytes);
		return -1;
	}
	decon = ml_io_map(DECON_PA, DECON_SIZE);
	if (decon == 0) {
		say("exynos7420_decon: cannot map DECON0 at %#llx\n", (uint64_t)DECON_PA);
		return -1;
	}
	vidcon0 = rd(decon, VIDCON0);
	vidoutcon0 = rd(decon, VIDOUTCON0);
	trigcon = rd(decon, TRIGCON);
	winchmap0 = rd(decon, WINCHMAP0);
	say("exynos7420_decon: DECON0: VIDCON0 %x (ENVID %s, shadow %s, stop %s), VIDOUTCON0 %x (%s mode, LCD %s), "
	    "TRIGCON %x (HW trigger %s, allowed %s, auto-mask %s), WINCHMAP0 %x, DECON_UPDATE %x, frame ids "
	    "CFRMID %u RRFRMID %u, shadowcon %x\n", vidcon0,
	    (vidcon0 & VIDCON0_ENVID) ? "on" : "off", (vidcon0 & VIDCON0_ENVID_F) ? "on" : "off",
	    (vidcon0 & (1u << 2)) ? "stopped" : "running", vidoutcon0,
	    (vidoutcon0 & VIDOUTCON0_I80IF) ? "command" : "video", (vidoutcon0 & VIDOUTCON0_LCD_ON) ? "on" : "off",
	    trigcon, (trigcon & TRIGCON_HWTRIGEN) ? "on" : "off", (trigcon & TRIGCON_ALLOW0) ? "yes" : "masked",
	    (trigcon & (1u << 6)) ? "on" : "off", winchmap0, rd(decon, DECON_UPDATE),
	    rd(decon, DECON_CFRMID), rd(decon, DECON_RRFRMID), rd(decon, SHADOWCON));
	for (unsigned w = 0; w < WINDOWS; w++) {
		uint32_t wincon = rd(decon, WINCON(w)), a = rd(decon, VIDOSD_A(w)), b = rd(decon, VIDOSD_B(w));
		unsigned chan = (winchmap0 >> (4 * w)) & 7u;
		uint32_t addr = 0;
		const char *via = chan <= CHAN_VG1 ? (chan <= CHAN_G1 ? "DMA" : "VPP") : "other";

		if (chan <= CHAN_G1) {
			addr = rd(decon, VIDW_ADD0(w));
		} else if (chan == CHAN_VG0 || chan == CHAN_VG1) {
			vm_offset_t v = vpp_of((int)chan - CHAN_VG0);

			addr = v != 0 ? rd(v, VG_BASE_Y0) : 0;
		}
		say("exynos7420_decon: window %u: WINCON %x (%s, format %u), channel %u (%s), buffer %08x, OSD %x to %x, "
		    "whole %ux%u\n", w, wincon, (wincon & WINCON_ENWIN) ? "on" : "off",
		    (wincon & WINCON_BPPMODE) >> 2, chan, via, addr, a, b,
		    rd(decon, VIDW_WHOLE_X(w)), rd(decon, VIDW_WHOLE_Y(w)));
		if ((wincon & WINCON_ENWIN) && addr == (uint32_t)fb_phys && chan <= CHAN_VG1) {
			found++;
			found_win = w;
			found_chan = chan;
			found_base = addr;
		}
	}
	if (found != 1) {
		say("exynos7420_decon: %u windows read the boot framebuffer (expected one): the DECON is left alone\n", found);
		return -1;
	}
	{
		uint32_t a = rd(decon, VIDOSD_A(found_win)), b = rd(decon, VIDOSD_B(found_win));
		uint32_t wpx = ((b >> 13) - (a >> 13)) + 1, hpx = ((b & 0x1fff) - (a & 0x1fff)) + 1;

		if (wpx != width || hpx != height) {
			say("exynos7420_decon: window %u covers %ux%u, not the boot framebuffer's %ux%u: left alone\n",
			    found_win, wpx, hpx, width, height);
			return -1;
		}
		panel_w = wpx;
		panel_h = hpx;
	}
	if (!(vidoutcon0 & VIDOUTCON0_I80IF) || !(vidoutcon0 & VIDOUTCON0_LCD_ON) ||
	    !(vidcon0 & VIDCON0_ENVID)) {
		say("exynos7420_decon: the DECON is not running in MIPI command mode (VIDOUTCON0 %x, VIDCON0 %x): left alone\n",
		    vidoutcon0, vidcon0);
		return -1;
	}
	if (!(trigcon & TRIGCON_HWTRIGEN)) {
		say("exynos7420_decon: the HW trigger is off (TRIGCON %x): flips cannot be timed to a frame: left alone\n",
		    trigcon);
		return -1;
	}
	win = found_win;
	boot_chan = found_chan;
	boot_base = found_base;
	boot_winchmap = winchmap0;
	boot_wincon = rd(decon, WINCON(win));
	flipped_chan = boot_chan;
	if (boot_chan == CHAN_VG0 || boot_chan == CHAN_VG1) {
		vpp_id = (int)boot_chan - CHAN_VG0;
		dump_vpp("the boot loader's window is on", vpp_id);
	}
	probed = 1;
	say("exynos7420_decon: probe: as expected (window %u on channel %u reading the boot framebuffer %08x, "
	    "%ux%u, command mode, HW trigger on)\n", win, boot_chan, boot_base, panel_w, panel_h);
	say("exynos7420_decon: memory: scan-out buffers %#llx-%#llx, fb_zc's pool four slots of 12 MB at %#llx %#llx "
	    "%#llx %#llx (all inside the video region %#llx-%#llx)\n", SCAN_PA, SCAN_END - 1,
	    (uint64_t)scan_slots[0], (uint64_t)scan_slots[1], (uint64_t)scan_slots[2], (uint64_t)scan_slots[3],
	    (uint64_t)EXYNOS_7420_MEM_VIDEO_PA, (uint64_t)SCAN_END - 1);
	return 0;
}

int
hakios_scanout_memory(uint64_t bytes, unsigned count, uint64_t *phys)
{
	uint64_t step = (bytes + 0xFFFFULL) & ~0xFFFFULL;

	if (probed <= 0) {
		say("exynos7420_decon: memory: not the Galaxy S6's DECON as expected: no buffers of its own\n");
		return -1;
	}
	if ((bytes & 3) || SCAN_PA + step * count > POOL_PA) {
		say("exynos7420_decon: memory: %u buffers of %llu bytes do not fit before the pool at %#llx\n", count,
		    bytes, (uint64_t)POOL_PA);
		return -1;
	}
	for (unsigned k = 0; k < count; k++) {
		phys[k] = SCAN_PA + step * k;
	}
	say("exynos7420_decon: memory: %u buffers of %llu bytes at %#llx to %#llx\n", count, bytes,
	    (uint64_t)SCAN_PA, (uint64_t)SCAN_PA + step * count);
	return 0;
}

static unsigned
scan_slot_of(uint64_t phys)
{
	for (unsigned k = 0; k < SCAN_SLOTS; k++) {
		if (phys >= scan_slots[k] && phys < scan_slots[k] + SCAN_SLOT) {
			return k;
		}
	}
	return SCAN_SLOTS;
}

int
hakios_scanout_carve(uint64_t bytes, uint64_t *phys)
{
	if (probed <= 0 || bytes == 0 || bytes > SCAN_SLOT) {
		return -1;
	}
	for (unsigned k = 0; k < SCAN_SLOTS; k++) {
		uint32_t used = __atomic_load_n(&pool_used, __ATOMIC_RELAXED);

		while ((used & (1u << k)) == 0) {
			if (__atomic_compare_exchange_n(&pool_used, &used, used | (1u << k), 0, __ATOMIC_SEQ_CST,
			    __ATOMIC_SEQ_CST)) {
				*phys = scan_slots[k];
				return 0;
			}
		}
	}
	return -1;
}

void
hakios_scanout_uncarve(uint64_t phys)
{
	if (hakios_scanout_carved(phys)) {
		unsigned k = scan_slot_of(phys);

		__atomic_fetch_and(&pool_used, ~(1u << k), __ATOMIC_SEQ_CST);
	}
}

int
hakios_scanout_carved(uint64_t phys)
{
	return probed > 0 && scan_slot_of(phys) < SCAN_SLOTS;
}

uint32_t
hakios_scanout_refreshes(void)
{
	return probed > 0 ? rd(decon, DECON_CFRMID) : 0;
}

int
hakios_scanout_latched(void)
{
	return probed > 0 && (rd(decon, DECON_UPDATE) & DECON_UPDATE_REQ) == 0;
}

int
hakios_scanout_flip(unsigned index)
{
	if (mode == 0 || index >= nbuffers) {
		return -1;
	}
	if (mode == 2 && shown_rowbytes != scan_rowbytes) {
		vm_offset_t v = vpp_of(vpp_id);

		if (v == 0) {
			return -1;
		}
		wr(v, VG_SRC_SIZE, (rd(v, VG_SRC_SIZE) & 0xffff0000u) | (scan_rowbytes / 4));
		shown_rowbytes = scan_rowbytes;
	}
	return flip_to((uint32_t)buffers[index]);
}

int
hakios_scanout_show(uint64_t phys, uint32_t rowbytes)
{
	vm_offset_t v;

	if (mode != 2 || vpp_id < 0 || (phys & 0xff) || (rowbytes & 3) || !hakios_scanout_carved(phys)) {
		return -1;
	}
	v = vpp_of(vpp_id);
	if (v == 0 || rowbytes / 4 < (rd(v, VG_IMG_SIZE) & 0x1fff)) {
		return -1;
	}
	if (rowbytes != shown_rowbytes) {
		wr(v, VG_SRC_SIZE, (rd(v, VG_SRC_SIZE) & 0xffff0000u) | (rowbytes / 4));
		shown_rowbytes = rowbytes;
	}
	return flip_to((uint32_t)phys);
}

int
hakios_scanout_planes(uint64_t upper __unused, uint32_t upper_rowbytes __unused, uint64_t lower __unused,
    uint32_t lower_rowbytes __unused, uint32_t x __unused, uint32_t y __unused, uint32_t w __unused,
    uint32_t h __unused)
{
	static bool said;

	if (!said) {
		said = true;
		say("exynos7420_decon: fb_planes: not done on the Galaxy S6: the layers are blended on the processor\n");
	}
	return -1;
}

/* Catmull-Rom's weight of the pixel `k` (-1..2) for a point `t`/16 past pixel 0, in 1/512 (as in hakios.exynos_dpu.c) */
static int
cubic(int k, int t)
{
	int x = k * 16 - t, a = x < 0 ? -x : x;
	int64_t w;

	if (a <= 16) {
		w = 3LL * a * a * a - 5LL * 16 * a * a + 2LL * 16 * 16 * 16;
	} else if (a < 32) {
		w = -1LL * a * a * a + 5LL * 16 * a * a - 8LL * 16 * 16 * a + 4LL * 16 * 16 * 16;
	} else {
		w = 0;
	}
	return (int)((w * 512 + (w >= 0 ? 4096 : -4096)) / 8192);
}

static void
coefficients(int16_t table[9][4])
{
	for (int t = 0; t < 9; t++) {
		int sum = 0;

		for (int k = 0; k < 4; k++) {
			table[t][k] = (int16_t)cubic(k - 1, t);
			sum += table[t][k];
		}
		table[t][t < 8 ? 1 : 2] += (int16_t)(512 - sum);
	}
}

static void
setup_taps(vm_offset_t v)
{
	int16_t c[9][4];

	coefficients(c);
	for (unsigned x = 0; x < 2; x++) {
		for (unsigned n = 0; n < 9; n++) {
			for (unsigned s = 0; s < 8; s++) {
				int val = s >= 2 && s <= 5 ? c[n][s - 2] : 0;

				wr(v, VG_H_COEF(n, s, x), (uint32_t)val & 0x7ff);
			}
			for (unsigned s = 0; s < 4; s++) {
				wr(v, VG_V_COEF(n, s, x), (uint32_t)c[n][s] & 0x7ff);
			}
		}
	}
}

/* the boot window's pixel format to the VPP's image format (bits 11-15 of VG_IN_CON) */
static uint32_t
vg_format_of(uint32_t wincon)
{
	static const uint8_t from_bppmode[9] = { 0, 1, 2, 3, 4, 5, 6, 7, 8 };

	return (uint32_t)from_bppmode[(wincon & WINCON_BPPMODE) >> 2] << 11;
}

/*
 * VPP `id` set up to read `phys` (sw x sh, rowbytes a row, ARGB8888) and scale it to dw x dh, registers forced in.
 * 0 when the registers stuck and the block answers; -1 otherwise. The window is not touched here.
 */
static int
setup_vpp(int id, uint64_t phys, uint32_t sw, uint32_t sh, uint32_t rowbytes, uint32_t dw, uint32_t dh)
{
	vm_offset_t v = vpp_of(id);
	uint32_t format = vg_format_of(boot_wincon), in_con;

	if (v == 0) {
		say("exynos7420_decon: %s cannot be mapped: not taken\n", vpp_name[id]);
		return -1;
	}
	if (rd(v, VG_ENABLE) & VG_ENABLE_OP_STATUS) {
		say("exynos7420_decon: %s is busy (ENABLE %x): not taken\n", vpp_name[id], rd(v, VG_ENABLE));
		return -1;
	}
	dump_vpp("before,", id);
	in_con = (rd(v, VG_IN_CON) & ~(VG_FORMAT_MASK | VG_ROTATION_MASK | (1u << 4))) | format;
	wr(v, VG_IN_CON, in_con);
	wr(v, VG_SRC_SIZE, sh << 16 | (rowbytes / 4));
	wr(v, VG_SRC_OFFSET, 0);
	wr(v, VG_IMG_SIZE, sh << 16 | sw);
	wr(v, VG_SCALED_SIZE, dh << 16 | dw);
	wr(v, VG_H_RATIO, (uint32_t)(((uint64_t)sw << 20) / dw));
	wr(v, VG_V_RATIO, (uint32_t)(((uint64_t)sh << 20) / dh));
	for (unsigned k = 0; k < 8; k++) {
		wr(v, VG_POSITIONS + 4 * k, 0);		/* an integer source: no fraction (vpp_hw_set_in_size) */
	}
	setup_taps(v);
	wr(v, VG_OUT_CON, VG_FRAME_ALPHA);		/* colour type 601 wide (0) and the frame opaque */
	wr(v, VG_QOS_LUT0, 0x44444444u);
	wr(v, VG_QOS_LUT1, 0x44444444u);
	wr(v, VG_SMART_PIXELS, dw * dh);
	wr(v, VG_GATING, 0x3F);
	wr(v, VG_BASE_Y0, (uint32_t)phys);
	__asm__ volatile ("dsb sy" ::: "memory");
	wrm(v, VG_ENABLE, ~0u, VG_SFR_UPDATE_FORCE);
	dump_vpp("set up,", id);
	if ((rd(v, VG_IN_CON) & VG_FORMAT_MASK) != format || rd(v, VG_BASE_Y0) != (uint32_t)phys ||
	    rd(v, VG_IMG_SIZE) != (sh << 16 | sw)) {
		say("exynos7420_decon: %s did not take the setup (read back in %x, base %08x, img %x): its power domain "
		    "may be off: not taken\n", vpp_name[id], rd(v, VG_IN_CON), rd(v, VG_BASE_Y0), rd(v, VG_IMG_SIZE));
		return -1;
	}
	return 0;
}

/* back to the boot loader's channel, map and buffer */
void
hakios_scanout_detach(const char *why)
{
	vm_offset_t v;

	if (probed <= 0 || mode == 0) {
		return;
	}
	say("exynos7420_decon: back to the boot loader's window (%s)\n", why);
	trig_mask();
	wrm(decon, SHADOWCON, ~0u, WIN_PROTECT(win));
	if (flipped_chan != boot_chan) {
		wr(decon, WINCHMAP0, boot_winchmap);
	}
	if (boot_chan <= CHAN_G1) {
		wr(decon, VIDW_ADD0(win), boot_base);
	} else if ((v = vpp_of((int)boot_chan - CHAN_VG0)) != 0) {
		wr(v, VG_BASE_Y0, boot_base);
		wrm(v, VG_ENABLE, ~0u, VG_SFR_UPDATE_FORCE);
	}
	wrm(decon, SHADOWCON, 0, WIN_PROTECT(win));
	update_request();
	if (wait_taken(100) != 0) {
		say("exynos7420_decon: the DECON has not taken it after 100 ms (DECON_UPDATE %x)\n", rd(decon, DECON_UPDATE));
	}
	mode = 0;
	vpp_id = boot_chan >= CHAN_VG0 && boot_chan <= CHAN_VG1 ? (int)boot_chan - CHAN_VG0 : -1;
	flipped_chan = boot_chan;
}

/*
 * The display driver hands over its buffers and asks for mode 1 (flips on the boot loader's channel; buffers of the
 * panel's size) or 2 (the VPP scales). 0 if taken.
 */
int
hakios_scanout_attach(int want, const uint64_t *phys, unsigned count, uint32_t width, uint32_t height, uint32_t rowbytes,
    unsigned shown)
{
	int target_vpp;
	uint32_t frames_before, irq;

	say("exynos7420_decon: attach: %s asked for, %u buffers of %ux%u (%u bytes a row), the first at %#llx, %u drawn\n",
	    want == 2 ? "the VPP scaler (fb_dpp)" : want == 1 ? "flips (fb_flip)" : "nothing", count, width, height,
	    rowbytes, count ? phys[0] : 0, shown);
	if (probed <= 0 || mode != 0 || count < 2 || count > 4 || shown >= count) {
		say("exynos7420_decon: attach: refused (probe %d, mode %d, %u buffers, buffer %u drawn)\n", probed, mode,
		    count, shown);
		return -1;
	}
	for (unsigned k = 0; k < count; k++) {
		if (phys[k] >> 32 || (phys[k] & 0xff)) {
			say("exynos7420_decon: buffer %u at %#llx: the DECON and the VPP take 32-bit addresses (aligned): "
			    "not taken\n", k, phys[k]);
			return -1;
		}
		buffers[k] = phys[k];
	}
	nbuffers = count;
	if (want == 1) {
		if (width != panel_w || height != panel_h || rowbytes != panel_w * 4) {
			say("exynos7420_decon: flips need buffers like the boot one (%ux%u, %u bytes a row; given %u, %u, %u)\n",
			    panel_w, panel_h, panel_w * 4, width, height, rowbytes);
			nbuffers = 0;
			return -1;
		}
		mode = 1;
		say("exynos7420_decon: flips on channel %u between %u buffers (%#llx ...), each taken at a refresh\n",
		    boot_chan, count, (uint64_t)phys[0]);
		if (buffers[shown] != boot_base) {
			(void)flip_to((uint32_t)buffers[shown]);
		}
		return 0;
	}
	if (want != 2) {
		say("exynos7420_decon: attach: this mode is not taken: the boot loader's window and buffer stay\n");
		nbuffers = 0;
		return -1;
	}
	/* fb_dpp: the VPP scales. The channel: VG0, unless the boot window is on a VG already */
	target_vpp = boot_chan >= CHAN_VG0 && boot_chan <= CHAN_VG1 ? (int)boot_chan - CHAN_VG0 : CHAN_VG0;
	if (boot_chan >= CHAN_VGR0 || (rowbytes & 3) || rowbytes / 4 < width || width < 16 || height < 16 ||
	    width > 4096 || height > 4096 || width > 2 * panel_w || height > 2 * panel_h ||
	    panel_w > 4096 || panel_h > 4096 || panel_w > 8 * width || panel_h > 8 * height) {
		say("exynos7420_decon: the VPP cannot take %ux%u (%u bytes a row) to %ux%u from a boot window on "
		    "channel %u: not taken\n", width, height, rowbytes, panel_w, panel_h, boot_chan);
		nbuffers = 0;
		return -1;
	}
	if (wait_taken(0) != 0) {
		say("exynos7420_decon: a shadow update is still pending (DECON_UPDATE %x): not taken\n", rd(decon, DECON_UPDATE));
		nbuffers = 0;
		return -1;
	}
	if (setup_vpp(target_vpp, phys[shown], width, height, rowbytes, panel_w, panel_h) != 0) {
		nbuffers = 0;
		return -1;
	}
	frames_before = rd(decon, DECON_CFRMID);
	mode = 2;
	vpp_id = target_vpp;
	flipped_chan = (unsigned)(target_vpp + CHAN_VG0);
	trig_mask();
	wrm(decon, SHADOWCON, ~0u, WIN_PROTECT(win));
	if (flipped_chan != boot_chan) {
		wrm(decon, WINCHMAP0, flipped_chan << (4 * win), 7u << (4 * win));
	}
	wrm(decon, SHADOWCON, 0, WIN_PROTECT(win));
	update_request();
	if (wait_taken(100) != 0) {
		hakios_scanout_detach("the DECON did not take the window's new channel in 100 ms");
		nbuffers = 0;
		return -1;
	}
	/* some refreshes on the new channel, then the VPP's error bits */
	for (unsigned ms = 0; ms < 80; ms++) {
		IOSleep(1);
		if (rd(decon, DECON_CFRMID) - frames_before >= 3) {
			break;
		}
	}
	{
		vm_offset_t v = vpp_of(target_vpp);

		irq = v != 0 ? rd(v, VG_IRQ) : 0xdeadbeef;
		dump_vpp("after the switch,", target_vpp);
		say("exynos7420_decon: %s after %u CFRMEID ticks: IRQ %x (deadlock %s, read slave error %s)\n",
		    vpp_name[target_vpp], rd(decon, DECON_CFRMID) - frames_before, irq,
		    (irq & VG_IRQ_DEADLOCK) ? "set" : "clear", (irq & VG_IRQ_READ_SLAVE_ERR) ? "set" : "clear");
		if ((irq & (VG_IRQ_READ_SLAVE_ERR | VG_IRQ_DEADLOCK)) != 0) {
			hakios_scanout_detach("the VPP reports errors");
			nbuffers = 0;
			return -1;
		}
	}
	scan_rowbytes = shown_rowbytes = rowbytes;
	say("exynos7420_decon: %s scales %ux%u to the panel; flips between %u buffers\n", vpp_name[target_vpp], width,
	    height, count);
	return 0;
}
