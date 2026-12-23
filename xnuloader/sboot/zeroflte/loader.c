/* SPDX-License-Identifier: GPL-2.0-only
 * zeroflte (SM-G920F, Exynos 7420) minimal S-Boot loader for SWEETXNU v1.
 *
 * It finds a SWEETXNU payload appended to this boot image (or in S-Boot's
 * initrd), copies its segments and ADT into the payload's own DRAM window,
 * builds Apple boot_args at phys_base, records a small log at 0xC0100000, and
 * returns the kernel entry PA. loader.S enters it with x0 = boot_args PA and
 * MMU/caches off (S-Boot state).
 *
 * No storage, no USB, no menu, no MMU changes. On failure it prints the reason
 * and returns 0 so loader.S reboots normally through the PMU. Entering by
 * `adb reboot recovery` is safe with this loader: loader.S consumes the
 * PMU INFORM3 boot-mode request at entry (rewrites it to normal boot), so
 * no later reset -- failure, XNU hang, force-off -- loops back here.
 *
 * Scratch layout in DRAM (payload window is 0x40000000..0xC0000000, set by
 * the ADT's dram-base/dram-size; video carve starts at 0xE2A00000):
 *   0xC0000000..0xC0100000  /pram panic log (ADT node, kernel-owned)
 *   0xC0100000              this loader's log page (must stay outside the
 *                           payload window, or the overlap check below --
 *                           rightly -- refuses the payload)
 */
#include <stdint.h>
#include "fbtext.h"
#include "fdt.h"

#define LOG_BASE       0xC0100000UL /* 7420 DRAM scratch log, above the payload window */
#define PRAM_BASE      0xC0000000UL /* ADT /pram panic log; keep out of the window too */
#define PRAM_END       (PRAM_BASE + 0x100000UL)
/* Rescue-core cancel flag (loader.S rescue_entry polls it, caches off,
 * so writers here must clean it to DRAM -- zero_diag_c does). */
#define RESCUE_FLAG_ADDR (LOG_BASE + 0x800UL)
#define RESCUE_MPIDR     0x103ULL   /* fourth Cortex-A53 (exynos7420.dtsi cpu@103): the kernel starts cores from 0x100 up */
#define PSCI_CPU_ON_64   0xC4000003ULL
#define PSCI_CPU_ON_32   0x84000003ULL
#define PSCI_VERSION     0x84000000ULL

/* Attempt marker at LOG_BASE+0xF00: loader.S writes it right before the
 * jump and, on the next entry with it still set, reboots to the system
 * instead of trying the kernel again (the firmware can turn a reset back
 * into a recovery entry, so INFORM3 alone is not enough). */
#define ATTEMPT_MAGIC    0x504d5441544c465aULL /* "ZFLTATMP" */
#define ATTEMPT_MARK     ((volatile uint64_t *)(LOG_BASE + 0xF00UL))
#define PREV_MARK        ((volatile uint64_t *)(LOG_BASE + 0xF10UL))
#define DRAM_LOW       0x40000000UL
#define DRAM_END       0xFE800000UL /* conservative end below the video reserved-memory */
#define PAGE_SIZE      4096UL
#define BOOT_LINE_LENGTH 608
#define LOG_WORDS      20

/* Samsung 7420 framebuffer as left by S-Boot/UniLoader (probe-verified). */
#define FB_BASE ((volatile uint32_t *)ZERO_FB_BASE)
#define FB_W    ZERO_FB_WIDTH
#define FB_H    ZERO_FB_HEIGHT
#define FB_STRIDE 5760U

/* DECON trigger (kept; probe verified S-Boot left it armed). */
#define DECON_F_TRIG   (*(volatile uint32_t *)0x139306B0UL)
#define DECON_TRIG_VAL 0x00002058U

