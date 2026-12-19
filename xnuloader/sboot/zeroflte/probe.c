/* SPDX-License-Identifier: GPL-2.0-only
 * zeroflte stage-0 probe: paint the screen, print the S-Boot handoff on the
 * firmware framebuffer (0xe2a00000, uniLoader board-zeroflte.c), wait out the
 * countdown, then return so probe.S halts. Ported from ../probe.c (starlte).
 */
#include <stdint.h>
#include "../fdt.h"
#include "fbtext.h"

#define HOLD_S 45U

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
            char line[] = "HOLD 45 S - FORCE OFF OK";
            line[5] = (char)('0' + left / 10);
            line[6] = (char)('0' + left % 10);
            zero_fb_text(row + 1, line);
            shown = left;
        }
    }
}
