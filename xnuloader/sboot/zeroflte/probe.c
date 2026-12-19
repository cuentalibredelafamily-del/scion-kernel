/* SPDX-License-Identifier: GPL-2.0-only
 * zeroflte stage-0 probe: paint the screen, print the S-Boot handoff on the
 * firmware framebuffer (0xe2a00000, uniLoader board-zeroflte.c), the DECON,
 * DSIM and VG0 registers as S-Boot left them, wait out the countdown (long
 * enough to photograph), then return so probe.S reboots normally. Ported
 * from ../probe.c (starlte); register lines are the additions.
 */
#include <stdint.h>
#include "../fdt.h"
#include "fbtext.h"

#define HOLD_S 120U
#define DECON0_PA 0x13930000UL
#define DSIM0_PA 0x13900000UL
#define VG0_PA 0x13E02000UL

static uint64_t counter(void)
{
    uint64_t value;
    __asm__ volatile("isb; mrs %0, cntpct_el0" : "=r" (value));
    return value;
}

void zero_probe_main(uintptr_t fdt, uint64_t el, uint64_t sctlr, uint64_t image)
{
    uint64_t midr, mpidr, mmfr0, pfr0, isar0, freq, start = 0, end = 0;
    uint32_t trig_before = zero_fb_enable();

    /* First sign of life even if the text below is wrong: a teal screen. */
    zero_fb_fill(0xff008080U);

    __asm__ volatile("mrs %0, midr_el1" : "=r" (midr));
    __asm__ volatile("mrs %0, mpidr_el1" : "=r" (mpidr));
    __asm__ volatile("mrs %0, id_aa64mmfr0_el1" : "=r" (mmfr0));
    __asm__ volatile("mrs %0, id_aa64pfr0_el1" : "=r" (pfr0));
    __asm__ volatile("mrs %0, id_aa64isar0_el1" : "=r" (isar0));
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r" (freq));

    unsigned row = 0;
    zero_fb_text(row++, "ZEROFLTE XNU PROBE 1");
    zero_fb_hex(row++, "EL", el >> 2);
    zero_fb_hex(row++, "SCTLR", sctlr);
    zero_fb_hex(row++, "FDT", fdt);
    zero_fb_hex(row++, "IMAGE", image);
    zero_fb_hex(row++, "MIDR", midr);
    zero_fb_hex(row++, "MPIDR", mpidr);
    zero_fb_hex(row++, "MMFR0", mmfr0);
    zero_fb_hex(row++, "PFR0", pfr0);
    zero_fb_hex(row++, "ISAR0", isar0);
    zero_fb_hex(row++, "CNTFRQ", freq);
    zero_fb_hex(row++, "TRIG", trig_before);
    {
        volatile uint32_t *decon = (volatile uint32_t *)DECON0_PA;
        volatile uint32_t *dsim = (volatile uint32_t *)DSIM0_PA;
        volatile uint32_t *vg0 = (volatile uint32_t *)VG0_PA;
        unsigned on = 0;

        zero_fb_hex(row++, "VIDCON0", decon[0x0000 / 4]);
        zero_fb_hex(row++, "VIDOUT0", decon[0x0004 / 4]);
        zero_fb_hex(row++, "TRIGCON", decon[0x06B0 / 4]);
        zero_fb_hex(row++, "WINCHMAP", decon[0x0040 / 4]);
        zero_fb_hex(row++, "DECONUPD", decon[0x0710 / 4]);
        zero_fb_hex(row++, "CFRMEID", decon[0x0714 / 4]);
        zero_fb_hex(row++, "RRFRMEID", decon[0x0718 / 4]);
        for (unsigned w = 0; w < 7; w++) {
            uint32_t wincon = decon[(0x0050 + 4 * w) / 4];

            if (wincon & 1U) {
                on++;
                /* (a switch, not a table: a pointer table would need absolute relocations) */
                switch (w) {
                case 0: zero_fb_hex(row++, "WINCON0", wincon); zero_fb_hex(row++, "WINADD0", decon[(0x0080 + 0x10 * w) / 4]); break;
                case 1: zero_fb_hex(row++, "WINCON1", wincon); zero_fb_hex(row++, "WINADD1", decon[(0x0080 + 0x10 * w) / 4]); break;
                case 2: zero_fb_hex(row++, "WINCON2", wincon); zero_fb_hex(row++, "WINADD2", decon[(0x0080 + 0x10 * w) / 4]); break;
                case 3: zero_fb_hex(row++, "WINCON3", wincon); zero_fb_hex(row++, "WINADD3", decon[(0x0080 + 0x10 * w) / 4]); break;
                case 4: zero_fb_hex(row++, "WINCON4", wincon); zero_fb_hex(row++, "WINADD4", decon[(0x0080 + 0x10 * w) / 4]); break;
                case 5: zero_fb_hex(row++, "WINCON5", wincon); zero_fb_hex(row++, "WINADD5", decon[(0x0080 + 0x10 * w) / 4]); break;
                default: zero_fb_hex(row++, "WINCON6", wincon); zero_fb_hex(row++, "WINADD6", decon[(0x0080 + 0x10 * w) / 4]); break;
                }
            }
        }
        if (!on)
            zero_fb_text(row++, "NO WINDOWS ON");
        zero_fb_hex(row++, "DSIMSTAT", dsim[0x0004 / 4]);
        zero_fb_hex(row++, "DSIMCONF", dsim[0x0018 / 4]);
        zero_fb_hex(row++, "DSIMINT", dsim[0x0034 / 4]);
        zero_fb_hex(row++, "VGENABLE", vg0[0x0000 / 4]);
        zero_fb_hex(row++, "VGINCON", vg0[0x0008 / 4]);
        zero_fb_hex(row++, "VGSRCSZ", vg0[0x0010 / 4]);
        zero_fb_hex(row++, "VGIMGSZ", vg0[0x0018 / 4]);
        zero_fb_hex(row++, "VGBASEY0", vg0[0x0074 / 4]);
    }
    if (fdt && !(fdt & 7) && fdt_chosen_u64(fdt, "linux,initrd-start", &start) &&
        fdt_chosen_u64(fdt, "linux,initrd-end", &end)) {
        zero_fb_hex(row++, "INITRD", start);
        zero_fb_hex(row++, "INITRD END", end);
    } else {
        zero_fb_text(row++, "INITRD ?");
    }
    /* MMFR0[23:20] TGran16: 0 means no 16 KiB pages (needs the 4 KiB XNU). */
    zero_fb_text(row++, ((mmfr0 >> 20) & 15U) ? "16K PAGES: YES" : "16K PAGES: NO");

    if (!freq)
        freq = 24000000U;    /* Exynos 7420 MCT counter, 24 MHz (the DT's timer) */
    uint64_t t0 = counter();
    unsigned shown = ~0U;
    for (;;) {
        uint64_t elapsed = (counter() - t0) / freq;
        if (elapsed >= HOLD_S)
            return;
        unsigned left = HOLD_S - (unsigned)elapsed;
        if (left != shown) {
            char line[] = "REBOOT IN 000 S";
            line[10] = (char)('0' + left / 100);
            line[11] = (char)('0' + (left / 10) % 10);
            line[12] = (char)('0' + left % 10);
            zero_fb_text(row + 1, line);
            shown = left;
        }
    }
}