struct payload_seg {
    uint64_t vmaddr, vmsize, file_off, file_size;
};
struct payload {
    char magic[8];
    uint32_t version, nsegs;
    uint64_t virt_base, entry_va, adt_off, adt_size, kernel_end;
    uint64_t phys_base, mem_size;
    char cmdline[BOOT_LINE_LENGTH];
    struct payload_seg segs[];
};
struct boot_video {
    uint64_t v_baseAddr, v_display, v_rowBytes, v_width, v_height, v_depth;
};
struct boot_args {
    uint16_t Revision, Version;
    uint64_t virtBase, physBase, memSize, topOfKernelData;
    struct boot_video Video;
    uint32_t machineType;
    uint64_t deviceTreeP;
    uint32_t deviceTreeLength;
    char CommandLine[BOOT_LINE_LENGTH];
    uint64_t bootFlags, memSizeActual;
};

_Static_assert(__builtin_offsetof(struct payload, segs) == 0x2a8, "payload layout");
_Static_assert(__builtin_offsetof(struct boot_args, CommandLine) == 108, "boot_args layout");
_Static_assert(sizeof(struct boot_args) == 736, "boot_args size");

#define LOGP ((volatile uint64_t *)LOG_BASE)

static void log_set(uint32_t idx, uint64_t v)
{
    if (idx < LOG_WORDS)
        LOGP[idx] = v;
}


static uintptr_t align_page(uintptr_t v) { return (v + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1); }

static int magic_ok(const char *v)
{
    const char *want = "SWEETXNU";
    for (unsigned i = 0; i < 8; ++i)
        if (v[i] != want[i])
            return 0;
    return 1;
}

static void zero_bytes(uintptr_t dst, uint64_t size)
{
    uint64_t i = 0;
    if (!(dst & 7))
        for (; i + 8 <= size; i += 8)
            *(volatile uint64_t *)(dst + i) = 0;
    for (; i < size; ++i)
        *(volatile uint8_t *)(dst + i) = 0;
}

static void copy_bytes(uintptr_t dst, uintptr_t src, uint64_t size)
{
    uint64_t i = 0;
    if (!((dst | src) & 7))
        for (; i + 8 <= size; i += 8)
            *(volatile uint64_t *)(dst + i) = *(volatile const uint64_t *)(src + i);
    for (; i < size; ++i)
        *(volatile uint8_t *)(dst + i) = *(volatile const uint8_t *)(src + i);
}

static void clean_bytes(uintptr_t start, uintptr_t end)
{
    uint64_t sctlr;
    __asm__ volatile("mrs %0, sctlr_el1" : "=r" (sctlr));
    if (!(sctlr & 1)) {
        /* MMU off (S-Boot state): accesses are non-cacheable; no clean needed. */
        __asm__ volatile("dsb sy" : : : "memory");
        return;
    }
    uint64_t ctr;
    __asm__ volatile("mrs %0, CTR_EL0" : "=r" (ctr));
    uintptr_t line = 4UL << ((ctr >> 16) & 0xf);
    for (uintptr_t p = start & ~(line - 1); p < end; p += line)
        __asm__ volatile("dc cvac, %0" : : "r" (p) : "memory");
    __asm__ volatile("dsb sy" : : : "memory");
}

static uint64_t counter(void)
{
    uint64_t v;
    __asm__ volatile("isb; mrs %0, cntpct_el0" : "=r" (v));
    return v;
}
static uint64_t freq_hz(void)
{
    uint64_t v;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r" (v));
    return v;
}
static void wait_s(unsigned s)
{
    uint64_t f = freq_hz();
    uint64_t t = counter() + (f ? (uint64_t)s * f : (uint64_t)s * 24000000UL);
    while (counter() < t)
        __asm__ volatile("yield");
}

static void fail(unsigned row, const char *msg, uint64_t code)
{
    zero_fb_text(row, msg);
    zero_fb_hex(row + 1, "CODE", code);
    zero_fb_text(row + 3, "PMU REBOOT IN 60 S - PHOTO ME");
    log_set(10, 0xff);
    log_set(11, code);
    wait_s(60); /* diagnostic: long enough to photograph the reason */
}

static const char *payload_bad(const struct payload *p, uint64_t length)
{
    if (length < sizeof(*p) || !magic_ok(p->magic) || p->version != 1 ||
        !p->nsegs || p->nsegs > 32 ||
        __builtin_offsetof(struct payload, segs) + p->nsegs * sizeof(struct payload_seg) > length ||
        p->adt_off > length || p->adt_size > length - p->adt_off)
        return "BAD SWEETXNU PAYLOAD";
    if (p->phys_base < DRAM_LOW || p->phys_base >= DRAM_END ||
        !p->mem_size || p->mem_size > DRAM_END - p->phys_base ||
        p->entry_va < p->virt_base || p->kernel_end < p->virt_base)
        return "PAYLOAD RAM OUTSIDE WINDOW";
    return 0;
}

extern char _start[], _image_end[];

static int find_payload(uintptr_t fdt, uintptr_t *rs_out, uintptr_t *re_out)
{
    uint64_t image_size = *(volatile uint64_t *)(uintptr_t)(_start + 16);
    uintptr_t rs = (uintptr_t)_image_end;
    uintptr_t re = (uintptr_t)_start + image_size;

    if (re > rs && magic_ok((const char *)rs)) {
        *rs_out = rs; *re_out = re; return 0;
    }
    /* Fallback: S-Boot initrd (the appended payload some images place there). */
    {
        uint64_t s, e;
        if (fdt && !(fdt & 7) && fdt_chosen_u64(fdt, "linux,initrd-start", &s) &&
            fdt_chosen_u64(fdt, "linux,initrd-end", &e) && e > s && s >= DRAM_LOW &&
            e <= DRAM_END && magic_ok((const char *)(uintptr_t)s)) {
            *rs_out = (uintptr_t)s; *re_out = (uintptr_t)e; return 0;
        }
    }
    return -1;
}

static int overlaps(uint64_t a0, uint64_t a1, uint64_t b0, uint64_t b1)
{
    return a0 < b1 && b0 < a1;
}

/*
 * Return-from-kernel diagnostic (osfmk/arm64/loader_return.c): patched
 * into the copied kernel before the jump, the slot
 * { "XNULDRST", stub PA, checkpoint, PA-VA } lets an early exception
 * (reason 1), a LOADER_CHECKPOINT stop (reason 2), a panic/orderly
 * return (reason 0) or `loader_return_after=N` hand the kernel log back
 * to diag_trampoline (loader.S) instead of spinning invisibly.
 * DIAG_CHECKPOINT stops at that start.s checkpoint: diagnostic
 * bisection (5 = after MMU enable, 4 = before it, 3 = after bootstrap
 * tables, 2/1 = start_first_cpu entry), set 0 to disable.
 */
#define DIAG_CHECKPOINT 0ULL
extern char diag_trampoline[];
/* diag_from=<hex> in the payload's command line: byte offset of the kernel log
 * to dump from (paging through it without a kernel rebuild); ~0: the first
 * "ufs: own:" line. */
static uint64_t zero_diag_from = ~0ULL;

static uint64_t patch_stub_slot(uint64_t win_lo, uint64_t win_hi, uint64_t stub_pa, uint64_t slide)
{
    for (uint64_t a = win_lo; a + 32 <= win_hi; a += 8) {
        volatile uint64_t *q = (volatile uint64_t *)a;

        if (q[0] == 0x545352444C554E58ULL && q[1] == 0 && q[2] == 0 && q[3] == 0) {
            q[1] = stub_pa;
            q[2] = DIAG_CHECKPOINT;
            q[3] = slide;
            __asm__ volatile("dc cvac, %0" :: "r" (a) : "memory");
            __asm__ volatile("dsb sy" : : : "memory");
            return a;
        }
    }
    return 0;
}

/* Last occurrence of needle in the log, case-insensitively, or ~0. */
static uint64_t
diag_last(const volatile uint8_t *log, uint64_t len, const char *needle)
{
    uint64_t nlen = 0, at = ~0ULL;

    while (needle[nlen])
        ++nlen;
    for (uint64_t i = 0; i + nlen <= len; ++i) {
        uint64_t k = 0;

        while (k < nlen) {
            uint8_t c = log[i + k];

            if (c >= 'A' && c <= 'Z')
                c = (uint8_t)(c - 'A' + 'a');
            if (c != (uint8_t)needle[k])
                break;
            ++k;
        }
        if (k == nlen)
            at = i;
    }
    return at;
}

/* Print text pieces from `at` on (lines are cut at 38 columns, as the
 * screen shows them), at most `max`, skipping hex-address pieces.
 * Returns the next free row. */
static unsigned
diag_dump_from(const volatile uint8_t *log, uint64_t log_len, uint64_t at, unsigned max, unsigned row)
{
    char cur[39];
    unsigned cl = 0, n = 0;
    int ok = 1, hexish = 1;

    for (uint64_t i = at; i <= log_len && n < max; ++i) {
        uint8_t c = i < log_len ? log[i] : (uint8_t)'\n';

        if (c == '\r')
            continue;
        if (c != '\n' && cl < 38) {
            if (c < 32 || c > 126)
                ok = 0;
            if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') ||
                  (c >= 'a' && c <= 'f') || c == ' '))
                hexish = 0;
            cur[cl++] = (c < 32 || c > 126) ? (char)'.' : (char)c;
            continue;
        }
        if (cl > 1 && cur[0] == '0' && cur[1] == 'x')
            hexish = 1;                         /* a raw frame address piece */
        if (cl && ok && !hexish) {
            cur[cl] = 0;
            zero_fb_text(row++, cur);
            n++;
        }
        cl = 0;
        ok = 1;
        hexish = 1;
        if (c != '\n') {
            /* the 39th column starts the next piece */
            ok = (c >= 32 && c <= 126);
            if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') ||
                  (c >= 'a' && c <= 'f') || c == ' '))
                hexish = 0;
            cur[cl++] = ok ? (char)c : (char)'.';
        }
    }
    return row;
}

/* Entered from diag_trampoline (loader.S) with the kernel's log and the
 * exception/checkpoint registers in x0-x7. Paints them, waits for a
 * photo, then reboots normally through the PMU (fresh INFORM3 normal,
 * so the exit boots the system even if the kernel/firmware rewrote the
 * request while it ran) and never returns. */
__attribute__((noreturn)) void
zero_diag_c(uint64_t log_pa, uint64_t log_len, uint64_t reason, uint64_t code,
            uint64_t elr, uint64_t far, uint64_t lr, uint64_t sp)
{
    unsigned row = 0;

    (void)lr;
    (void)sp;
    zero_fb_enable();
    zero_fb_fill(0xFF400000u); /* dark red: the kernel came back to us */
    zero_fb_text(row++, "ZEROFLTE DIAG RETURN");
    zero_fb_hex(row++, "REASON", reason);
    zero_fb_hex(row++, "CODE ESR", code);
    zero_fb_hex(row++, "ELR", elr);
    zero_fb_hex(row++, "FAR", far);
    zero_fb_hex(row++, "LOGPA", log_pa);
    zero_fb_hex(row++, "LOGLEN", log_len);
    if (log_pa && log_len) {
        /*
         * Deterministic dump: the log is a 256 KiB linear head then a
         * wrapping ring (loader_return.c), so instead of a raw tail,
         * find the last occurrence of what matters and print what
         * follows it. Panic first (the reason), then the storage
         * bring-up's refusal, then the root device line.
         */
        volatile const uint8_t *log = (volatile const uint8_t *)log_pa;
        unsigned first = row;
        uint64_t at;

        if (zero_diag_from != ~0ULL) {
            row = diag_dump_from(log, log_len, zero_diag_from < log_len ? zero_diag_from : log_len, 24, row);
        } else {
            if ((at = diag_last(log, log_len, "ufs: own:")) != ~0ULL) {
                /* from the FIRST own-mode line: the whole block when it is short */
                for (uint64_t j = 0; j < at; ++j) {
                    if (log[j] == 'u' && log[j+1] == 'f' && log[j+2] == 's' && log[j+3] == ':' &&
                        log[j+5] == 'o' && log[j+6] == 'w' && log[j+7] == 'n') {
                        at = j;
                        break;
                    }
                }
                row = diag_dump_from(log, log_len, at, 18, row);
            }
            if ((at = diag_last(log, log_len, "panic on MPIDR")) != ~0ULL)
                row = diag_dump_from(log, log_len, at, 8, row);
        }
        if (row == first)
            zero_fb_text(row++, "NO MATCHING LINES");
    } else {
        zero_fb_text(row++, "KERNEL LOG EMPTY");
    }
    zero_fb_text(row++, "PMU REBOOT IN 20 S");
    /* The kernel came back: the attempt did not hang, so the attempt
     * marker must not send the next entry straight to the system. */
    ATTEMPT_MARK[0] = 0;
    ATTEMPT_MARK[1] = 0;
    /* Cancel the rescue core before our own exit: it polls DRAM with
     * caches off, so clean the flag out first. */
    *(volatile uint64_t *)RESCUE_FLAG_ADDR = 1;
    __asm__ volatile("dc cvac, %0" :: "r" ((uintptr_t)RESCUE_FLAG_ADDR) : "memory");
    __asm__ volatile("dsb sy" : : : "memory");
    wait_s(20);
    {
        volatile uint32_t *pmu = (volatile uint32_t *)0x105C0000UL;

        pmu[0x808 / 4] = 0x12345678U;
        pmu[0x80C / 4] = 0x12345670U;
        __asm__ volatile("dsb sy" : : : "memory");
        pmu[0x400 / 4] = 1;
        __asm__ volatile("dsb sy" : : : "memory");
    }
    for (;;)
        __asm__ volatile("wfe");
}

/* PSCI call via SMC (7420 EL3 firmware; exynos7420_evt0.dtsi: method
 * "smc", cpu_on 0xC4000003). Returns the firmware's x0. */
static long psci_call(uint64_t fn, uint64_t a1, uint64_t a2, uint64_t a3)
{
    register uint64_t x0 __asm__("x0") = fn;
    register uint64_t x1 __asm__("x1") = a1;
    register uint64_t x2 __asm__("x2") = a2;
    register uint64_t x3 __asm__("x3") = a3;

    __asm__ volatile("smc #0" : "+r" (x0) : "r" (x1), "r" (x2), "r" (x3)
                      : "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12",
                        "x13", "x14", "x15", "x16", "x17", "memory");
    return (long)x0;
}

/* Try the 64-bit PSCI CPU_ON, then the 32-bit one (a PSCI 0.1 monitor has
 * only that). Returns 0 if either was granted, else the 64-bit status. */
static long psci_cpu_on(uint64_t mpidr, uint64_t entry_pa, long *on32)
{
    long r = psci_call(PSCI_CPU_ON_64, mpidr, entry_pa, 0);

    *on32 = 0x7fffffff;
    if (r != 0)
        *on32 = psci_call(PSCI_CPU_ON_32, mpidr, entry_pa, 0);
    return r;
}

extern char rescue_entry[];

uintptr_t zero_loader_main(uintptr_t fdt, volatile uint64_t *log, uint64_t el, uint64_t sctlr)
{
    uintptr_t rs, re;
    const struct payload *p;
    const char *bad;
    unsigned row = 0;

    (void)log; /* we use our own fixed log page for 7420 */
    /* Arm the DECON HW trigger before drawing: without it CPU writes
     * never reach the panel (fbtext.c, uniLoader). The probe calls this
     * too; missing it here made v4-v6 run invisibly behind the splash. */
    zero_fb_enable();
    zero_fb_fill(0xFF071821u); /* deep teal: distinct from probe v2 */

    zero_fb_text(row++, "ZEROFLTE XNU LOAD");
    zero_fb_text(row++, "DIAG STAGE 1 - C ENTERED");
    zero_fb_hex(row++, "PREV MARK", PREV_MARK[0]);
    zero_fb_hex(row++, "PREV CNT", PREV_MARK[1]);
    /* The last attempt jumped and never came back (hang, or the
     * firmware turned the reset into another recovery entry): boot the
     * system instead of trying again blindly. Clear the marker first so
     * the next explicit entry is a real attempt, and say so on screen. */
    if (PREV_MARK[0] == ATTEMPT_MAGIC && PREV_MARK[1] != 0) {
        ATTEMPT_MARK[0] = 0;
        ATTEMPT_MARK[1] = 0;
        __asm__ volatile("dsb sy" : : : "memory");
        zero_fb_text(row++, "PREV ATTEMPT DID NOT RETURN");
        zero_fb_text(row++, "BOOTING SYSTEM IN 15 S");
        wait_s(15);
        {
            volatile uint32_t *pmu = (volatile uint32_t *)0x105C0000UL;

            pmu[0x808 / 4] = 0x12345678U;
            pmu[0x80C / 4] = 0x12345670U;
            __asm__ volatile("dsb sy" : : : "memory");
            pmu[0x400 / 4] = 1;
            __asm__ volatile("dsb sy" : : : "memory");
        }
        for (;;)
            __asm__ volatile("wfe");
    }
    zero_fb_hex(row++, "EL", el >> 2);
    zero_fb_hex(row++, "SCTLR", sctlr);
    zero_fb_hex(row++, "FDT", fdt);
    zero_fb_hex(row++, "SELF", (uintptr_t)_start);

    log_set(0, 0x4c3046463052455aULL);
    log_set(1, el);
    log_set(2, sctlr);
    log_set(3, fdt);
    log_set(4, (uintptr_t)_start);

    zero_fb_text(row++, "DIAG HOLD 5S");
    wait_s(5); /* diagnostic: stage 1 is on screen now */

    if (find_payload(fdt, &rs, &re) != 0) {
        fail(row, "NO SWEETXNU PAYLOAD", 0);
        return 0;
    }
    p = (const struct payload *)rs;
    log_set(5, rs);
    log_set(6, re - rs);
    zero_fb_hex(row++, "PAYLOAD", rs);
    zero_fb_hex(row++, "PAY LEN", re - rs);

    bad = payload_bad(p, re - rs);
    if (bad) { fail(row, bad, p->version); return 0; }
    for (const char *c = p->cmdline; *c; ++c) {
        if (c[0] == 'd' && c[1] == 'i' && c[2] == 'a' && c[3] == 'g' && c[4] == '_' &&
            c[5] == 'f' && c[6] == 'r' && c[7] == 'o' && c[8] == 'm' && c[9] == '=') {
            uint64_t v = 0;

            for (c += 10; *c; ++c) {
                unsigned dgt;

                if (*c >= '0' && *c <= '9')
                    dgt = (unsigned)(*c - '0');
                else if (*c >= 'a' && *c <= 'f')
                    dgt = (unsigned)(*c - 'a' + 10);
                else if (*c >= 'A' && *c <= 'F')
                    dgt = (unsigned)(*c - 'A' + 10);
                else
                    break;
                v = v << 4 | dgt;
            }
            zero_diag_from = v;
            zero_fb_hex(row++, "DIAG FROM", v);
            break;
        }
    }

    {
        uint64_t win0 = p->phys_base;
        uint64_t win1 = p->phys_base + p->mem_size;
        /* Never clobber the log, the panic-log region, the framebuffer/video
         * reserved-memory, or ourself. */
        if (overlaps(win0, win1, LOG_BASE, LOG_BASE + PAGE_SIZE) ||
            overlaps(win0, win1, PRAM_BASE, PRAM_END) ||
            overlaps(win0, win1, 0xE2A00000ULL, 0xF1400000ULL) ||
            overlaps(win0, win1, (uintptr_t)_start, (uintptr_t)_start + 0x200000ULL)) {
            fail(row, "PAYLOAD OVERLAPS RESERVED", win0);
            return 0;
        }
    }

    zero_fb_hex(row++, "RAM BASE", p->phys_base);
    zero_fb_hex(row++, "MEM SIZE", p->mem_size);
    zero_fb_hex(row++, "KERN END", p->phys_base + (p->kernel_end - p->virt_base));
    log_set(13, p->phys_base);
    log_set(14, p->mem_size);

    zero_fb_text(row++, "COPYING KERNEL");
    for (uint32_t i = 0; i < p->nsegs; ++i) {
        const struct payload_seg *s = &p->segs[i];
        if (s->vmaddr < p->virt_base || s->file_size > s->vmsize ||
            s->file_off > (re - rs) || s->file_size > (re - rs) - s->file_off ||
            s->vmsize > p->mem_size || s->vmaddr - p->virt_base > p->mem_size - s->vmsize) {
            fail(row, "BAD SEGMENT", i);
            return 0;
        }
        {
            uintptr_t dst = p->phys_base + (s->vmaddr - p->virt_base);
            copy_bytes(dst, rs + s->file_off, s->file_size);
            zero_bytes(dst + s->file_size, s->vmsize - s->file_size);
            clean_bytes(dst, dst + s->vmsize);
        }
    }
    log_set(10, 4);

    {
        uintptr_t kernel_end = p->phys_base + (p->kernel_end - p->virt_base);
        uintptr_t adt_pa = kernel_end;
        uintptr_t ba_pa = align_page(adt_pa + p->adt_size);
        uintptr_t memory_end = p->phys_base + p->mem_size;
        if (ba_pa + PAGE_SIZE > memory_end || ba_pa < adt_pa) {
            fail(row, "NO ROOM FOR BOOT ARGS", ba_pa);
            return 0;
        }
        copy_bytes(adt_pa, rs + p->adt_off, p->adt_size);
        zero_bytes(ba_pa, PAGE_SIZE);
        {
            volatile struct boot_args *ba = (volatile struct boot_args *)ba_pa;
            ba->Revision = 2;
            ba->Version = 2;
            ba->virtBase = p->virt_base;
            ba->physBase = p->phys_base;
            ba->memSize = p->mem_size;
            ba->topOfKernelData = ba_pa + PAGE_SIZE;
            ba->Video.v_baseAddr = (uint64_t)(uintptr_t)FB_BASE;
            ba->Video.v_display = (uint64_t)(uintptr_t)FB_BASE;
            ba->Video.v_rowBytes = FB_STRIDE;
            ba->Video.v_width = FB_W;
            ba->Video.v_height = FB_H;
            ba->Video.v_depth = 32;
            ba->machineType = 0;
            ba->deviceTreeP = p->virt_base + (adt_pa - p->phys_base);
            ba->deviceTreeLength = (uint32_t)p->adt_size;
            for (unsigned i = 0; i < BOOT_LINE_LENGTH; ++i)
                ba->CommandLine[i] = p->cmdline[i];
            ba->memSizeActual = p->mem_size;
        }
        clean_bytes(adt_pa, ba_pa + PAGE_SIZE);

        {
            uintptr_t entry_pa = p->phys_base + (p->entry_va - p->virt_base);
            if (entry_pa < p->phys_base || entry_pa >= kernel_end) {
                fail(row, "ENTRY OUTSIDE KERNEL", entry_pa);
                return 0;
            }
            {
                /* Patch the kernel's return slot (see patch_stub_slot):
                 * stub PA via the _start-relative offset so it is right
                 * wherever S-Boot loaded us, slide = PA - VA. */
                uintptr_t stub_pa = (uintptr_t)_start +
                    ((uintptr_t)diag_trampoline - (uintptr_t)_start);
                uint64_t slot_pa = patch_stub_slot(p->phys_base, kernel_end, stub_pa,
                                                   p->phys_base - p->virt_base);

                if (!slot_pa) {
                    fail(row, "NO STUB SLOT FOUND", stub_pa);
                    return 0;
                }
                zero_fb_hex(row++, "STUBSLOT", slot_pa);
                zero_fb_hex(row++, "STUBPA", stub_pa);
            }
            zero_fb_hex(row++, "ENTRY", entry_pa);
            zero_fb_hex(row++, "BOOTARGS", ba_pa);
            zero_fb_text(row++, "JUMP TO XNU - DIAG HOLD 15S");
            wait_s(15); /* diagnostic: photograph this, then we jump */
            zero_fb_text(row++, "JUMPING NOW");
            /* Arm the rescue core (loader.S): if the kernel hangs
             * silently -- no exception, no checkpoint return -- it
             * reboots the phone to the system after its timeout with
             * no button presses. If it cannot be armed we do NOT jump:
             * a hang would then leave the phone stuck with no way out
             * but Download Mode, so the loader reboots to the system
             * itself after a hold long enough to photograph why. */
            {
                uintptr_t rescue_pa = (uintptr_t)_start +
                    ((uintptr_t)rescue_entry - (uintptr_t)_start);
                uint64_t me = LOGP[22];
                uint64_t target = (me & 0xff) != 3 ? RESCUE_MPIDR : 0x102ULL; /* never our own core */
                long on32, on;

                zero_fb_hex(row++, "INFORM2 IN", LOGP[20]);
                zero_fb_hex(row++, "INFORM3 IN", LOGP[21]);
                zero_fb_hex(row++, "MPIDR", me);
                zero_fb_hex(row++, "PSCI VER", (uint64_t)(int64_t)psci_call(PSCI_VERSION, 0, 0, 0));
                zero_fb_hex(row++, "AFFINITY", (uint64_t)(int64_t)psci_call(0xC4000004ULL, target, 0, 0));
                zero_fb_hex(row++, "TARGET", target);
                *(volatile uint64_t *)RESCUE_FLAG_ADDR = 0;
                __asm__ volatile("dc cvac, %0" :: "r" ((uintptr_t)RESCUE_FLAG_ADDR) : "memory");
                __asm__ volatile("dsb sy" : : : "memory");
                on = psci_cpu_on(target, rescue_pa, &on32);
                zero_fb_hex(row++, "ON64", (uint64_t)(int64_t)on);
                zero_fb_hex(row++, "ON32", (uint64_t)(int64_t)on32);
                if (on != 0 && on32 == 0)
                    on = 0; /* the 32-bit call started the core (rescue_entry is 32-bit clean) */
                if (on != 0) {
                    zero_fb_text(row++, "NO RESCUE: SKIP JUMP");
                    zero_fb_text(row++, "PMU REBOOT IN 60 S");
                    wait_s(60);
                    {
                        volatile uint32_t *pmu = (volatile uint32_t *)0x105C0000UL;

                        pmu[0x808 / 4] = 0x12345678U;
                        pmu[0x80C / 4] = 0x12345670U;
                        __asm__ volatile("dsb sy" : : : "memory");
                        pmu[0x400 / 4] = 1;
                        __asm__ volatile("dsb sy" : : : "memory");
                    }
                    for (;;)
                        __asm__ volatile("wfe");
                }
                zero_fb_text(row++, "RESCUE ARMED");
            }
            log_set(10, 5);
            log_set(15, entry_pa);
            log_set(16, p->nsegs);
            log_set(17, ba_pa);
            /* Arm the attempt marker (loader.S reads it before it jumps
             * here again); MMU is off, so the store reaches DRAM. */
            ATTEMPT_MARK[0] = ATTEMPT_MAGIC;
            ATTEMPT_MARK[1] = 1;
            __asm__ volatile("dsb sy" : : : "memory");
            clean_bytes(LOG_BASE, LOG_BASE + PAGE_SIZE);
            __asm__ volatile("ic iallu; dsb sy; isb" : : : "memory");
            /* keep DECON trigger armed (S-Boot left it; harmless to refresh). */
            DECON_F_TRIG = DECON_TRIG_VAL;
            __asm__ volatile("dsb sy" : : : "memory");
            return entry_pa;
        }
    }
}






